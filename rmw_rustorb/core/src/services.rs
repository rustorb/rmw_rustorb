//! Services and clients: a pair of DDS topics each (`rq/<name>Request`
//! and `rr/<name>Reply`), with the requester and the replier of
//! rustorb-dds (`rustorb_dds::rpc`), which name the request a reply
//! answers as the other ROS 2 middlewares do.
//!
//! The requests and replies are taken from DDS into a queue here as soon
//! as something asks (a wait, a take): the replier keeps back the
//! requests of a client whose reply reader it has not matched yet, and
//! the requester drops the replies to other clients, so what the DDS
//! reader holds is not what can be taken.

use std::collections::VecDeque;
use std::ffi::c_void;
use std::sync::{Arc, Mutex};

use rustorb_dds::rpc::{Replier, Requester, RpcConfig};
use rustorb_dds::{
    DataReaderQos, DataWriterQos, Guid, RawSample, ReadCondition, SampleIdentity, SequenceNumber,
    StateFilter, Time,
};
use rustorb_dds_ros2::names::service_to_dds;
use rustorb_dds_ros2::node::Registration;
use rustorb_dds_ros2::{TypeHash, UserData};

use crate::entities::{Listener, NewMessageCallback, Node, Qos, nanoseconds};
use crate::graph::endpoint_qos;
use crate::types::{Error, MessageType};

type Result<T> = std::result::Result<T, Error>;

/// What is known of a request or a response taken.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ServiceInfo {
    /// When it was written, in nanoseconds since the epoch; 0 when the
    /// writer did not say.
    pub source_timestamp: i64,
    /// When it was taken from DDS.
    pub received_timestamp: i64,
    /// The sequence number of the request (for a response: of the
    /// request it answers, as `send_request` gave it).
    pub sequence_number: i64,
    /// Who asked: what a response to the request must name.
    pub writer_guid: [u8; 16],
}

type Queue = Mutex<VecDeque<(Vec<u8>, ServiceInfo)>>;

/// The key, in USER_DATA, of the type hash of the service an endpoint
/// is of, next to `typehash` (the hash of its request or its response):
/// what the ROS 2 middlewares on DDS announce since Lyrical.
pub const SERVICE_TYPE_HASH_KEY: &str = "sertypehash";

/// The two topics of a service, the DDS types and what each endpoint
/// announces.
struct Ends {
    config: RpcConfig,
    request_topic: rustorb_dds::Topic<RawSample>,
    reply_topic: rustorb_dds::Topic<RawSample>,
    request_type: String,
    reply_type: String,
    request_user_data: Vec<u8>,
    reply_user_data: Vec<u8>,
    request_name: String,
    reply_name: String,
}

impl Ends {
    /// For the service `service` (a fully qualified ROS name); the
    /// client writes requests and reads replies (`client`), the service
    /// the other way.
    fn new(
        node: &Node,
        service: &str,
        request: &MessageType,
        response: &MessageType,
        qos: &Qos,
        service_hash: Option<TypeHash>,
        client: bool,
    ) -> Result<Ends> {
        let (request_name, reply_name) = service_to_dds(service)?;
        let (request_dds, request_user_data) = node.endpoint(request)?;
        let (reply_dds, reply_user_data) = node.endpoint(response)?;
        let with_service = |user_data: Vec<u8>| match &service_hash {
            Some(hash) => {
                let mut u = UserData::parse(&user_data);
                u.set(SERVICE_TYPE_HASH_KEY, &hash.to_string());
                u.to_bytes()
            }
            None => user_data,
        };
        let request_user_data = with_service(request_user_data);
        let reply_user_data = with_service(reply_user_data);
        let participant = node.ctx.participant.participant();
        let request_topic =
            participant.create_raw_topic(&request_name, request_dds.dynamic_type())?;
        let reply_topic = participant.create_raw_topic(&reply_name, reply_dds.dynamic_type())?;
        let (written, read) = if client {
            (&request_user_data, &reply_user_data)
        } else {
            (&reply_user_data, &request_user_data)
        };
        let mut config = RpcConfig::with_topics(&request_name, &reply_name);
        config.writer_qos = DataWriterQos {
            reliability: qos.reliability(),
            durability: qos.durability(),
            history: qos.history(),
            liveliness: qos.liveliness(),
            user_data: written.clone(),
            ..DataWriterQos::default()
        };
        config.reader_qos = DataReaderQos {
            reliability: qos.reliability(),
            durability: qos.durability(),
            history: qos.history(),
            liveliness: qos.liveliness(),
            user_data: read.clone(),
            ..DataReaderQos::default()
        };
        Ok(Ends {
            config,
            request_topic,
            reply_topic,
            request_type: request_dds.dynamic_type().get_name(),
            reply_type: reply_dds.dynamic_type().get_name(),
            request_user_data,
            reply_user_data,
            request_name,
            reply_name,
        })
    }

