//! The functions the C++ side calls (`rrmw_*`, declared in `../src/core.h`).
//!
//! A function that fails returns false or null, and the reason is kept
//! for the thread: [`rrmw_last_error`] gives it.

use std::cell::RefCell;
use std::ffi::{CStr, CString, c_char, c_void};
use std::sync::Arc;
use std::time::Duration;

use crate::entities::{
    Context, Guard, INFINITE, MessageInfo, NewMessageCallback, Node, PublisherEntity, Qos,
    SubscriptionEntity, WaitSetEntity,
};
use crate::events::{EventEntity, EventKind, EventStatus};
use crate::graph::{self, EndpointInfo, Endpoints, Kind, Rows};
use crate::services::{ClientEntity, ServiceEntity, ServiceInfo};
use crate::types::{MessageType, TypeDesc};

thread_local! {
    static LAST_ERROR: RefCell<CString> = RefCell::new(CString::default());
}

/// Keeps `what` as the reason of the failure on this thread.
pub(crate) fn set_error(what: impl std::fmt::Display) {
    let text = what.to_string().replace('\0', " ");
    LAST_ERROR.with(|e| *e.borrow_mut() = CString::new(text).unwrap_or_default());
}

/// Why the last `rrmw_*` function that failed on this thread failed. The
/// string is valid until the next failure on the thread.
#[unsafe(no_mangle)]
pub extern "C" fn rrmw_last_error() -> *const c_char {
    LAST_ERROR.with(|e| e.borrow().as_ptr())
}

/// A message type, from its description. Null when the description
/// cannot be used. Freed with [`rrmw_type_free`].
///
/// # Safety
///
/// As [`MessageType::from_desc`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_type_new(desc: *const TypeDesc) -> *const MessageType {
    match unsafe { MessageType::from_desc(desc) } {
        Ok(t) => Arc::into_raw(t),
        Err(e) => {
            set_error(e);
            std::ptr::null()
        }
    }
}

/// Frees a type of [`rrmw_type_new`]. Null is ignored.
///
/// # Safety
///
/// `ty` must come from [`rrmw_type_new`] and not be used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_type_free(ty: *const MessageType) {
    if !ty.is_null() {
        drop(unsafe { Arc::from_raw(ty) });
    }
}

/// Serializes the message at `message`. `reserve` is called once, with
/// `context` and the length of the payload, and gives where to write it
/// (null: no memory).
///
/// # Safety
///
/// `ty` must be a type of [`rrmw_type_new`], `message` a valid message of
/// it, and `reserve` must give `len` writable octets or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_serialize(
    ty: *const MessageType,
    message: *const c_void,
    context: *mut c_void,
    reserve: unsafe extern "C" fn(context: *mut c_void, len: usize) -> *mut u8,
) -> bool {
    let ty = unsafe { &*ty };
    let bytes = match unsafe { ty.serialize(message) } {
        Ok(b) => b,
        Err(e) => {
            set_error(e);
            return false;
        }
    };
    let to = unsafe { reserve(context, bytes.len()) };
    if to.is_null() {
        set_error(format_args!("no memory for {} octets", bytes.len()));
        return false;
    }
    unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), to, bytes.len()) };
    true
}

/// Reads the payload of `len` octets at `data` into the message at
/// `message`.
///
/// # Safety
///
/// `ty` must be a type of [`rrmw_type_new`], `message` a valid,
/// initialized message of it, and `data` must point to `len` octets.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_deserialize(
    ty: *const MessageType,
    data: *const u8,
    len: usize,
    message: *mut c_void,
) -> bool {
    let ty = unsafe { &*ty };
    let payload = if len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(data, len) }
    };
    match unsafe { ty.deserialize(payload, message) } {
        Ok(()) => true,
        Err(e) => {
            set_error(e);
            false
        }
    }
}

// ---- Contexts, nodes, publishers, subscriptions, waiting ----

/// The text at `p`; empty for null.
unsafe fn text<'a>(p: *const c_char) -> std::borrow::Cow<'a, str> {
    if p.is_null() {
        "".into()
    } else {
        unsafe { CStr::from_ptr(p) }.to_string_lossy()
    }
}

/// A box for the C++ side, or null with the reason kept.
fn boxed<T>(made: Result<T, crate::types::Error>) -> *mut T {
    match made {
        Ok(v) => Box::into_raw(Box::new(v)),
        Err(e) => {
            set_error(e);
            std::ptr::null_mut()
        }
    }
}

unsafe fn unbox<T>(p: *mut T) {
    if !p.is_null() {
        drop(unsafe { Box::from_raw(p) });
    }
}

