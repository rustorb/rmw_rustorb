//! Events: what happens to a publisher or a subscription besides its
//! messages (a deadline missed, liveliness lost or changed, a QoS that
//! does not fit, a match, messages lost, another type on its topic).
//!
//! Each is a communication status of the DDS writer or reader. A
//! listener, set when the publisher or the subscription is made, is given
//! every change with the status as it is then; the counts are kept here
//! ([`Events`]), with a guard condition per kind that is triggered from a
//! change until the event is taken. What changed "since the last time the
//! status was read" is counted from the last take.

use std::collections::HashMap;
use std::ffi::c_void;
use std::sync::{Arc, Mutex, Weak};

use rustorb_dds::{
    DataReader, DataReaderListener, DataWriter, DataWriterListener, DeadlineMissedStatus,
    GuardCondition, IncompatibleQosStatus, InconsistentTopicStatus, LivelinessChangedStatus,
    LivelinessLostStatus, MatchedStatus, RawSample, SampleLostStatus, StatusMask, Topic,
    TopicListener,
};

use crate::entities::{Listener, NewMessageCallback};

/// The kinds of events, numbered for the C++ side.
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum EventKind {
    /// Of a subscription: publishers became alive or not alive.
    LivelinessChanged = 0,
    /// Of a subscription: no message within the deadline.
    RequestedDeadlineMissed = 1,
    /// Of a subscription: a publisher offers less than it asks for.
    RequestedQosIncompatible = 2,
    /// Of a subscription: messages were lost.
    MessageLost = 3,
    /// Of a subscription: a publisher was matched or no longer is.
    SubscriptionMatched = 4,
    /// Of a publisher: it did not assert its liveliness in time.
    LivelinessLost = 5,
    /// Of a publisher: it wrote nothing within the deadline.
    OfferedDeadlineMissed = 6,
    /// Of a publisher: a subscription asks for more than it offers.
    OfferedQosIncompatible = 7,
    /// Of a publisher: a subscription was matched or no longer is.
    PublicationMatched = 8,
    /// Of a subscription: a publisher or a subscription of another
    /// context has its topic with another type.
    SubscriptionIncompatibleType = 9,
    /// Of a publisher: the same.
    PublisherIncompatibleType = 10,
}

const KINDS: usize = 11;

impl EventKind {
    /// The kind numbered `n`.
    pub fn from_u32(n: u32) -> Option<EventKind> {
        use EventKind::*;
        [
            LivelinessChanged,
            RequestedDeadlineMissed,
            RequestedQosIncompatible,
            MessageLost,
            SubscriptionMatched,
            LivelinessLost,
            OfferedDeadlineMissed,
            OfferedQosIncompatible,
            PublicationMatched,
            SubscriptionIncompatibleType,
            PublisherIncompatibleType,
        ]
        .get(n as usize)
        .copied()
    }

    /// Whether it is an event of a publisher (or else of a
    /// subscription).
    pub fn of_publisher(self) -> bool {
        use EventKind::*;
        matches!(
            self,
            LivelinessLost
                | OfferedDeadlineMissed
                | OfferedQosIncompatible
                | PublicationMatched
                | PublisherIncompatibleType
        )
    }
}

/// The status of an event, for the C++ side: the counts its kind has,
/// the others 0.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct EventStatus {
    /// How many times in all (deadlines missed, incompatible endpoints
    /// found, matches made, messages lost, liveliness lost).
    pub total_count: u64,
    /// `total_count` since the last take.
    pub total_count_change: u64,
    /// Matched: how many now. Liveliness changed: how many alive.
    pub current_count: u64,
    /// `current_count` since the last take.
    pub current_count_change: i64,
    /// Liveliness changed: how many not alive.
    pub not_alive_count: u64,
    /// `not_alive_count` since the last take.
    pub not_alive_count_change: i64,
    /// QoS incompatible: the id DDS gives the last policy that did not
    /// fit (DURABILITY 2, DEADLINE 4, LIVELINESS 8, RELIABILITY 11); 0
    /// when none.
    pub last_policy_id: u32,
}

