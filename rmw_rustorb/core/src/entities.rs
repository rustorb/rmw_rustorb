//! What the rmw functions make: a context (a DDS participant), nodes,
//! publishers, subscriptions, guard conditions and wait sets.
//!
//! The messages of a topic are serialized here ([`crate::types`]) and
//! written to DDS as they are (raw topics of rustorb-dds); the DDS type
//! of a topic, which other participants match on, is made from the
//! definition of the message type.

use std::collections::{BTreeMap, HashMap};
use std::ffi::c_void;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use rustorb_dds::SecurityConfig;
use rustorb_dds::{
    DataReader, DataReaderQos, DataWriter, DataWriterQos, DurabilityKind, GuardCondition,
    GuidPrefix, History, Liveliness, LivelinessKind, ParticipantConfig, Publisher, RawReadLoan,
    RawSample, RawWriteLoan, ReadCondition, Reliability, StateFilter, StatusMask, Subscriber, Time,
    WaitSet,
};
use rustorb_dds_ros2::node::Registration;
use rustorb_dds_ros2::{Graph, RosParticipant, TypeHash, TypeLibrary, UserData};

use crate::events::{EventEntity, EventKind, Events, ReaderEvents, TopicEvents, WriterEvents};
use crate::services::{ClientEntity, ServiceEntity};
use crate::types::{Error, MessageType};

type Result<T> = std::result::Result<T, Error>;

/// Locks, whatever a thread that panicked left.
fn lock<T>(m: &Mutex<T>) -> std::sync::MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

impl From<rustorb_dds::Error> for Error {
    fn from(e: rustorb_dds::Error) -> Self {
        Error(format!("DDS: {e}"))
    }
}

impl From<rustorb_dds_ros2::Error> for Error {
    fn from(e: rustorb_dds_ros2::Error) -> Self {
        Error(e.to_string())
    }
}

/// "No end" for the durations of [`Qos`].
pub const INFINITE: u64 = u64::MAX;

/// The QoS of a publisher or subscription, each policy decided (no
/// "system default" left).
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Qos {
    /// RELIABLE, or else BEST_EFFORT.
    pub reliable: bool,
    /// TRANSIENT_LOCAL, or else VOLATILE.
    pub transient_local: bool,
    /// KEEP_ALL, or else KEEP_LAST(`depth`).
    pub keep_all: bool,
    /// Liveliness MANUAL_BY_TOPIC, or else AUTOMATIC.
    pub manual_liveliness: bool,
    /// The depth of KEEP_LAST, at least 1.
    pub depth: usize,
    /// The deadline in nanoseconds, or [`INFINITE`].
    pub deadline_ns: u64,
    /// The lifespan in nanoseconds, or [`INFINITE`] (publishers).
    pub lifespan_ns: u64,
    /// The liveliness lease in nanoseconds, or [`INFINITE`].
    pub lease_ns: u64,
}

fn duration(ns: u64) -> Option<Duration> {
    (ns != INFINITE).then(|| Duration::from_nanos(ns))
}

impl Qos {
    pub(crate) fn reliability(&self) -> Reliability {
        if self.reliable {
            Reliability::reliable()
        } else {
            Reliability::best_effort()
        }
    }

    pub(crate) fn durability(&self) -> DurabilityKind {
        if self.transient_local {
            DurabilityKind::TransientLocal
        } else {
            DurabilityKind::Volatile
        }
    }

    pub(crate) fn history(&self) -> History {
        if self.keep_all {
            History::KeepAll
        } else {
            History::KeepLast(self.depth.max(1))
        }
    }

    pub(crate) fn liveliness(&self) -> Liveliness {
        Liveliness {
            kind: if self.manual_liveliness {
                LivelinessKind::ManualByTopic
            } else {
                LivelinessKind::Automatic
            },
            lease_duration: duration(self.lease_ns),
        }
    }
}

/// A context: a DDS participant, which ROS 2 sees as a participant of
/// ROS 2 nodes.
pub struct Context {
    pub(crate) participant: RosParticipant,
    publisher: Publisher,
    subscriber: Subscriber,
    graph: Guard,
    /// The DDS types made, by ROS name.
    types: Mutex<HashMap<String, rustorb_dds_ros2::MessageType>>,
    /// For the incompatible type events.
    topics: TopicEvents,
}

/// The security documents of the enclave directory `root`, or the name
/// of the first that is missing.
fn security_of(root: &std::path::Path) -> std::result::Result<SecurityConfig, &'static str> {
    let uri = |name: &'static str| {
        let path = root.join(name);
        if path.is_file() {
            Ok(format!("file:{}", path.display()))
        } else {
            Err(name)
        }
    };
    Ok(SecurityConfig {
        identity_ca: uri("identity_ca.cert.pem")?,
        identity_certificate: uri("cert.pem")?,
        private_key: uri("key.pem")?,
        permissions_ca: uri("permissions_ca.cert.pem")?,
        governance: uri("governance.p7s")?,
        permissions: uri("permissions.p7s")?,
        password: None,
        crl: uri("crl.pem").ok(),
        ocsp: None,
        logging: None,
    })
}

impl Context {
    /// A participant in DDS domain `domain_id`, of `enclave` (`/` when
    /// empty).
    pub fn new(domain_id: u32, enclave: &str) -> Result<Arc<Context>> {
        Context::with_security(domain_id, enclave, None, false)
    }

    /// As [`Context::new`], with DDS Security from the directory of the
    /// enclave `security_root` when given: the files of an SROS 2
    /// keystore (`identity_ca.cert.pem`, `cert.pem`, `key.pem`,
    /// `permissions_ca.cert.pem`, `governance.p7s`, `permissions.p7s`,
    /// and `crl.pem` when there is one). When one is missing, the
    /// participant is made without security, or not at all when
    /// `enforce` is set.
    pub fn with_security(
        domain_id: u32,
        enclave: &str,
        security_root: Option<&std::path::Path>,
        enforce: bool,
    ) -> Result<Arc<Context>> {
        let mut config = ParticipantConfig::new(domain_id);
        if let Some(root) = security_root {
            match security_of(root) {
                Ok(security) => config.security = Some(security),
                Err(missing) if enforce => {
                    return Err(Error(format!(
                        "security is enforced, and {} is not in the enclave {}",
                        missing,
                        root.display()
                    )));
                }
                Err(_) => {}
            }
        }
        let mut user_data = UserData::new();
        user_data.set("enclave", if enclave.is_empty() { "/" } else { enclave });
        config.user_data = user_data.to_bytes();
        let participant = RosParticipant::with_config(config)?;
        let publisher = participant.participant().create_publisher()?;
        let subscriber = participant.participant().create_subscriber()?;
        let graph = Guard(participant.graph_condition());
        Ok(Arc::new(Context {
            participant,
            publisher,
            subscriber,
            graph,
            types: Mutex::new(HashMap::new()),
            topics: TopicEvents::default(),
        }))
    }