/// A clone of the type behind a pointer of [`rrmw_type_new`].
unsafe fn shared(ty: *const MessageType) -> Arc<MessageType> {
    unsafe {
        Arc::increment_strong_count(ty);
        Arc::from_raw(ty)
    }
}

/// A context: a participant in DDS domain `domain_id`, of `enclave`
/// (null or empty: `/`), with DDS Security from the directory
/// `security_root` unless it is null or empty (see
/// [`Context::with_security`]). Null when it cannot be made.
///
/// # Safety
///
/// `enclave` and `security_root` must be null or C strings.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_context_new(
    domain_id: u32,
    enclave: *const c_char,
    security_root: *const c_char,
    enforce_security: bool,
) -> *const Context {
    let root = unsafe { text(security_root) };
    let root = (!root.is_empty()).then(|| std::path::Path::new(&*root));
    match Context::with_security(domain_id, &unsafe { text(enclave) }, root, enforce_security) {
        Ok(c) => Arc::into_raw(c),
        Err(e) => {
            set_error(e);
            std::ptr::null()
        }
    }
}

/// Frees a context. Its participant is gone when its nodes are too.
///
/// # Safety
///
/// `ctx` must come from [`rrmw_context_new`] and not be used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_context_free(ctx: *const Context) {
    if !ctx.is_null() {
        drop(unsafe { Arc::from_raw(ctx) });
    }
}

/// The guard condition triggered when the graph may have changed. It
/// lives as long as the context.
///
/// # Safety
///
/// `ctx` must be a context.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_context_graph_guard(ctx: *const Context) -> *const Guard {
    unsafe { &*ctx }.graph_condition()
}

/// A node. Null when it cannot be made.
///
/// # Safety
///
/// `ctx` must be a context, `name` and `namespace` C strings.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_node_new(
    ctx: *const Context,
    name: *const c_char,
    namespace: *const c_char,
) -> *mut Node {
    let ctx = unsafe {
        Arc::increment_strong_count(ctx);
        Arc::from_raw(ctx)
    };
    boxed(Node::new(&ctx, &unsafe { text(name) }, &unsafe {
        text(namespace)
    }))
}

/// Frees a node.
///
/// # Safety
///
/// `node` must come from [`rrmw_node_new`] and not be used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_node_free(node: *mut Node) {
    unsafe { unbox(node) }
}

/// A publisher of `ty` on DDS topic `dds_topic`. Null when it cannot be
/// made.
///
/// # Safety
///
/// `node` must be a node, `ty` a type of [`rrmw_type_new`], `dds_topic`
/// a C string and `qos` valid.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_new(
    node: *const Node,
    ty: *const MessageType,
    dds_topic: *const c_char,
    qos: *const Qos,
) -> *mut PublisherEntity {
    boxed(PublisherEntity::new(
        unsafe { &*node },
        unsafe { shared(ty) },
        &unsafe { text(dds_topic) },
        unsafe { &*qos },
    ))
}

/// Frees a publisher.
///
/// # Safety
///
/// `publisher` must come from [`rrmw_publisher_new`] and not be used
/// after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_free(publisher: *mut PublisherEntity) {
    unsafe { unbox(publisher) }
}

/// Writes the 16 octets of the GID of a publisher to `gid`.
///
/// # Safety
///
/// `publisher` must be a publisher, `gid` room for 16 octets.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_gid(publisher: *const PublisherEntity, gid: *mut u8) {
    let bytes = unsafe { &*publisher }.gid();
    unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), gid, 16) };
}

fn done(result: Result<(), crate::types::Error>) -> bool {
    result.map_err(set_error).is_ok()
}

/// Publishes the message at `message`.
///
/// # Safety
///
/// `publisher` must be a publisher, `message` a valid message of its
/// type.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publish(
    publisher: *const PublisherEntity,
    message: *const c_void,
) -> bool {
    done(unsafe { (*publisher).publish(message) })
}

/// Publishes a message already serialized.
///
/// # Safety
///
/// `publisher` must be a publisher, `data` must point to `len` octets.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publish_serialized(
    publisher: *const PublisherEntity,
    data: *const u8,
    len: usize,
) -> bool {
    let payload = if len == 0 {
        &[][..]
    } else {
        unsafe { std::slice::from_raw_parts(data, len) }
    };
    done(unsafe { &*publisher }.publish_serialized(payload))
}

/// Whether a publisher lends messages.
///
/// # Safety
///
/// `publisher` must be a publisher.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_can_loan(publisher: *const PublisherEntity) -> bool {
    unsafe { &*publisher }.can_loan()
}