    /// Counts the endpoints of a client or a service as the node's.
    fn register(
        &self,
        node: &Node,
        qos: &Qos,
        request: Guid,
        reply: Guid,
        client: bool,
    ) -> Result<[Registration; 2]> {
        let qos = endpoint_qos(qos);
        Ok([
            node.node.register_endpoint(
                request,
                client,
                &self.request_name,
                &self.request_type,
                &qos,
                &self.request_user_data,
            )?,
            node.node.register_endpoint(
                reply,
                !client,
                &self.reply_name,
                &self.reply_type,
                &qos,
                &self.reply_user_data,
            )?,
        ])
    }
}

/// Tells the listener of an arrival: calls the callback, or counts it.
fn arrived(listener: &Mutex<Listener>) {
    let mut l = listener.lock().unwrap_or_else(|e| e.into_inner());
    match l.callback {
        Some((f, user_data)) => unsafe { f(user_data as *const c_void, 1) },
        None => l.unread = l.unread.saturating_add(1),
    }
}

fn set_callback(listener: &Mutex<Listener>, callback: Option<(NewMessageCallback, *const c_void)>) {
    let mut l = listener.lock().unwrap_or_else(|e| e.into_inner());
    l.callback = callback.map(|(f, user_data)| (f, user_data as usize));
    if let Some((f, user_data)) = callback {
        let unread = std::mem::take(&mut l.unread);
        if unread > 0 {
            unsafe { f(user_data, unread) };
        }
    }
}

fn now() -> i64 {
    nanoseconds(Time::now())
}

/// A client of a service.
pub struct ClientEntity {
    requester: Requester<RawSample, RawSample>,
    request: Arc<MessageType>,
    response: Arc<MessageType>,
    pub(crate) condition: ReadCondition,
    /// The responses taken from DDS and not yet from here.
    queue: Queue,
    listener: Arc<Mutex<Listener>>,
    _registrations: [Registration; 2],
}

impl ClientEntity {
    /// A client of the service `service` (a fully qualified ROS name),
    /// counted as `node`'s. `service_hash`, when given, is announced as
    /// the type hash of the service.
    pub fn new(
        node: &Node,
        request: Arc<MessageType>,
        response: Arc<MessageType>,
        service: &str,
        qos: &Qos,
        service_hash: Option<TypeHash>,
    ) -> Result<ClientEntity> {
        let ends = Ends::new(node, service, &request, &response, qos, service_hash, true)?;
        let requester = Requester::with_topics(
            node.ctx.participant.participant(),
            &ends.request_topic,
            &ends.reply_topic,
            &ends.config,
        )?;
        let listener = Arc::new(Mutex::new(Listener::default()));
        let l = listener.clone();
        requester
            .reply_datareader()
            .on_data_available(move |_| arrived(&l));
        let registrations = ends.register(
            node,
            qos,
            requester.request_datawriter().guid(),
            requester.reply_datareader().guid(),
            true,
        )?;
        Ok(ClientEntity {
            condition: requester
                .reply_datareader()
                .create_readcondition(StateFilter::default()),
            requester,
            request,
            response,
            queue: Queue::default(),
            listener,
            _registrations: registrations,
        })
    }

    /// Its GID: that of the writer of its requests.
    pub fn gid(&self) -> [u8; 16] {
        self.requester.request_datawriter().guid().to_bytes()
    }

    /// Whether a service is there to answer: both of its endpoints are
    /// matched.
    pub fn server_available(&self) -> bool {
        self.requester.is_service_matched()
    }

    /// Sends the request at `message`; its sequence number, which the
    /// response will carry.
    ///
    /// # Safety
    ///
    /// `message` must point to a valid request of the service.
    pub unsafe fn send_request(&self, message: *const c_void) -> Result<i64> {
        let payload = unsafe { self.request.serialize(message) }?;
        let id = self.requester.send_request(&RawSample(payload))?;
        Ok(id.sequence_number.0)
    }

    /// Moves the responses come from DDS to the queue; whether a
    /// response can be taken.
    /// Whether a response can be taken, without asking DDS for more
    /// than whether there is one to move.
    pub(crate) fn look(&self) -> Result<bool> {
        if self.condition.trigger_value() {
            return self.pump();
        }
        Ok(!self
            .queue
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .is_empty())
    }

    pub(crate) fn pump(&self) -> Result<bool> {
        let replies = self.requester.take_all_replies_with_time()?;
        let mut queue = self.queue.lock().unwrap_or_else(|e| e.into_inner());
        let received = now();
        let gid = self.gid();
        for (id, RawSample(payload), time) in replies {
            queue.push_back((
                payload,
                ServiceInfo {
                    source_timestamp: time.map_or(0, nanoseconds),
                    received_timestamp: received,
                    sequence_number: id.sequence_number.0,
                    writer_guid: gid,
                },
            ));
        }
        Ok(!queue.is_empty())
    }