    /// The condition triggered when the graph may have changed.
    pub fn graph_condition(&self) -> &Guard {
        &self.graph
    }

    /// The ROS 2 graph as the participant sees it now.
    pub fn graph(&self) -> Result<Graph> {
        Ok(self.participant.graph()?)
    }

    fn prefix(&self) -> GuidPrefix {
        self.participant.participant().guid().prefix
    }

    /// The DDS type of a message type, made once.
    fn dds_type(&self, ty: &MessageType) -> Result<rustorb_dds_ros2::MessageType> {
        let name = ty.ros_name();
        let mut types = self.types.lock().unwrap_or_else(|e| e.into_inner());
        if let Some(t) = types.get(&name) {
            return Ok(t.clone());
        }
        let mut definitions = BTreeMap::new();
        ty.definitions(&mut definitions);
        let mut library = TypeLibrary::new();
        for (n, text) in &definitions {
            library.add_text(n, text)?;
        }
        let made = library.part(&name)?;
        types.insert(name, made.clone());
        Ok(made)
    }
}

/// A node.
pub struct Node {
    pub(crate) ctx: Arc<Context>,
    pub(crate) node: rustorb_dds_ros2::Node,
}

impl Node {
    /// A node `name` in `namespace`, announced at once.
    pub fn new(ctx: &Arc<Context>, name: &str, namespace: &str) -> Result<Node> {
        Ok(Node {
            ctx: ctx.clone(),
            node: ctx.participant.create_node(namespace, name)?,
        })
    }

    /// What a publisher or a subscription of `ty` on `dds_topic` needs:
    /// the DDS type, its name, and the USER_DATA (the type hash).
    pub(crate) fn endpoint(
        &self,
        ty: &MessageType,
    ) -> Result<(rustorb_dds_ros2::MessageType, Vec<u8>)> {
        let dds = self.ctx.dds_type(ty)?;
        let mut user_data = UserData::new();
        if let Some((version, value)) = ty.hash() {
            user_data.set_type_hash(&TypeHash { version, value });
        }
        Ok((dds, user_data.to_bytes()))
    }
}

/// A publisher: a DDS writer of serialized messages.
pub struct PublisherEntity {
    writer: DataWriter<RawSample>,
    ty: Arc<MessageType>,
    events: Arc<Events>,
    /// The messages lent and not yet published or returned, by the
    /// address of the message.
    loans: Mutex<HashMap<usize, RawWriteLoan>>,
    _registration: Registration,
}

/// The encapsulation header of the messages lent: plain CDR in the byte
/// order of the host, no padding.
const LOAN_HEADER: [u8; 4] = [0, cfg!(target_endian = "little") as u8, 0, 0];

impl PublisherEntity {
    /// A publisher of `ty` on DDS topic `dds_topic`, counted as an
    /// endpoint of `node`.
    pub fn new(
        node: &Node,
        ty: Arc<MessageType>,
        dds_topic: &str,
        qos: &Qos,
    ) -> Result<PublisherEntity> {
        let (dds, user_data) = node.endpoint(&ty)?;
        let ctx = &node.ctx;
        let topic = ctx
            .participant
            .participant()
            .create_raw_topic(dds_topic, dds.dynamic_type())?;
        let events = Events::new();
        ctx.topics.watch(&topic, &events, true);
        let writer = ctx.publisher.create_datawriter_with_listener(
            &topic,
            DataWriterQos {
                reliability: qos.reliability(),
                durability: qos.durability(),
                history: qos.history(),
                deadline: duration(qos.deadline_ns),
                lifespan: duration(qos.lifespan_ns),
                liveliness: qos.liveliness(),
                user_data: user_data.clone(),
                ..DataWriterQos::default()
            },
            // From its making: a subscription already known is matched
            // at once.
            WriterEvents(events.clone()),
            StatusMask::ALL,
        )?;
        let registration = node.node.register_endpoint(
            writer.guid(),
            true,
            dds_topic,
            &dds.dynamic_type().get_name(),
            &crate::graph::endpoint_qos(qos),
            &user_data,
        )?;
        Ok(PublisherEntity {
            writer,
            ty,
            events,
            loans: Mutex::default(),
            _registration: registration,
        })
    }

    /// The GID: the 16 octets of the GUID of the writer.
    pub fn gid(&self) -> [u8; 16] {
        self.writer.guid().to_bytes()
    }

    /// Serializes and writes the message at `message`.
    ///
    /// # Safety
    ///
    /// `message` must point to a valid message of the type.
    pub unsafe fn publish(&self, message: *const c_void) -> Result<()> {
        let payload = unsafe { self.ty.serialize(message) }?;
        Ok(self.writer.write(&RawSample(payload))?)
    }

    /// Writes a message already serialized (with its encapsulation
    /// header).
    pub fn publish_serialized(&self, payload: &[u8]) -> Result<()> {
        Ok(self.writer.write(&RawSample(payload.to_vec()))?)
    }

    /// Whether it lends messages: when one in memory is its CDR
    /// ([`MessageType::plain`]).
    pub fn can_loan(&self) -> bool {
        self.ty.plain()
    }

    /// Lends a message to fill and then publish with
    /// [`Self::publish_loaned`], or give back with
    /// [`Self::return_loan`]: in the shared memory that the
    /// subscriptions of this host read, when the writer has such, else
    /// on the heap. It holds zeros or an earlier message.
    pub fn borrow(&self) -> Result<*mut c_void> {
        if !self.can_loan() {
            return Err(Error(format!(
                "messages of {} are not loaned",
                self.ty.ros_name()
            )));
        }
        let mut loan = self.writer.loan_raw(4 + self.ty.size_of())?;
        loan[..4].copy_from_slice(&LOAN_HEADER);
        let message = loan[4..].as_mut_ptr();
        lock(&self.loans).insert(message as usize, loan);
        Ok(message.cast())
    }