/// Lends a message of a publisher, to fill. Null when it cannot.
///
/// # Safety
///
/// `publisher` must be a publisher.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_borrow(publisher: *const PublisherEntity) -> *mut c_void {
    match unsafe { &*publisher }.borrow() {
        Ok(m) => m,
        Err(e) => {
            set_error(e);
            std::ptr::null_mut()
        }
    }
}

/// Takes back a message that [`rrmw_publisher_borrow`] lent. False when
/// it is not one.
///
/// # Safety
///
/// `publisher` must be a publisher.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_return_loan(
    publisher: *const PublisherEntity,
    message: *mut c_void,
) -> bool {
    done(unsafe { &*publisher }.return_loan(message))
}

/// Publishes a message that [`rrmw_publisher_borrow`] lent, which ends
/// the loan.
///
/// # Safety
///
/// `publisher` must be a publisher.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publish_loaned(
    publisher: *const PublisherEntity,
    message: *mut c_void,
) -> bool {
    done(unsafe { &*publisher }.publish_loaned(message))
}

/// How many subscriptions a publisher is matched with.
///
/// # Safety
///
/// `publisher` must be a publisher.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_matched(publisher: *const PublisherEntity) -> usize {
    unsafe { &*publisher }.matched()
}

fn timeout(ns: u64) -> Option<Duration> {
    (ns != INFINITE).then(|| Duration::from_nanos(ns))
}

/// Waits until the reliable subscriptions have all that was published,
/// at most `timeout_ns` nanoseconds (`UINT64_MAX`: without end). 1 when
/// they have, 0 when the time passed first, -1 for an error.
///
/// # Safety
///
/// `publisher` must be a publisher.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_wait_for_all_acked(
    publisher: *const PublisherEntity,
    timeout_ns: u64,
) -> i32 {
    let wait = timeout(timeout_ns).unwrap_or(Duration::MAX);
    match unsafe { &*publisher }.wait_for_all_acked(wait) {
        Ok(acked) => i32::from(acked),
        Err(e) => {
            set_error(e);
            -1
        }
    }
}

/// Asserts the liveliness of a publisher.
///
/// # Safety
///
/// `publisher` must be a publisher.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_assert_liveliness(
    publisher: *const PublisherEntity,
) -> bool {
    done(unsafe { &*publisher }.assert_liveliness())
}

/// A subscription to `ty` on DDS topic `dds_topic`. Null when it cannot
/// be made.
///
/// # Safety
///
/// As [`rrmw_publisher_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_subscription_new(
    node: *const Node,
    ty: *const MessageType,
    dds_topic: *const c_char,
    qos: *const Qos,
    ignore_local_publications: bool,
) -> *mut SubscriptionEntity {
    boxed(SubscriptionEntity::new(
        unsafe { &*node },
        unsafe { shared(ty) },
        &unsafe { text(dds_topic) },
        unsafe { &*qos },
        ignore_local_publications,
    ))
}

/// Frees a subscription.
///
/// # Safety
///
/// `subscription` must come from [`rrmw_subscription_new`] and not be
/// used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_subscription_free(subscription: *mut SubscriptionEntity) {
    unsafe { unbox(subscription) }
}

/// Gives a subscription a content filter, or none when `expression` is
/// null or empty. False with the reason kept, and the filter as it was.
///
/// # Safety
///
/// `subscription` must be live, `expression` null or a C string, and
/// `parameters` point to `count` C strings.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_subscription_set_filter(
    subscription: *const SubscriptionEntity,
    expression: *const c_char,
    parameters: *const *const c_char,
    count: usize,
) -> bool {
    let expression = unsafe { text(expression) };
    let parameters: Vec<String> = (0..count)
        .map(|i| unsafe { text(*parameters.add(i)) }.into_owned())
        .collect();
    let filter = (!expression.is_empty()).then_some((&*expression, &parameters[..]));
    match unsafe { &*subscription }.set_content_filter(filter) {
        Ok(()) => true,
        Err(e) => {
            set_error(e);
            false
        }
    }
}