/// The counts of a kind as the last change left them, and as they were
/// at the last take.
#[derive(Default)]
struct Slot {
    now: EventStatus,
    taken: EventStatus,
    listener: Listener,
}

/// The events of a publisher or of a subscription.
pub(crate) struct Events {
    slots: [(Mutex<Slot>, GuardCondition); KINDS],
}

impl Events {
    pub(crate) fn new() -> Arc<Events> {
        Arc::new(Events {
            slots: std::array::from_fn(|_| Default::default()),
        })
    }

    /// A change of `kind`: `set` writes the counts as they are now.
    fn changed(&self, kind: EventKind, set: impl FnOnce(&mut EventStatus)) {
        let (slot, guard) = &self.slots[kind as usize];
        let mut slot = slot.lock().unwrap_or_else(|e| e.into_inner());
        set(&mut slot.now);
        guard.set_trigger_value(true);
        match slot.listener.callback {
            Some((f, user_data)) => unsafe { f(user_data as *const c_void, 1) },
            None => slot.listener.unread = slot.listener.unread.saturating_add(1),
        }
    }

    fn total(&self, kind: EventKind, total: u32) {
        self.changed(kind, |s| s.total_count = u64::from(total));
    }

    fn matched(&self, kind: EventKind, m: &MatchedStatus) {
        self.changed(kind, |s| {
            s.total_count = u64::from(m.total_count);
            s.current_count = u64::from(m.current_count);
        });
    }

    fn incompatible(&self, kind: EventKind, q: &IncompatibleQosStatus) {
        self.changed(kind, |s| {
            s.total_count = u64::from(q.total_count);
            s.last_policy_id = q.last_policy_id.map_or(0, |p| p.0);
        });
    }
}

/// The publishers and subscriptions of a context by their DDS topic,
/// for the incompatible type events: DDS tells of a topic that another
/// participant has with another type (INCONSISTENT_TOPIC), not of a
/// writer or a reader.
#[derive(Clone, Default)]
pub(crate) struct TopicEvents(Arc<Mutex<TopicMap>>);

type TopicMap = HashMap<String, Vec<(Weak<Events>, EventKind)>>;

impl TopicEvents {
    /// Counts `events`, of a publisher or else of a subscription, among
    /// those of `topic`.
    pub(crate) fn watch(&self, topic: &Topic<RawSample>, events: &Arc<Events>, publisher: bool) {
        let kind = if publisher {
            EventKind::PublisherIncompatibleType
        } else {
            EventKind::SubscriptionIncompatibleType
        };
        let mut map = self.0.lock().unwrap_or_else(|e| e.into_inner());
        map.retain(|_, of| {
            of.retain(|(e, _)| e.strong_count() > 0);
            !of.is_empty()
        });
        map.entry(topic.name().to_owned())
            .or_default()
            .push((Arc::downgrade(events), kind));
        // One listener per topic name in the participant: set again, it
        // is the same.
        topic.set_listener(self.clone(), StatusMask::INCONSISTENT_TOPIC);
    }
}

impl TopicListener for TopicEvents {
    fn on_inconsistent_topic(&self, topic_name: &str, _: InconsistentTopicStatus) {
        let of: Vec<(Arc<Events>, EventKind)> = self
            .0
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .get(topic_name)
            .into_iter()
            .flatten()
            .filter_map(|(e, kind)| Some((e.upgrade()?, *kind)))
            .collect();
        for (events, kind) in of {
            events.changed(kind, |s| s.total_count += 1);
        }
    }
}

/// The listener of the writer of a publisher.
pub(crate) struct WriterEvents(pub(crate) Arc<Events>);

impl DataWriterListener<RawSample> for WriterEvents {
    fn on_publication_matched(&self, _: &DataWriter<RawSample>, status: MatchedStatus) {
        self.0.matched(EventKind::PublicationMatched, &status);
    }

    fn on_liveliness_lost(&self, _: &DataWriter<RawSample>, status: LivelinessLostStatus) {
        self.0.total(EventKind::LivelinessLost, status.total_count);
    }

    fn on_offered_deadline_missed(&self, _: &DataWriter<RawSample>, status: DeadlineMissedStatus) {
        self.0
            .total(EventKind::OfferedDeadlineMissed, status.total_count);
    }