    /// Takes back a message lent by [`Self::borrow`], unpublished.
    pub fn return_loan(&self, message: *mut c_void) -> Result<()> {
        match lock(&self.loans).remove(&(message as usize)) {
            Some(_) => Ok(()),
            None => Err(Error("not a message lent by this publisher".into())),
        }
    }

    /// Publishes a message lent by [`Self::borrow`], which ends the
    /// loan.
    pub fn publish_loaned(&self, message: *mut c_void) -> Result<()> {
        let Some(loan) = lock(&self.loans).remove(&(message as usize)) else {
            return Err(Error("not a message lent by this publisher".into()));
        };
        Ok(self.writer.write_raw_loaned(loan)?)
    }

    /// How many subscriptions it is matched with.
    pub fn matched(&self) -> usize {
        self.writer.matched_subscriptions().len()
    }

    /// Waits until the reliable subscriptions have all it wrote. False
    /// when `timeout` passes first.
    pub fn wait_for_all_acked(&self, timeout: Duration) -> Result<bool> {
        match self.writer.wait_for_acknowledgments(timeout) {
            Ok(()) => Ok(true),
            Err(rustorb_dds::Error::Timeout) => Ok(false),
            Err(e) => Err(e.into()),
        }
    }

    /// Asserts the liveliness of the writer (MANUAL_BY_TOPIC).
    pub fn assert_liveliness(&self) -> Result<()> {
        Ok(self.writer.assert_liveliness()?)
    }

    /// Its event of `kind`. `None` when `kind` is of subscriptions.
    pub fn event(&self, kind: EventKind) -> Option<EventEntity> {
        kind.of_publisher()
            .then(|| EventEntity::new(&self.events, kind))
    }
}

impl Drop for PublisherEntity {
    fn drop(&mut self) {
        self.writer.clear_listener();
    }
}

/// What is known of a message taken.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct MessageInfo {
    /// When it was written, in nanoseconds since the epoch; 0 when the
    /// writer did not say.
    pub source_timestamp: i64,
    /// When it was taken (the time of arrival is not kept).
    pub received_timestamp: i64,
    /// Its sequence number at its writer.
    pub sequence_number: u64,
    /// The GID of its publisher.
    pub publisher_gid: [u8; 16],
}

pub(crate) fn nanoseconds(t: Time) -> i64 {
    // The fraction is in units of 2^-32 s (DDSI-RTPS 2.5, 9.3.2.1).
    i64::from(t.seconds) * 1_000_000_000 + ((u64::from(t.fraction) * 1_000_000_000) >> 32) as i64
}

/// The function called when messages arrive, and its argument
/// (`rmw_event_callback_t`).
pub type NewMessageCallback = unsafe extern "C" fn(user_data: *const c_void, count: usize);

#[derive(Default)]
pub(crate) struct Listener {
    pub(crate) callback: Option<(NewMessageCallback, usize)>,
    /// The arrivals since there was a callback.
    pub(crate) unread: usize,
}

/// A subscription: a DDS reader of serialized messages.
pub struct SubscriptionEntity {
    reader: DataReader<RawSample>,
    ty: Arc<MessageType>,
    condition: ReadCondition,
    /// Set when the publications of this participant are to be left out.
    ignore: Option<GuidPrefix>,
    listener: Arc<Mutex<Listener>>,
    events: Arc<Events>,
    /// The messages lent and not yet returned, by the address of the
    /// message.
    loans: Mutex<HashMap<usize, TakenLoan>>,
    _registration: Registration,
}