/// Shows the content filter of a subscription to `visit`: its
/// expression and its `count` parameters, C strings that live for the
/// call. 1 when it has one, 0 when it has none (`visit` is not called),
/// -1 for an error.
///
/// # Safety
///
/// `subscription` must be live and `visit` callable with `context`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_subscription_filter(
    subscription: *const SubscriptionEntity,
    visit: unsafe extern "C" fn(
        context: *mut c_void,
        expression: *const c_char,
        parameters: *const *const c_char,
        count: usize,
    ),
    context: *mut c_void,
) -> i32 {
    let c = |s: String| std::ffi::CString::new(s).unwrap_or_default();
    match unsafe { &*subscription }.content_filter() {
        Ok(Some((expression, parameters))) => {
            let expression = c(expression);
            let parameters: Vec<_> = parameters.into_iter().map(c).collect();
            let pointers: Vec<_> = parameters.iter().map(|p| p.as_ptr()).collect();
            unsafe {
                visit(
                    context,
                    expression.as_ptr(),
                    pointers.as_ptr(),
                    pointers.len(),
                )
            };
            1
        }
        Ok(None) => 0,
        Err(e) => {
            set_error(e);
            -1
        }
    }
}

/// Takes the next message into the message at `message`. 1 when one was
/// taken (`info` is filled when not null), 0 when there is none, -1 for
/// an error (the message taken is lost).
///
/// # Safety
///
/// `subscription` must be a subscription, `message` a valid, initialized
/// message of its type, `info` null or valid.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_take(
    subscription: *const SubscriptionEntity,
    message: *mut c_void,
    info: *mut MessageInfo,
) -> i32 {
    match unsafe { (*subscription).take(message) } {
        Ok(Some(i)) => {
            if !info.is_null() {
                unsafe { *info = i };
            }
            1
        }
        Ok(None) => 0,
        Err(e) => {
            set_error(e);
            -1
        }
    }
}

/// Takes the next message as it came: `reserve` gives where to write its
/// octets, as for [`rrmw_serialize`]. Returns as [`rrmw_take`].
///
/// # Safety
///
/// `subscription` must be a subscription, `reserve` as for
/// [`rrmw_serialize`], `info` null or valid.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_take_serialized(
    subscription: *const SubscriptionEntity,
    context: *mut c_void,
    reserve: unsafe extern "C" fn(context: *mut c_void, len: usize) -> *mut u8,
    info: *mut MessageInfo,
) -> i32 {
    let Some((payload, i)) = unsafe { &*subscription }.take_serialized() else {
        return 0;
    };
    let to = unsafe { reserve(context, payload.len()) };
    if to.is_null() {
        set_error(format_args!("no memory for {} octets", payload.len()));
        return -1;
    }
    unsafe { std::ptr::copy_nonoverlapping(payload.as_ptr(), to, payload.len()) };
    if !info.is_null() {
        unsafe { *info = i };
    }
    1
}

/// Whether a subscription lends messages.
///
/// # Safety
///
/// `subscription` must be a subscription.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_subscription_can_loan(
    subscription: *const SubscriptionEntity,
) -> bool {
    unsafe { &*subscription }.can_loan()
}

/// Takes the next message and lends it at `message`, to read, until
/// [`rrmw_subscription_return_loan`]. Returns as [`rrmw_take`].
///
/// # Safety
///
/// `subscription` must be a subscription, `message` valid, `info` null
/// or valid.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_take_loaned(
    subscription: *const SubscriptionEntity,
    message: *mut *mut c_void,
    info: *mut MessageInfo,
) -> i32 {
    match unsafe { &*subscription }.take_loaned() {
        Ok(Some((m, i))) => {
            unsafe { *message = m };
            if !info.is_null() {
                unsafe { *info = i };
            }
            1
        }
        Ok(None) => 0,
        Err(e) => {
            set_error(e);
            -1
        }
    }
}

/// Ends the loan of a message that [`rrmw_take_loaned`] lent. False when
/// it is not one.
///
/// # Safety
///
/// `subscription` must be a subscription.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_subscription_return_loan(
    subscription: *const SubscriptionEntity,
    message: *mut c_void,
) -> bool {
    done(unsafe { &*subscription }.return_loan(message))
}

/// How many publishers a subscription is matched with.
///
/// # Safety
///
/// `subscription` must be a subscription.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_subscription_matched(
    subscription: *const SubscriptionEntity,
) -> usize {
    unsafe { &*subscription }.matched()
}

/// Sets, or with a null `callback` removes, the function called (from a
/// thread of the middleware) when messages arrive.
///
/// # Safety
///
/// `subscription` must be a subscription; `callback` must be callable
/// with `user_data` until it is replaced or the subscription freed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_subscription_set_callback(
    subscription: *const SubscriptionEntity,
    callback: Option<NewMessageCallback>,
    user_data: *const c_void,
) {
    unsafe { &*subscription }.set_callback(callback.map(|f| (f, user_data)));
}

/// A guard condition.
#[unsafe(no_mangle)]
pub extern "C" fn rrmw_guard_new() -> *mut Guard {
    Box::into_raw(Box::new(Guard::new()))
}