    fn on_offered_incompatible_qos(
        &self,
        _: &DataWriter<RawSample>,
        status: IncompatibleQosStatus,
    ) {
        self.0
            .incompatible(EventKind::OfferedQosIncompatible, &status);
    }
}

/// The listener of the reader of a subscription: its events, and the
/// arrival of messages (`messages`).
pub(crate) struct ReaderEvents {
    pub(crate) events: Arc<Events>,
    pub(crate) messages: Arc<Mutex<Listener>>,
}

impl DataReaderListener<RawSample> for ReaderEvents {
    fn on_data_available(&self, _: &DataReader<RawSample>) {
        let mut l = self.messages.lock().unwrap_or_else(|e| e.into_inner());
        match l.callback {
            Some((f, user_data)) => unsafe { f(user_data as *const c_void, 1) },
            None => l.unread = l.unread.saturating_add(1),
        }
    }

    fn on_subscription_matched(&self, _: &DataReader<RawSample>, status: MatchedStatus) {
        self.events.matched(EventKind::SubscriptionMatched, &status);
    }

    fn on_liveliness_changed(&self, _: &DataReader<RawSample>, status: LivelinessChangedStatus) {
        self.events.changed(EventKind::LivelinessChanged, |s| {
            s.current_count = u64::from(status.alive_count);
            s.not_alive_count = u64::from(status.not_alive_count);
        });
    }

    fn on_requested_deadline_missed(
        &self,
        _: &DataReader<RawSample>,
        status: DeadlineMissedStatus,
    ) {
        self.events
            .total(EventKind::RequestedDeadlineMissed, status.total_count);
    }

    fn on_requested_incompatible_qos(
        &self,
        _: &DataReader<RawSample>,
        status: IncompatibleQosStatus,
    ) {
        self.events
            .incompatible(EventKind::RequestedQosIncompatible, &status);
    }

    fn on_sample_lost(&self, _: &DataReader<RawSample>, status: SampleLostStatus) {
        self.events
            .total(EventKind::MessageLost, status.total_count);
    }
}

/// An event of a publisher or of a subscription: one kind of what
/// happens to it. It can outlive the publisher or the subscription;
/// nothing happens to it then.
pub struct EventEntity {
    events: Arc<Events>,
    kind: EventKind,
}

impl EventEntity {
    pub(crate) fn new(events: &Arc<Events>, kind: EventKind) -> EventEntity {
        EventEntity {
            events: events.clone(),
            kind,
        }
    }

    fn slot(&self) -> &(Mutex<Slot>, GuardCondition) {
        &self.events.slots[self.kind as usize]
    }

    /// The condition that is triggered from a change until the take.
    pub(crate) fn condition(&self) -> &GuardCondition {
        &self.slot().1
    }

    /// Whether something happened since the last take.
    pub fn ready(&self) -> bool {
        self.condition().trigger_value()
    }

    /// The status as it is now, with what changed since the last take.
    pub fn take(&self) -> EventStatus {
        let (slot, guard) = self.slot();
        let mut slot = slot.lock().unwrap_or_else(|e| e.into_inner());
        guard.set_trigger_value(false);
        let (now, taken) = (slot.now, slot.taken);
        let change = |a: u64, b: u64| a as i64 - b as i64;
        slot.taken = now;
        EventStatus {
            total_count_change: now.total_count.saturating_sub(taken.total_count),
            current_count_change: change(now.current_count, taken.current_count),
            not_alive_count_change: change(now.not_alive_count, taken.not_alive_count),
            ..now
        }
    }

    /// Sets, or with `None` removes, the function called when the event
    /// happens. It is called at once for the times it happened while
    /// there was none.
    pub fn set_callback(&self, callback: Option<(NewMessageCallback, *const c_void)>) {
        let mut slot = self.slot().0.lock().unwrap_or_else(|e| e.into_inner());
        slot.listener.callback = callback.map(|(f, user_data)| (f, user_data as usize));
        if let Some((f, user_data)) = callback {
            let unread = std::mem::take(&mut slot.listener.unread);
            if unread > 0 {
                unsafe { f(user_data, unread) };
            }
        }
    }
}