/// What holds a message lent by a subscription.
enum TakenLoan {
    /// The payload, in the shared memory of its publisher.
    Shared(#[allow(dead_code)] RawReadLoan),
    /// A message of the subscription's own (aligned to 8).
    Owned(#[allow(dead_code)] Vec<u64>),
}

impl SubscriptionEntity {
    /// A subscription to `ty` on DDS topic `dds_topic`, counted as an
    /// endpoint of `node`.
    pub fn new(
        node: &Node,
        ty: Arc<MessageType>,
        dds_topic: &str,
        qos: &Qos,
        ignore_local_publications: bool,
    ) -> Result<SubscriptionEntity> {
        let (dds, user_data) = node.endpoint(&ty)?;
        let ctx = &node.ctx;
        let topic = ctx
            .participant
            .participant()
            .create_raw_topic(dds_topic, dds.dynamic_type())?;
        let listener = Arc::new(Mutex::new(Listener::default()));
        let events = Events::new();
        ctx.topics.watch(&topic, &events, false);
        let reader = ctx.subscriber.create_datareader_with_listener(
            &topic,
            DataReaderQos {
                reliability: qos.reliability(),
                durability: qos.durability(),
                history: qos.history(),
                deadline: duration(qos.deadline_ns),
                liveliness: qos.liveliness(),
                user_data: user_data.clone(),
                ..DataReaderQos::default()
            },
            // From its making: a publisher already known is matched at
            // once.
            ReaderEvents {
                events: events.clone(),
                messages: listener.clone(),
            },
            StatusMask::ALL,
        )?;
        let registration = node.node.register_endpoint(
            reader.guid(),
            false,
            dds_topic,
            &dds.dynamic_type().get_name(),
            &crate::graph::endpoint_qos(qos),
            &user_data,
        )?;
        Ok(SubscriptionEntity {
            condition: reader.create_readcondition(StateFilter::ANY),
            reader,
            ty,
            ignore: ignore_local_publications.then(|| ctx.prefix()),
            listener,
            events,
            loans: Mutex::default(),
            _registration: registration,
        })
    }

    /// Gives the subscription a content filter (an expression of DDS
    /// 1.4, Annex B, and what stands for its `%n`), another one, or
    /// none: from then on it takes only the messages that pass.
    pub fn set_content_filter(&self, filter: Option<(&str, &[String])>) -> Result<()> {
        Ok(self.reader.set_content_filter(filter)?)
    }

    /// The expression and the parameters of its content filter, if any.
    pub fn content_filter(&self) -> Result<Option<(String, Vec<String>)>> {
        Ok(self.reader.content_filter()?)
    }

    /// Its event of `kind`. `None` when `kind` is of publishers.
    pub fn event(&self, kind: EventKind) -> Option<EventEntity> {
        (!kind.of_publisher()).then(|| EventEntity::new(&self.events, kind))
    }

    fn info_of(info: &rustorb_dds::SampleInfo) -> MessageInfo {
        MessageInfo {
            source_timestamp: info.source_timestamp.map_or(0, nanoseconds),
            received_timestamp: nanoseconds(Time::now()),
            sequence_number: info.sequence_number.0 as u64,
            publisher_gid: info.writer.to_bytes(),
        }
    }

    /// Takes the next message, as its payload.
    pub fn take_serialized(&self) -> Option<(Vec<u8>, MessageInfo)> {
        loop {
            let sample = self.reader.max_samples(1).take().pop()?;
            if self.ignore == Some(sample.info.writer.prefix) {
                continue;
            }
            // A sample without data tells of an instance; topics of ROS 2
            // have one.
            let Some(RawSample(payload)) = sample.data else {
                continue;
            };
            return Some((payload, Self::info_of(&sample.info)));
        }
    }

    /// Whether it lends messages: when one in memory is its CDR
    /// ([`MessageType::plain`]).
    pub fn can_loan(&self) -> bool {
        self.ty.plain()
    }

    /// Takes the next message and lends it, until
    /// [`Self::return_loan`]: where it is in the shared memory of its
    /// publisher (a message that was lent to it, or a large one) it is
    /// read there, without a copy; otherwise it is a message of the
    /// subscription's own. `None` when there is none. The message is
    /// only to be read.
    pub fn take_loaned(&self) -> Result<Option<(*mut c_void, MessageInfo)>> {
        if !self.can_loan() {
            return Err(Error(format!(
                "messages of {} are not loaned",
                self.ty.ros_name()
            )));
        }
        loop {
            let Some(sample) = self.reader.take_raw_loaned_max(1).pop() else {
                return Ok(None);
            };
            if self.ignore == Some(sample.info.writer.prefix) {
                continue;
            }
            let Some(payload) = sample.data else {
                continue;
            };
            let info = Self::info_of(&sample.info);
            // In place only what a publisher of this kind wrote from a
            // message: any other payload is read as CDR, which checks it.
            let (message, held) = if payload.is_shared()
                && payload.len() == 4 + self.ty.size_of()
                && payload[..4] == LOAN_HEADER
            {
                (
                    payload[4..].as_ptr() as *mut c_void,
                    TakenLoan::Shared(payload),
                )
            } else {
                let mut own = vec![0u64; self.ty.size_of().div_ceil(8)];
                let message = own.as_mut_ptr() as *mut c_void;
                // SAFETY: a plain message is valid as zeros.
                unsafe { self.ty.deserialize(&payload, message) }?;
                (message, TakenLoan::Owned(own))
            };
            lock(&self.loans).insert(message as usize, held);
            return Ok(Some((message, info)));
        }
    }

    /// Ends the loan of a message that [`Self::take_loaned`] lent.
    pub fn return_loan(&self, message: *mut c_void) -> Result<()> {
        match lock(&self.loans).remove(&(message as usize)) {
            Some(_) => Ok(()),
            None => Err(Error("not a message lent by this subscription".into())),
        }
    }

    /// Takes the next message into the message at `message`. `None` when
    /// there is none.
    ///
    /// # Safety
    ///
    /// `message` must point to a valid, initialized message of the type.
    pub unsafe fn take(&self, message: *mut c_void) -> Result<Option<MessageInfo>> {
        let Some((payload, info)) = self.take_serialized() else {
            return Ok(None);
        };
        unsafe { self.ty.deserialize(&payload, message) }?;
        Ok(Some(info))
    }

    /// How many publishers it is matched with.
    pub fn matched(&self) -> usize {
        self.reader.matched_publications().len()
    }

    /// Sets, or with `None` removes, the function called when messages
    /// arrive. It is called at once for those that arrived while there
    /// was none.
    pub fn set_callback(&self, callback: Option<(NewMessageCallback, *const c_void)>) {
        let mut l = self.listener.lock().unwrap_or_else(|e| e.into_inner());
        l.callback = callback.map(|(f, user_data)| (f, user_data as usize));
        if let Some((f, user_data)) = callback {
            let unread = std::mem::take(&mut l.unread);
            if unread > 0 {
                unsafe { f(user_data, unread) };
            }
        }
    }
}

impl Drop for SubscriptionEntity {
    fn drop(&mut self) {
        self.reader.clear_listener();
    }
}

/// A guard condition.
#[derive(Clone, Debug, Default)]
pub struct Guard(GuardCondition);

impl Guard {
    /// A guard condition, not triggered.
    pub fn new() -> Guard {
        Guard::default()
    }

    /// Triggers it: a wait it is in returns.
    pub fn trigger(&self) {
        self.0.set_trigger_value(true);
    }
}

/// How often a wait looks again at the services that keep requests back
/// until their client's reply reader is matched.
const HELD_PERIOD: Duration = Duration::from_millis(20);

/// A wait set.
#[derive(Debug, Default)]
pub struct WaitSetEntity {
    wait_set: WaitSet,
}

impl WaitSetEntity {
    /// A wait set.
    pub fn new() -> WaitSetEntity {
        WaitSetEntity::default()
    }

    /// Waits until a subscription has a message, a service a request, a
    /// client a response, an event happened or a guard condition is
    /// triggered, or `timeout`
    /// passes (`None`: without end). Then each entry that is not ready
    /// is set to `None`; a guard condition that is, is no longer
    /// triggered. False when nothing is ready.
    pub fn wait(
        &self,
        subscriptions: &mut [Option<&SubscriptionEntity>],
        guards: &mut [Option<&Guard>],
        services: &mut [Option<&ServiceEntity>],
        clients: &mut [Option<&ClientEntity>],
        events: &mut [Option<&EventEntity>],
        timeout: Option<Duration>,
    ) -> Result<bool> {
        // An executor that is behind waits again and again with a
        // message there already: then there is nothing to wait for, and
        // only the rest is to look at.
        let behind = subscriptions
            .iter()
            .flatten()
            .any(|s| s.condition.trigger_value())
            || guards.iter().flatten().any(|g| g.0.trigger_value())
            || events.iter().flatten().any(|e| e.ready());
        if !behind {
            for e in events.iter().flatten() {
                self.wait_set.attach_condition(e.condition())?;
            }
            for s in subscriptions.iter().flatten() {
                self.wait_set.attach_condition(&s.condition)?;
            }
            for g in guards.iter().flatten() {
                self.wait_set.attach_condition(&g.0)?;
            }
            for s in services.iter().flatten() {
                self.wait_set.attach_condition(&s.condition)?;
            }
            for c in clients.iter().flatten() {
                self.wait_set.attach_condition(&c.condition)?;
            }
            let end = timeout.and_then(|t| Instant::now().checked_add(t));
            let waited = loop {
                // What a service or a client can give is what it has taken
                // from DDS, not what its reader holds.
                let mut taken = false;
                let mut held = false;
                for s in services.iter().flatten() {
                    taken |= s.pump()?;
                    held |= s.holds_requests();
                }
                for c in clients.iter().flatten() {
                    taken |= c.pump()?;
                }
                if taken {
                    // Ready already: only see what else is.
                    break self.wait_set.wait(Duration::ZERO);
                }
                let left = end.map_or(Duration::MAX, |e| {
                    e.saturating_duration_since(Instant::now())
                });
                // Nothing tells when a request kept back can be given: look
                // again after a while.
                let slice = if held { left.min(HELD_PERIOD) } else { left };
                let waited = self.wait_set.wait(slice);
                if matches!(&waited, Err(e) if !matches!(e, rustorb_dds::Error::Timeout)) {
                    break waited;
                }
                let other = subscriptions
                    .iter()
                    .flatten()
                    .any(|s| s.condition.trigger_value())
                    || guards.iter().flatten().any(|g| g.0.trigger_value())
                    || events.iter().flatten().any(|e| e.ready());
                if other || end.is_some_and(|e| Instant::now() >= e) {
                    break waited;
                }
                // Woken for a service or a client, or to look again.
            };
            for c in self.wait_set.conditions() {
                let _ = self.wait_set.detach_condition(c);
            }
            match waited {
                Ok(_) | Err(rustorb_dds::Error::Timeout) => {}
                Err(e) => return Err(e.into()),
            }
        }
        let mut ready = false;
        for s in services.iter_mut() {
            if s.map(|s| s.look()).transpose()?.unwrap_or(false) {
                ready = true;
            } else {
                *s = None;
            }
        }
        for c in clients.iter_mut() {
            if c.map(|c| c.look()).transpose()?.unwrap_or(false) {
                ready = true;
            } else {
                *c = None;
            }
        }
        for s in subscriptions.iter_mut() {
            if s.is_some_and(|s| s.condition.trigger_value()) {
                ready = true;
            } else {
                *s = None;
            }
        }
        for g in guards.iter_mut() {
            if g.is_some_and(|g| g.0.trigger_value()) {
                ready = true;
            } else {
                *g = None;
            }
        }
        // An event stays ready until it is taken.
        for e in events.iter_mut() {
            if e.is_some_and(|e| e.ready()) {
                ready = true;
            } else {
                *e = None;
            }
        }
        // Each triggered condition once, also when it is in the set
        // twice.
        for g in guards.iter().flatten() {
            g.0.set_trigger_value(false);
        }
        Ok(ready)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::events::EventStatus;
    use crate::types::tests::{Fixed, Outer, fixed_type, outer_type, sample};

    const QOS: Qos = Qos {
        reliable: true,
        transient_local: false,
        keep_all: false,
        manual_liveliness: false,
        depth: 10,
        deadline_ns: INFINITE,
        lifespan_ns: INFINITE,
        lease_ns: INFINITE,
    };

    /// A domain of this process alone, as far as that can be told.
    fn domain(n: u32) -> u32 {
        100 + (std::process::id() % 100) + n
    }

    fn until(what: &str, mut f: impl FnMut() -> bool) {
        let end = Instant::now() + Duration::from_secs(20);
        while !f() {
            assert!(Instant::now() < end, "{what}: not in 20 s");
            std::thread::sleep(Duration::from_millis(10));
        }
    }

    #[test]
    fn lends_messages_of_a_fixed_size() {
        let a = Context::new(domain(6), "").unwrap();
        let b = Context::new(domain(6), "").unwrap();
        let talker = Node::new(&a, "talker", "/").unwrap();
        let listener = Node::new(&b, "listener", "/").unwrap();
        // Not a type with strings.
        let other = PublisherEntity::new(&talker, outer_type(), "rt/outer", &QOS).unwrap();
        assert!(!other.can_loan());
        assert!(other.borrow().is_err());

        let ty = fixed_type();
        let publisher = PublisherEntity::new(&talker, ty.clone(), "rt/fixed", &QOS).unwrap();
        let near = SubscriptionEntity::new(&talker, ty.clone(), "rt/fixed", &QOS, false).unwrap();
        let far = SubscriptionEntity::new(&listener, ty.clone(), "rt/fixed", &QOS, false).unwrap();
        assert!(publisher.can_loan() && near.can_loan() && far.can_loan());
        until("matched", || publisher.matched() == 2 && far.matched() == 1);

        let message = |n| Fixed {
            a: n,
            b: 2,
            d: 3.5,
            arr: [4, 5, 6, 7],
            inners: [(8, 9), (10, 11)],
        };
        // Given back, and then not known.
        let lent = publisher.borrow().unwrap();
        assert_eq!(lent as usize % 8, 0);
        publisher.return_loan(lent).unwrap();
        assert!(publisher.return_loan(lent).is_err());
        assert!(publisher.publish_loaned(lent).is_err());
        // Lent, and written as any other.
        let lent = publisher.borrow().unwrap();
        unsafe { lent.cast::<Fixed>().write(message(1)) };
        publisher.publish_loaned(lent).unwrap();
        assert!(publisher.publish_loaned(lent).is_err());
        let written = message(2);
        unsafe { publisher.publish((&raw const written).cast()) }.unwrap();

        for subscription in [&near, &far] {
            let mut held = Vec::new();
            for n in 1..=2 {
                let mut taken = None;
                until("a message", || {
                    taken = subscription.take_loaned().unwrap();
                    taken.is_some()
                });
                let (at, info) = taken.unwrap();
                assert_eq!(at as usize % 8, 0);
                assert_eq!(unsafe { at.cast::<Fixed>().read() }, message(n));
                assert_eq!(info.publisher_gid, publisher.gid());
                assert_eq!(info.sequence_number, u64::from(n));
                // The one lent is read where its publisher wrote it;
                // the other is a message of the subscription's own.
                let shared = matches!(
                    lock(&subscription.loans).get(&(at as usize)),
                    Some(TakenLoan::Shared(_))
                );
                assert_eq!(shared, n == 1, "message {n}");
                held.push(at);
            }
            assert!(subscription.take_loaned().unwrap().is_none());
            // Held until given back.
            assert_eq!(unsafe { held[0].cast::<Fixed>().read() }, message(1));
            for at in held {
                subscription.return_loan(at).unwrap();
                assert!(subscription.return_loan(at).is_err());
            }
        }
    }

    #[test]
    fn events_of_matches_qos_and_deadlines() {
        let ty = outer_type();
        let a = Context::new(domain(5), "").unwrap();
        let b = Context::new(domain(5), "").unwrap();
        let talker = Node::new(&a, "talker", "/").unwrap();
        let listener = Node::new(&b, "listener", "/").unwrap();
        // A deadline of 100 ms, and a best-effort publisher.
        let offered = Qos {
            reliable: false,
            deadline_ns: 100_000_000,
            ..QOS
        };
        let publisher = PublisherEntity::new(&talker, ty.clone(), "rt/events", &offered).unwrap();
        assert!(publisher.event(EventKind::SubscriptionMatched).is_none());
        let matched = publisher.event(EventKind::PublicationMatched).unwrap();
        let incompatible = publisher.event(EventKind::OfferedQosIncompatible).unwrap();
        let missed = publisher.event(EventKind::OfferedDeadlineMissed).unwrap();
        assert!(!matched.ready());
        assert_eq!(matched.take(), EventStatus::default());

        // A subscription that asks for reliable does not fit.
        let strict =
            SubscriptionEntity::new(&listener, ty.clone(), "rt/events", &QOS, false).unwrap();
        assert!(strict.event(EventKind::PublicationMatched).is_none());
        let requested = strict.event(EventKind::RequestedQosIncompatible).unwrap();
        let wait_set = WaitSetEntity::new();
        let mut events = [Some(&incompatible), Some(&matched), Some(&requested)];
        // Both sides may not have found it at the same wait.
        until("incompatible", || {
            let mut e = [Some(&incompatible), Some(&requested)];
            let _ = wait_set.wait(
                &mut [],
                &mut [],
                &mut [],
                &mut [],
                &mut e,
                Some(Duration::from_millis(100)),
            );
            incompatible.ready() && requested.ready()
        });
        assert!(
            wait_set
                .wait(
                    &mut [],
                    &mut [],
                    &mut [],
                    &mut [],
                    &mut events,
                    Some(Duration::ZERO)
                )
                .unwrap()
        );
        assert!(events[0].is_some() && events[1].is_none() && events[2].is_some());
        for e in [&incompatible, &requested] {
            let status = e.take();
            assert_eq!((status.total_count, status.total_count_change), (1, 1));
            // RELIABILITY.
            assert_eq!(status.last_policy_id, 11);
            assert!(!e.ready());
            assert_eq!(e.take().total_count_change, 0);
        }

        // One that fits is matched, and counted by a callback set later.
        let fits = Qos {
            reliable: false,
            deadline_ns: 200_000_000,
            ..QOS
        };
        let subscription =
            SubscriptionEntity::new(&listener, ty.clone(), "rt/events", &fits, false).unwrap();
        let found = subscription.event(EventKind::SubscriptionMatched).unwrap();
        until("matched", || matched.ready() && found.ready());
        static CALLS: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);
        unsafe extern "C" fn count(_: *const c_void, n: usize) {
            CALLS.fetch_add(n, std::sync::atomic::Ordering::SeqCst);
        }
        matched.set_callback(Some((count, std::ptr::null())));
        assert_eq!(CALLS.load(std::sync::atomic::Ordering::SeqCst), 1);
        let status = matched.take();
        assert_eq!((status.total_count, status.total_count_change), (1, 1));
        assert_eq!((status.current_count, status.current_count_change), (1, 1));

        // Nothing is written: both miss their deadlines.
        let late = subscription
            .event(EventKind::RequestedDeadlineMissed)
            .unwrap();
        let message = sample();
        unsafe { publisher.publish((&raw const message).cast()) }.unwrap();
        until("deadlines", || missed.ready() && late.ready());
        assert!(missed.take().total_count >= 1);
        assert!(late.take().total_count >= 1);

        // The subscription goes: no longer matched.
        drop(subscription);
        until("unmatched", || matched.ready());
        let status = matched.take();
        assert_eq!((status.total_count, status.total_count_change), (1, 0));
        assert_eq!((status.current_count, status.current_count_change), (0, -1));
        assert_eq!(CALLS.load(std::sync::atomic::Ordering::SeqCst), 2);
        // An event outlives what it is of.
        drop(strict);
        assert_eq!(found.take().total_count, 1);
    }

    #[test]
    fn publishes_and_takes() {
        let ty = outer_type();
        let a = Context::new(domain(0), "").unwrap();
        let b = Context::new(domain(0), "/enclave").unwrap();
        let talker = Node::new(&a, "talker", "/").unwrap();
        let listener = Node::new(&b, "listener", "/ns").unwrap();
        let publisher = PublisherEntity::new(&talker, ty.clone(), "rt/outer", &QOS).unwrap();
        let subscription =
            SubscriptionEntity::new(&listener, ty.clone(), "rt/outer", &QOS, false).unwrap();
        until("matched", || {
            publisher.matched() == 1 && subscription.matched() == 1
        });

        let wait_set = WaitSetEntity::new();
        let none = wait_set
            .wait(
                &mut [Some(&subscription)],
                &mut [],
                &mut [],
                &mut [],
                &mut [],
                Some(Duration::ZERO),
            )
            .unwrap();
        assert!(!none);

        let message = sample();
        unsafe { publisher.publish((&raw const message).cast()) }.unwrap();
        let mut subscriptions = [Some(&subscription)];
        let ready = wait_set
            .wait(
                &mut subscriptions,
                &mut [],
                &mut [],
                &mut [],
                &mut [],
                Some(Duration::from_secs(20)),
            )
            .unwrap();
        assert!(ready && subscriptions[0].is_some());

        let mut taken = Outer::default();
        let info = unsafe { subscription.take((&raw mut taken).cast()) }
            .unwrap()
            .expect("a message");
        assert_eq!(taken, message);
        assert_eq!(info.publisher_gid, publisher.gid());
        assert!(info.source_timestamp > 0 && info.received_timestamp > 0);
        assert_eq!(info.sequence_number, 1);
        assert!(
            unsafe { subscription.take((&raw mut taken).cast()) }
                .unwrap()
                .is_none()
        );
        assert!(
            publisher
                .wait_for_all_acked(Duration::from_secs(20))
                .unwrap()
        );

        // The graph has both nodes and both ends of the topic.
        until("graph", || {
            let graph = a.participant.graph().unwrap();
            graph.node_names().len() == 2
                && graph.publishers("/outer").len() == 1
                && graph.subscriptions("/outer").len() == 1
        });

        // The same as the rmw graph functions ask it, from the side of
        // the listener: the talker is another participant's.
        use crate::graph;
        use std::ffi::CStr;
        let text =
            |p: *const std::ffi::c_char| unsafe { CStr::from_ptr(p) }.to_str().unwrap().to_string();
        until("graph of b", || {
            let g = b.graph().unwrap();
            g.nodes.len() == 2 && graph::count(&g, graph::Kind::Publishers, "/outer") == 1
        });
        let g = b.graph().unwrap();
        let nodes = graph::node_names(&g);
        let row = |r: usize| (0..3).map(|c| text(nodes.get(r, c))).collect::<Vec<_>>();
        assert_eq!(row(0), ["listener", "/ns", "/enclave"]);
        assert_eq!(row(1), ["talker", "/", "/"]);
        assert!(graph::has_node(&g, "/ns", "listener"));
        assert!(!graph::has_node(&g, "/", "listener"));

        let topics = graph::names_and_types(&g, graph::Kind::Topics, None, false);
        let outer = topics
            .0
            .iter()
            .position(|r| r[0].to_str() == Ok("/outer"))
            .expect("/outer");
        assert_eq!(topics.0[outer].len(), 2);
        assert_eq!(text(topics.get(outer, 1)), ty.ros_name());
        let raw = graph::names_and_types(&g, graph::Kind::Topics, None, true);
        assert!(raw.0.iter().any(|r| r[0].to_str() == Ok("rt/outer")));
        assert!(
            raw.0
                .iter()
                .any(|r| r[0].to_str() == Ok("ros_discovery_info"))
        );
        let published =
            graph::names_and_types(&g, graph::Kind::Publishers, Some(("/", "talker")), false);
        assert_eq!(published.0.len(), 1);
        let subscribed =
            graph::names_and_types(&g, graph::Kind::Subscriptions, Some(("/", "talker")), false);
        assert!(subscribed.0.is_empty());
        assert_eq!(graph::count(&g, graph::Kind::Subscriptions, "/outer"), 1);
        assert_eq!(graph::count(&g, graph::Kind::Publishers, "/other"), 0);

        // The publisher, known by discovery alone: no history.
        let publishers = graph::endpoints(&g, true, "/outer", false);
        assert_eq!(publishers.len(), 1);
        let info = publishers.get(0).unwrap();
        assert_eq!(text(info.node_name), "talker");
        assert_eq!(text(info.node_namespace), "/");
        assert_eq!(text(info.type_name), ty.ros_name());
        assert_eq!(info.gid, publisher.gid());
        assert!(info.reliable && !info.transient_local);
        assert_eq!(info.history, graph::HISTORY_UNKNOWN);
        assert_eq!(info.liveliness, graph::LIVELINESS_AUTOMATIC);
        assert_eq!(info.deadline_ns, INFINITE);
        assert_eq!(info.lease_ns, INFINITE);
        // The subscription is the listener's own: all of its QoS.
        let subscriptions = graph::endpoints(&g, false, "rt/outer", true);
        assert_eq!(subscriptions.len(), 1);
        let info = subscriptions.get(0).unwrap();
        assert_eq!(text(info.node_name), "listener");
        assert!(text(info.type_name).contains("::dds_::"));
        assert_eq!((info.history, info.depth), (graph::HISTORY_KEEP_LAST, 10));
        assert!(graph::endpoints(&g, true, "/nothing", false).is_empty());
    }

    #[test]
    fn a_client_asks_and_a_service_answers() {
        use crate::services::{ClientEntity, ServiceEntity};
        // Any two types do for a request and a response.
        let ty = outer_type();
        let a = Context::new(domain(3), "").unwrap();
        let b = Context::new(domain(3), "").unwrap();
        let server = Node::new(&a, "server", "/").unwrap();
        let asker = Node::new(&b, "asker", "/").unwrap();
        let service =
            ServiceEntity::new(&server, ty.clone(), ty.clone(), "/ask", &QOS, None).unwrap();
        let client = ClientEntity::new(&asker, ty.clone(), ty.clone(), "/ask", &QOS, None).unwrap();
        until("service", || client.server_available());

        let wait_set = WaitSetEntity::new();
        let nothing = wait_set
            .wait(
                &mut [],
                &mut [],
                &mut [Some(&service)],
                &mut [Some(&client)],
                &mut [],
                Some(Duration::from_millis(30)),
            )
            .unwrap();
        assert!(!nothing);

        let mut request = sample();
        let first = unsafe { client.send_request((&raw const request).cast()) }.unwrap();
        request.name = b"again".to_vec();
        let second = unsafe { client.send_request((&raw const request).cast()) }.unwrap();
        assert_eq!(second, first + 1);

        for (sequence, name) in [(first, b"hi".to_vec()), (second, b"again".to_vec())] {
            let mut services = [Some(&service)];
            let ready = wait_set
                .wait(
                    &mut [],
                    &mut [],
                    &mut services,
                    &mut [],
                    &mut [],
                    Some(Duration::from_secs(20)),
                )
                .unwrap();
            assert!(ready && services[0].is_some());
            let mut taken = Outer::default();
            let info = unsafe { service.take_request((&raw mut taken).cast()) }
                .unwrap()
                .expect("a request");
            assert_eq!(taken.name, name);
            assert_eq!(info.sequence_number, sequence);
            assert!(info.source_timestamp > 0 && info.received_timestamp > 0);
            // The response says which request it answers.
            taken.name.extend_from_slice(b" back");
            unsafe {
                service.send_response(
                    info.writer_guid,
                    info.sequence_number,
                    (&raw const taken).cast(),
                )
            }
            .unwrap();

            let mut clients = [Some(&client)];
            let ready = wait_set
                .wait(
                    &mut [],
                    &mut [],
                    &mut [],
                    &mut clients,
                    &mut [],
                    Some(Duration::from_secs(20)),
                )
                .unwrap();
            assert!(ready && clients[0].is_some());
            let mut response = Outer::default();
            let info = unsafe { client.take_response((&raw mut response).cast()) }
                .unwrap()
                .expect("a response");
            assert_eq!(response.name, [name, b" back".to_vec()].concat());
            assert_eq!(info.sequence_number, sequence);
            assert_eq!(info.writer_guid, client.gid());
        }
        let mut taken = Outer::default();
        assert!(
            unsafe { service.take_request((&raw mut taken).cast()) }
                .unwrap()
                .is_none()
        );
        assert!(
            unsafe { client.take_response((&raw mut taken).cast()) }
                .unwrap()
                .is_none()
        );

        // The graph has the service, with its server and its client.
        until("graph", || {
            let g = b.graph().unwrap();
            crate::graph::count(&g, crate::graph::Kind::Servers, "/ask") == 1
                && crate::graph::count(&g, crate::graph::Kind::Clients, "/ask") == 1
        });
    }

    #[test]
    fn ignores_its_own_publications_when_asked() {
        let ty = outer_type();
        let ctx = Context::new(domain(1), "").unwrap();
        let node = Node::new(&ctx, "both", "/").unwrap();
        let publisher = PublisherEntity::new(&node, ty.clone(), "rt/own", &QOS).unwrap();
        let all = SubscriptionEntity::new(&node, ty.clone(), "rt/own", &QOS, false).unwrap();
        let others = SubscriptionEntity::new(&node, ty.clone(), "rt/own", &QOS, true).unwrap();
        until("matched", || publisher.matched() == 2);
        let message = sample();
        unsafe { publisher.publish((&raw const message).cast()) }.unwrap();
        let mut taken = Outer::default();
        until("taken", || {
            unsafe { all.take((&raw mut taken).cast()) }
                .unwrap()
                .is_some()
        });
        assert_eq!(taken, message);
        assert!(
            publisher
                .wait_for_all_acked(Duration::from_secs(20))
                .unwrap()
        );
        assert!(
            unsafe { others.take((&raw mut taken).cast()) }
                .unwrap()
                .is_none()
        );
    }

    #[test]
    fn guards_wake_a_wait_once() {
        let wait_set = WaitSetEntity::new();
        let (first, second) = (Guard::new(), Guard::new());
        let mut guards = [Some(&first), Some(&second)];
        let started = Instant::now();
        let ready = wait_set
            .wait(
                &mut [],
                &mut guards,
                &mut [],
                &mut [],
                &mut [],
                Some(Duration::from_millis(50)),
            )
            .unwrap();
        assert!(!ready && guards.iter().all(Option::is_none));
        assert!(started.elapsed() >= Duration::from_millis(50));

        let other = second.clone();
        let trigger = std::thread::spawn(move || {
            std::thread::sleep(Duration::from_millis(50));
            other.trigger();
        });
        let mut guards = [Some(&first), Some(&second)];
        assert!(
            wait_set
                .wait(&mut [], &mut guards, &mut [], &mut [], &mut [], None)
                .unwrap()
        );
        assert!(guards[0].is_none() && guards[1].is_some());
        trigger.join().unwrap();
        // Taken by that wait: not triggered any more.
        let mut guards = [Some(&first), Some(&second)];
        assert!(
            !wait_set
                .wait(
                    &mut [],
                    &mut guards,
                    &mut [],
                    &mut [],
                    &mut [],
                    Some(Duration::ZERO)
                )
                .unwrap()
        );
    }

    static CALLS: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);

    unsafe extern "C" fn count(_: *const c_void, n: usize) {
        CALLS.fetch_add(n, std::sync::atomic::Ordering::SeqCst);
    }

    #[test]
    fn calls_back_for_new_messages() {
        let ty = outer_type();
        let ctx = Context::new(domain(2), "").unwrap();
        let node = Node::new(&ctx, "node", "/").unwrap();
        let publisher = PublisherEntity::new(&node, ty.clone(), "rt/cb", &QOS).unwrap();
        let subscription =
            SubscriptionEntity::new(&node, ty.clone(), "rt/cb", &QOS, false).unwrap();
        until("matched", || publisher.matched() == 1);
        let message = sample();
        let calls = || CALLS.load(std::sync::atomic::Ordering::SeqCst);
        // One before there is a callback: told when it is set.
        unsafe { publisher.publish((&raw const message).cast()) }.unwrap();
        assert!(
            publisher
                .wait_for_all_acked(Duration::from_secs(20))
                .unwrap()
        );
        until("arrived", || subscription.condition.trigger_value());
        assert_eq!(calls(), 0);
        subscription.set_callback(Some((count, std::ptr::null())));
        assert_eq!(calls(), 1);
        unsafe { publisher.publish((&raw const message).cast()) }.unwrap();
        until("called", || calls() == 2);
        subscription.set_callback(None);
    }

    #[test]
    fn refuses_bad_node_names() {
        let ctx = Context::new(domain(3), "").unwrap();
        let node = Node::new(&ctx, "node", "/").unwrap();
        assert!(Node::new(&ctx, "not a name", "/").is_err());
        assert!(Node::new(&ctx, "name", "no_slash").is_err());
        drop(node);
    }
}