/// Frees a guard condition of [`rrmw_guard_new`].
///
/// # Safety
///
/// `guard` must come from [`rrmw_guard_new`] and not be used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_guard_free(guard: *mut Guard) {
    unsafe { unbox(guard) }
}

/// Triggers a guard condition.
///
/// # Safety
///
/// `guard` must be a guard condition.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_guard_trigger(guard: *const Guard) {
    unsafe { &*guard }.trigger();
}

/// A wait set.
#[unsafe(no_mangle)]
pub extern "C" fn rrmw_wait_set_new() -> *mut WaitSetEntity {
    Box::into_raw(Box::new(WaitSetEntity::new()))
}

/// Frees a wait set.
///
/// # Safety
///
/// `wait_set` must come from [`rrmw_wait_set_new`] and not be used
/// after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_wait_set_free(wait_set: *mut WaitSetEntity) {
    unsafe { unbox(wait_set) }
}

/// Waits until one of the subscriptions has a message, one of the
/// services a request, one of the clients a response, one of the events
/// happened or one of the guard conditions is triggered, at most `timeout_ns` nanoseconds
/// (`UINT64_MAX`: without end). On return the entries that are not
/// ready are null, and the guard conditions left are no longer
/// triggered. 1 when something is ready, 0 when nothing is, -1 for an
/// error.
///
/// # Safety
///
/// `wait_set` must be a wait set; the arrays must hold that many
/// pointers, each null or valid.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_wait(
    wait_set: *const WaitSetEntity,
    subscriptions: *mut *const SubscriptionEntity,
    subscription_count: usize,
    guards: *mut *const Guard,
    guard_count: usize,
    services: *mut *const ServiceEntity,
    service_count: usize,
    clients: *mut *const ClientEntity,
    client_count: usize,
    events: *mut *const EventEntity,
    event_count: usize,
    timeout_ns: u64,
) -> i32 {
    unsafe fn entries<'a, T>(p: *mut *const T, n: usize) -> &'a mut [*const T] {
        if n == 0 {
            &mut []
        } else {
            unsafe { std::slice::from_raw_parts_mut(p, n) }
        }
    }
    fn refs<'a, T>(entries: &[*const T]) -> Vec<Option<&'a T>> {
        entries.iter().map(|p| unsafe { p.as_ref() }).collect()
    }
    fn clear<T>(entries: &mut [*const T], ready: &[Option<&T>]) {
        for (p, r) in entries.iter_mut().zip(ready) {
            if r.is_none() {
                *p = std::ptr::null();
            }
        }
    }
    let subscriptions = unsafe { entries(subscriptions, subscription_count) };
    let guards = unsafe { entries(guards, guard_count) };
    let services = unsafe { entries(services, service_count) };
    let clients = unsafe { entries(clients, client_count) };
    let (mut s, mut g) = (refs(subscriptions), refs(guards));
    let events = unsafe { entries(events, event_count) };
    let (mut sv, mut c, mut ev) = (refs(services), refs(clients), refs(events));
    let ready = match unsafe { &*wait_set }.wait(
        &mut s,
        &mut g,
        &mut sv,
        &mut c,
        &mut ev,
        timeout(timeout_ns),
    ) {
        Ok(ready) => ready,
        Err(e) => {
            set_error(e);
            return -1;
        }
    };
    clear(events, &ev);
    clear(subscriptions, &s);
    clear(guards, &g);
    clear(services, &sv);
    clear(clients, &c);
    i32::from(ready)
}

// ---- Events ----

/// The event of `kind` (an [`EventKind`], by its number) of a publisher.
/// Null when there is no such event of a publisher.
///
/// # Safety
///
/// `publisher` must be a publisher.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_publisher_event(
    publisher: *const PublisherEntity,
    kind: u32,
) -> *mut EventEntity {
    match EventKind::from_u32(kind).and_then(|k| unsafe { &*publisher }.event(k)) {
        Some(e) => Box::into_raw(Box::new(e)),
        None => std::ptr::null_mut(),
    }
}

/// The event of `kind` of a subscription. Null when there is no such
/// event of a subscription.
///
/// # Safety
///
/// `subscription` must be a subscription.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_subscription_event(
    subscription: *const SubscriptionEntity,
    kind: u32,
) -> *mut EventEntity {
    match EventKind::from_u32(kind).and_then(|k| unsafe { &*subscription }.event(k)) {
        Some(e) => Box::into_raw(Box::new(e)),
        None => std::ptr::null_mut(),
    }
}