    /// Takes the next response into the message at `message`. `None`
    /// when there is none.
    ///
    /// # Safety
    ///
    /// `message` must point to a valid, initialized response of the
    /// service.
    pub unsafe fn take_response(&self, message: *mut c_void) -> Result<Option<ServiceInfo>> {
        self.pump()?;
        let next = self
            .queue
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .pop_front();
        let Some((payload, info)) = next else {
            return Ok(None);
        };
        unsafe { self.response.deserialize(&payload, message) }?;
        Ok(Some(info))
    }

    /// Sets, or with `None` removes, the function called when responses
    /// arrive.
    pub fn set_callback(&self, callback: Option<(NewMessageCallback, *const c_void)>) {
        set_callback(&self.listener, callback);
    }
}

impl Drop for ClientEntity {
    fn drop(&mut self) {
        self.requester.reply_datareader().clear_listener();
    }
}

/// A service.
pub struct ServiceEntity {
    replier: Replier<RawSample, RawSample>,
    request: Arc<MessageType>,
    response: Arc<MessageType>,
    pub(crate) condition: ReadCondition,
    /// The requests taken from DDS and not yet from here.
    queue: Queue,
    listener: Arc<Mutex<Listener>>,
    _registrations: [Registration; 2],
}

impl ServiceEntity {
    /// The service `service` (a fully qualified ROS name), counted as
    /// `node`'s.
    pub fn new(
        node: &Node,
        request: Arc<MessageType>,
        response: Arc<MessageType>,
        service: &str,
        qos: &Qos,
        service_hash: Option<TypeHash>,
    ) -> Result<ServiceEntity> {
        let ends = Ends::new(node, service, &request, &response, qos, service_hash, false)?;
        let replier = Replier::with_topics(
            node.ctx.participant.participant(),
            &ends.request_topic,
            &ends.reply_topic,
            &ends.config,
        )?;
        let listener = Arc::new(Mutex::new(Listener::default()));
        let l = listener.clone();
        replier
            .request_datareader()
            .on_data_available(move |_| arrived(&l));
        let registrations = ends.register(
            node,
            qos,
            replier.request_datareader().guid(),
            replier.reply_datawriter().guid(),
            false,
        )?;
        Ok(ServiceEntity {
            condition: replier
                .request_datareader()
                .create_readcondition(StateFilter::default()),
            replier,
            request,
            response,
            queue: Queue::default(),
            listener,
            _registrations: registrations,
        })
    }

    /// Moves the requests that can be answered from DDS to the queue;
    /// whether a request can be taken.
    /// Whether a request can be taken, without asking DDS for more
    /// than whether there is one to move.
    pub(crate) fn look(&self) -> Result<bool> {
        if self.condition.trigger_value() || self.holds_requests() {
            return self.pump();
        }
        Ok(!self
            .queue
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .is_empty())
    }

    pub(crate) fn pump(&self) -> Result<bool> {
        let requests = self.replier.take_requests()?;
        let mut queue = self.queue.lock().unwrap_or_else(|e| e.into_inner());
        let received = now();
        for r in requests {
            queue.push_back((
                r.data.0,
                ServiceInfo {
                    source_timestamp: r.source_timestamp.map_or(0, nanoseconds),
                    received_timestamp: received,
                    sequence_number: r.id.sequence_number.0,
                    writer_guid: r.id.writer_guid.to_bytes(),
                },
            ));
        }
        Ok(!queue.is_empty())
    }

    /// Whether requests wait for their client's reply reader to be
    /// matched: nothing tells when they can be taken, so a wait looks
    /// again after a while.
    pub(crate) fn holds_requests(&self) -> bool {
        self.replier.holds_requests()
    }

    /// Takes the next request into the message at `message`. `None` when
    /// there is none.
    ///
    /// # Safety
    ///
    /// `message` must point to a valid, initialized request of the
    /// service.
    pub unsafe fn take_request(&self, message: *mut c_void) -> Result<Option<ServiceInfo>> {
        self.pump()?;
        let next = self
            .queue
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .pop_front();
        let Some((payload, info)) = next else {
            return Ok(None);
        };
        unsafe { self.request.deserialize(&payload, message) }?;
        Ok(Some(info))
    }

    /// Sends the response at `message` to the request that
    /// [`take_request`](Self::take_request) gave with `writer_guid` and
    /// `sequence_number`.
    ///
    /// # Safety
    ///
    /// `message` must point to a valid response of the service.
    pub unsafe fn send_response(
        &self,
        writer_guid: [u8; 16],
        sequence_number: i64,
        message: *const c_void,
    ) -> Result<()> {
        let payload = unsafe { self.response.serialize(message) }?;
        let request = SampleIdentity {
            writer_guid: Guid::from_bytes(writer_guid),
            sequence_number: SequenceNumber(sequence_number),
        };
        self.replier.send_reply(&RawSample(payload), &request)?;
        Ok(())
    }

    /// Sets, or with `None` removes, the function called when requests
    /// arrive.
    pub fn set_callback(&self, callback: Option<(NewMessageCallback, *const c_void)>) {
        set_callback(&self.listener, callback);
    }
}

impl Drop for ServiceEntity {
    fn drop(&mut self) {
        self.replier.request_datareader().clear_listener();
    }
}