/// Frees an event. It may be freed after its publisher or subscription.
///
/// # Safety
///
/// `event` must come from [`rrmw_publisher_event`] or
/// [`rrmw_subscription_event`] and not be used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_event_free(event: *mut EventEntity) {
    unsafe { unbox(event) }
}

/// Writes the status of the event to `status`, with what changed since
/// the last take; the event is then no longer ready.
///
/// # Safety
///
/// `event` must be an event, `status` writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_event_take(event: *const EventEntity, status: *mut EventStatus) {
    unsafe { status.write((*event).take()) };
}

/// Sets, or with a null `callback` removes, the function called (from a
/// thread of the middleware) when the event happens.
///
/// # Safety
///
/// As [`rrmw_subscription_set_callback`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_event_set_callback(
    event: *const EventEntity,
    callback: Option<NewMessageCallback>,
    user_data: *const c_void,
) {
    unsafe { &*event }.set_callback(callback.map(|f| (f, user_data)));
}

// ---- Services and clients ----

/// The type hash of a service at `hash`: its version and then its 32
/// octets. None when `hash` is null or the version 0.
unsafe fn service_hash_at(hash: *const u8) -> Option<rustorb_dds_ros2::TypeHash> {
    if hash.is_null() {
        return None;
    }
    let octets = unsafe { std::slice::from_raw_parts(hash, 33) };
    (octets[0] != 0).then(|| rustorb_dds_ros2::TypeHash {
        version: octets[0],
        value: octets[1..].try_into().expect("32 octets"),
    })
}

/// A client of the service `service` (a fully qualified ROS name), whose
/// requests are of `request` and responses of `response`. Null when it
/// cannot be made.
///
/// # Safety
///
/// `node` must be a node, the types types of [`rrmw_type_new`],
/// `service` a C string, `qos` a QoS, `service_hash` null or 33 octets
/// (the version of the type hash of the service and its value), which
/// are then announced.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_client_new(
    node: *const Node,
    request: *const MessageType,
    response: *const MessageType,
    service: *const c_char,
    qos: *const Qos,
    service_hash: *const u8,
) -> *mut ClientEntity {
    boxed(ClientEntity::new(
        unsafe { &*node },
        unsafe { shared(request) },
        unsafe { shared(response) },
        &unsafe { text(service) },
        unsafe { &*qos },
        unsafe { service_hash_at(service_hash) },
    ))
}

/// Frees a client of [`rrmw_client_new`].
///
/// # Safety
///
/// `client` must come from [`rrmw_client_new`] and not be used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_client_free(client: *mut ClientEntity) {
    unsafe { unbox(client) }
}

/// Writes the 16 octets of the GID of the client to `gid`.
///
/// # Safety
///
/// `client` must be a client, `gid` have room for 16 octets.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_client_gid(client: *const ClientEntity, gid: *mut u8) {
    let g = unsafe { &*client }.gid();
    unsafe { std::ptr::copy_nonoverlapping(g.as_ptr(), gid, 16) };
}

/// Whether a service is there to answer the client.
///
/// # Safety
///
/// `client` must be a client.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_client_server_available(client: *const ClientEntity) -> bool {
    unsafe { &*client }.server_available()
}

/// Sends the request at `message`, and writes its sequence number to
/// `sequence_number`.
///
/// # Safety
///
/// `client` must be a client, `message` a valid request of its service,
/// `sequence_number` writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_client_send(
    client: *const ClientEntity,
    message: *const c_void,
    sequence_number: *mut i64,
) -> bool {
    match unsafe { (*client).send_request(message) } {
        Ok(n) => {
            unsafe { *sequence_number = n };
            true
        }
        Err(e) => {
            set_error(e);
            false
        }
    }
}

fn taken(result: Result<Option<ServiceInfo>, crate::types::Error>, info: *mut ServiceInfo) -> i32 {
    match result {
        Ok(Some(i)) => {
            if !info.is_null() {
                unsafe { info.write(i) };
            }
            1
        }
        Ok(None) => 0,
        Err(e) => {
            set_error(e);
            -1
        }
    }
}

/// Takes the next response into the message at `message`: 1 when one was
/// taken (`info`, when not null, is filled), 0 when there is none, -1 for
/// an error.
///
/// # Safety
///
/// `client` must be a client, `message` a valid, initialized response of
/// its service, `info` null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_client_take(
    client: *const ClientEntity,
    message: *mut c_void,
    info: *mut ServiceInfo,
) -> i32 {
    taken(unsafe { (*client).take_response(message) }, info)
}

/// Sets, or with a null `callback` removes, the function called (from a
/// thread of the middleware) when responses arrive.
///
/// # Safety
///
/// As [`rrmw_subscription_set_callback`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_client_set_callback(
    client: *const ClientEntity,
    callback: Option<NewMessageCallback>,
    user_data: *const c_void,
) {
    unsafe { &*client }.set_callback(callback.map(|f| (f, user_data)));
}

/// The service `service` (a fully qualified ROS name). Null when it
/// cannot be made.
///
/// # Safety
///
/// As [`rrmw_client_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_service_new(
    node: *const Node,
    request: *const MessageType,
    response: *const MessageType,
    service: *const c_char,
    qos: *const Qos,
    service_hash: *const u8,
) -> *mut ServiceEntity {
    boxed(ServiceEntity::new(
        unsafe { &*node },
        unsafe { shared(request) },
        unsafe { shared(response) },
        &unsafe { text(service) },
        unsafe { &*qos },
        unsafe { service_hash_at(service_hash) },
    ))
}

/// Frees a service of [`rrmw_service_new`].
///
/// # Safety
///
/// `service` must come from [`rrmw_service_new`] and not be used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_service_free(service: *mut ServiceEntity) {
    unsafe { unbox(service) }
}

/// Takes the next request into the message at `message`, as
/// [`rrmw_client_take`] a response. `info` tells who asked.
///
/// # Safety
///
/// `service` must be a service, `message` a valid, initialized request
/// of it, `info` null or writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_service_take(
    service: *const ServiceEntity,
    message: *mut c_void,
    info: *mut ServiceInfo,
) -> i32 {
    taken(unsafe { (*service).take_request(message) }, info)
}

/// Sends the response at `message` to the request taken with
/// `writer_guid` (16 octets) and `sequence_number`.
///
/// # Safety
///
/// `service` must be a service, `writer_guid` point to 16 octets,
/// `message` be a valid response of the service.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_service_send(
    service: *const ServiceEntity,
    writer_guid: *const u8,
    sequence_number: i64,
    message: *const c_void,
) -> bool {
    let mut guid = [0u8; 16];
    unsafe { std::ptr::copy_nonoverlapping(writer_guid, guid.as_mut_ptr(), 16) };
    match unsafe { (*service).send_response(guid, sequence_number, message) } {
        Ok(()) => true,
        Err(e) => {
            set_error(e);
            false
        }
    }
}

/// Sets, or with a null `callback` removes, the function called (from a
/// thread of the middleware) when requests arrive.
///
/// # Safety
///
/// As [`rrmw_subscription_set_callback`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_service_set_callback(
    service: *const ServiceEntity,
    callback: Option<NewMessageCallback>,
    user_data: *const c_void,
) {
    unsafe { &*service }.set_callback(callback.map(|f| (f, user_data)));
}

// ---- The graph ----

/// The graph of `ctx`, or the reason kept and `None`.
unsafe fn graph_of(ctx: *const Context) -> Option<rustorb_dds_ros2::Graph> {
    match unsafe { &*ctx }.graph() {
        Ok(g) => Some(g),
        Err(e) => {
            set_error(e);
            None
        }
    }
}

/// The nodes of the graph: a row of name, namespace and enclave for
/// each. Null when the graph cannot be read. Freed with
/// [`rrmw_rows_free`].
///
/// # Safety
///
/// `ctx` must be a context.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_node_names(ctx: *const Context) -> *mut Rows {
    match unsafe { graph_of(ctx) } {
        Some(g) => Box::into_raw(Box::new(graph::node_names(&g))),
        None => std::ptr::null_mut(),
    }
}

/// The names and types of `kind` (0 topics, 1 services, 2 publishers,
/// 3 subscriptions, 4 servers, 5 clients; 2 to 5 need a node): a row of
/// the name and then its types for each. Of the node `node_name` in
/// `node_namespace` when these are not null; `found` then tells whether
/// the graph has that node. Null when the graph cannot be read. Freed
/// with [`rrmw_rows_free`].
///
/// # Safety
///
/// `ctx` must be a context, `node_name` and `node_namespace` C strings
/// or both null, `found` writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_names_and_types(
    ctx: *const Context,
    kind: u32,
    node_name: *const c_char,
    node_namespace: *const c_char,
    no_demangle: bool,
    found: *mut bool,
) -> *mut Rows {
    let Some(kind) = Kind::from_u32(kind) else {
        set_error("names and types: unknown kind");
        return std::ptr::null_mut();
    };
    let Some(g) = (unsafe { graph_of(ctx) }) else {
        return std::ptr::null_mut();
    };
    let node = (!node_name.is_null() && !node_namespace.is_null())
        .then(|| unsafe { (text(node_namespace), text(node_name)) });
    let node = node.as_ref().map(|(ns, n)| (ns.as_ref(), n.as_ref()));
    unsafe { *found = node.is_none_or(|(ns, n)| graph::has_node(&g, ns, n)) };
    Box::into_raw(Box::new(graph::names_and_types(
        &g,
        kind,
        node,
        no_demangle,
    )))
}

/// How many endpoints of `kind` (2 publishers, 3 subscriptions,
/// 4 servers, 5 clients) the topic or service `name` has.
///
/// # Safety
///
/// `ctx` must be a context, `name` a C string, `count` writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_count(
    ctx: *const Context,
    kind: u32,
    name: *const c_char,
    count: *mut usize,
) -> bool {
    let Some(kind) = Kind::from_u32(kind) else {
        set_error("count: unknown kind");
        return false;
    };
    let Some(g) = (unsafe { graph_of(ctx) }) else {
        return false;
    };
    unsafe { *count = graph::count(&g, kind, &text(name)) };
    true
}

/// How many rows.
///
/// # Safety
///
/// `rows` must be rows of this library.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_rows_len(rows: *const Rows) -> usize {
    unsafe { &*rows }.0.len()
}

/// How many strings row `row` has.
///
/// # Safety
///
/// `rows` must be rows of this library.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_row_len(rows: *const Rows, row: usize) -> usize {
    unsafe { &*rows }.0.get(row).map_or(0, Vec::len)
}

/// The string `column` of row `row`, valid until the rows are freed.
/// Null when there is none.
///
/// # Safety
///
/// `rows` must be rows of this library.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_row_get(
    rows: *const Rows,
    row: usize,
    column: usize,
) -> *const c_char {
    unsafe { &*rows }.get(row, column)
}

/// Frees rows. Null is ignored.
///
/// # Safety
///
/// `rows` must be rows of this library, not used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_rows_free(rows: *mut Rows) {
    if !rows.is_null() {
        drop(unsafe { Box::from_raw(rows) });
    }
}

/// The publishers (`writers`) or the subscriptions of the ROS 2 topic
/// `topic`, or with `no_mangle` of the DDS topic `topic`. Null when the
/// graph cannot be read. Freed with [`rrmw_endpoints_free`].
///
/// # Safety
///
/// `ctx` must be a context, `topic` a C string.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_endpoints_of(
    ctx: *const Context,
    writers: bool,
    topic: *const c_char,
    no_mangle: bool,
) -> *mut Endpoints {
    match unsafe { graph_of(ctx) } {
        Some(g) => Box::into_raw(Box::new(graph::endpoints(
            &g,
            writers,
            &unsafe { text(topic) },
            no_mangle,
        ))),
        None => std::ptr::null_mut(),
    }
}

/// The clients (or the servers) of the ROS service `service`: for each
/// its reader and then its writer, with the type of the service. Null
/// when the graph cannot be read.
///
/// # Safety
///
/// `ctx` must be a context, `service` a C string.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_service_endpoints_of(
    ctx: *const Context,
    clients: bool,
    service: *const c_char,
) -> *mut Endpoints {
    match unsafe { graph_of(ctx) } {
        Some(g) => Box::into_raw(Box::new(graph::service_endpoints(&g, clients, &unsafe {
            text(service)
        }))),
        None => std::ptr::null_mut(),
    }
}

/// How many endpoints.
///
/// # Safety
///
/// `endpoints` must come from [`rrmw_endpoints_of`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_endpoints_len(endpoints: *const Endpoints) -> usize {
    unsafe { &*endpoints }.len()
}

/// Writes the endpoint `index` to `info`; false when there is none. The
/// strings of `info` are valid until the endpoints are freed.
///
/// # Safety
///
/// `endpoints` must come from [`rrmw_endpoints_of`], `info` be writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_endpoints_get(
    endpoints: *const Endpoints,
    index: usize,
    info: *mut EndpointInfo,
) -> bool {
    match unsafe { &*endpoints }.get(index) {
        Some(e) => {
            unsafe { info.write(e) };
            true
        }
        None => false,
    }
}

/// Frees endpoints. Null is ignored.
///
/// # Safety
///
/// `endpoints` must come from [`rrmw_endpoints_of`], not used after.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rrmw_endpoints_free(endpoints: *mut Endpoints) {
    if !endpoints.is_null() {
        drop(unsafe { Box::from_raw(endpoints) });
    }
}
