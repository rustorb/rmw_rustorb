// The functions of the core (core/, Rust), as the rmw functions call them.
#ifndef RMW_RUSTORB__CORE_H_
#define RMW_RUSTORB__CORE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/// The identifier of this rmw implementation: a string that lives as long
/// as the library.
const char * rrmw_identifier(void);

/// The serialization format of the messages: "cdr".
const char * rrmw_serialization_format(void);

/// Why the last rrmw function that failed on this thread failed. Valid
/// until the next failure on the thread.
const char * rrmw_last_error(void);

// ---- Message types (core/src/types.rs) ----

struct rrmw_type_desc;

/// A member of a message. The kinds are the field types of the
/// introspection type supports (ROS_TYPE_*).
typedef struct rrmw_member_desc
{
  const char * name;
  uint8_t kind;
  /// One of RRMW_SINGLE, RRMW_ARRAY, RRMW_SEQUENCE, RRMW_BOUNDED_SEQUENCE.
  uint8_t container;
  /// The length of an array, or the bound of a bounded sequence.
  size_t array_size;
  /// The bound of a bounded string, or 0.
  size_t string_bound;
  uint32_t offset;
  /// The type of a member that is a message.
  const struct rrmw_type_desc * nested;
  size_t (* size)(const void *);
  const void * (* get_const)(const void *, size_t);
  void * (* get)(void *, size_t);
  void (* fetch)(const void *, size_t, void *);
  void (* assign)(void *, size_t, const void *);
  /// bool (*)(void *, size_t) in C, void (*)(void *, size_t) in C++.
  const void * resize;
} rrmw_member_desc;

#define RRMW_SINGLE 0
#define RRMW_ARRAY 1
#define RRMW_SEQUENCE 2
#define RRMW_BOUNDED_SEQUENCE 3

/// The strings of one language: their size in memory, and how to read
/// and set them.
typedef struct rrmw_string_ops
{
  size_t string_size;
  size_t wstring_size;
  void (* str_get)(const void *, const uint8_t **, size_t *);
  bool (* str_set)(void *, const uint8_t *, size_t);
  void (* wstr_get)(const void *, const uint16_t **, size_t *);
  bool (* wstr_set)(void *, const uint16_t *, size_t);
} rrmw_string_ops;

/// A message type.
typedef struct rrmw_type_desc
{
  /// "pkg__msg" (C) or "pkg::msg" (C++).
  const char * message_namespace;
  const char * name;
  /// Whether the messages are C++ objects.
  bool cpp;
  size_t size_of;
  uint32_t member_count;
  const rrmw_member_desc * members;
  const rrmw_string_ops * ops;
  /// The version of the type hash (RIHS: 1), or 0 for none.
  uint8_t hash_version;
  uint8_t hash[32];
} rrmw_type_desc;

/// A message type the core has taken in.
typedef struct rrmw_type rrmw_type;

/// Takes a description in: all of it is copied, only its functions must
/// stay. NULL when it cannot be used (rrmw_last_error).
const rrmw_type * rrmw_type_new(const rrmw_type_desc * desc);

void rrmw_type_free(const rrmw_type * type);

/// Serializes a message. `reserve` is called once with the length of the
/// payload and gives where to write it (NULL: no memory).
bool rrmw_serialize(
  const rrmw_type * type, const void * message,
  void * context, uint8_t * (*reserve)(void * context, size_t len));

/// Reads a payload into an initialized message.
bool rrmw_deserialize(
  const rrmw_type * type, const uint8_t * data, size_t len, void * message);

// ---- Contexts, nodes, publishers, subscriptions, waiting
// (core/src/entities.rs) ----
//
// The functions that make something return NULL when they cannot
// (rrmw_last_error says why).

typedef struct rrmw_context rrmw_context;
typedef struct rrmw_node rrmw_node;
typedef struct rrmw_publisher rrmw_publisher;
typedef struct rrmw_subscription rrmw_subscription;
typedef struct rrmw_client rrmw_client;
typedef struct rrmw_service rrmw_service;
typedef struct rrmw_guard rrmw_guard;
typedef struct rrmw_wait_set rrmw_wait_set;

/// "Without end", for the durations in nanoseconds.
#define RRMW_INFINITE UINT64_MAX

/// The QoS of a publisher or subscription, each policy decided.
typedef struct rrmw_qos
{
  bool reliable;
  bool transient_local;
  bool keep_all;
  bool manual_liveliness;
  size_t depth;
  uint64_t deadline_ns;
  uint64_t lifespan_ns;
  uint64_t lease_ns;
} rrmw_qos;

/// What is known of a message taken. The times are in nanoseconds since
/// the epoch.
typedef struct rrmw_message_info
{
  int64_t source_timestamp;
  int64_t received_timestamp;
  uint64_t sequence_number;
  uint8_t publisher_gid[16];
} rrmw_message_info;

/// A participant in a DDS domain, of an enclave (NULL: "/"). With DDS
/// Security from the files of the directory security_root (those of an
/// SROS 2 keystore) unless it is NULL or empty; when a file is missing,
/// without security, or NULL when enforce_security is set.
const rrmw_context * rrmw_context_new(
  uint32_t domain_id, const char * enclave, const char * security_root,
  bool enforce_security);
void rrmw_context_free(const rrmw_context * context);
/// The guard condition triggered when the graph may have changed. It
/// lives as long as the context.
const rrmw_guard * rrmw_context_graph_guard(const rrmw_context * context);

rrmw_node * rrmw_node_new(
  const rrmw_context * context, const char * name, const char * namespace_);
void rrmw_node_free(rrmw_node * node);

rrmw_publisher * rrmw_publisher_new(
  const rrmw_node * node, const rrmw_type * type, const char * dds_topic,
  const rrmw_qos * qos);
void rrmw_publisher_free(rrmw_publisher * publisher);
void rrmw_publisher_gid(const rrmw_publisher * publisher, uint8_t * gid);
bool rrmw_publish(const rrmw_publisher * publisher, const void * message);
bool rrmw_publish_serialized(
  const rrmw_publisher * publisher, const uint8_t * data, size_t len);
/// Whether the publisher lends messages (those of a fixed size that are,
/// in memory, their CDR).
bool rrmw_publisher_can_loan(const rrmw_publisher * publisher);
/// A message lent to fill; NULL when it cannot be.
void * rrmw_publisher_borrow(const rrmw_publisher * publisher);
/// Both false when the message is not one lent by the publisher.
bool rrmw_publisher_return_loan(const rrmw_publisher * publisher, void * message);
bool rrmw_publish_loaned(const rrmw_publisher * publisher, void * message);
size_t rrmw_publisher_matched(const rrmw_publisher * publisher);
/// 1: all acknowledged; 0: the time passed first; -1: an error.
int32_t rrmw_publisher_wait_for_all_acked(
  const rrmw_publisher * publisher, uint64_t timeout_ns);
bool rrmw_publisher_assert_liveliness(const rrmw_publisher * publisher);

rrmw_subscription * rrmw_subscription_new(
  const rrmw_node * node, const rrmw_type * type, const char * dds_topic,
  const rrmw_qos * qos, bool ignore_local_publications);
void rrmw_subscription_free(rrmw_subscription * subscription);
/// Gives the subscription a content filter, or none (expression NULL or
/// empty). False with rrmw_last_error set, and the filter as it was.
bool rrmw_subscription_set_filter(
  const rrmw_subscription * subscription, const char * expression,
  const char * const * parameters, size_t count);
/// 1: the content filter was shown to visit (strings that live for the
/// call); 0: there is none; -1: an error.
int32_t rrmw_subscription_filter(
  const rrmw_subscription * subscription,
  void (* visit)(
    void * context, const char * expression, const char * const * parameters, size_t count),
  void * context);
/// 1: a message was taken (info, when not NULL, is filled); 0: there is
/// none; -1: an error.
int32_t rrmw_take(
  const rrmw_subscription * subscription, void * message, rrmw_message_info * info);
/// The same for the message as it came; reserve as for rrmw_serialize.
int32_t rrmw_take_serialized(
  const rrmw_subscription * subscription,
  void * context, uint8_t * (*reserve)(void * context, size_t len),
  rrmw_message_info * info);
bool rrmw_subscription_can_loan(const rrmw_subscription * subscription);
/// As rrmw_take, the message lent at *message, to read, until
/// rrmw_subscription_return_loan.
int32_t rrmw_take_loaned(
  const rrmw_subscription * subscription, void ** message, rrmw_message_info * info);
/// False when the message is not one lent by the subscription.
bool rrmw_subscription_return_loan(const rrmw_subscription * subscription, void * message);
size_t rrmw_subscription_matched(const rrmw_subscription * subscription);
/// Sets, or with NULL removes, the function called from a thread of the
/// middleware when messages arrive.
void rrmw_subscription_set_callback(
  const rrmw_subscription * subscription,
  void (* callback)(const void * user_data, size_t count), const void * user_data);

rrmw_guard * rrmw_guard_new(void);
void rrmw_guard_free(rrmw_guard * guard);
void rrmw_guard_trigger(const rrmw_guard * guard);

// ---- Events (core/src/events.rs) ----

/// An event of a publisher or a subscription.
typedef struct rrmw_event rrmw_event;

/// The kinds of events; from RRMW_EVENT_LIVELINESS_LOST to
/// RRMW_EVENT_PUBLICATION_MATCHED and the last, of publishers.
enum
{
  RRMW_EVENT_LIVELINESS_CHANGED = 0,
  RRMW_EVENT_REQUESTED_DEADLINE_MISSED = 1,
  RRMW_EVENT_REQUESTED_QOS_INCOMPATIBLE = 2,
  RRMW_EVENT_MESSAGE_LOST = 3,
  RRMW_EVENT_SUBSCRIPTION_MATCHED = 4,
  RRMW_EVENT_LIVELINESS_LOST = 5,
  RRMW_EVENT_OFFERED_DEADLINE_MISSED = 6,
  RRMW_EVENT_OFFERED_QOS_INCOMPATIBLE = 7,
  RRMW_EVENT_PUBLICATION_MATCHED = 8,
  RRMW_EVENT_SUBSCRIPTION_INCOMPATIBLE_TYPE = 9,
  RRMW_EVENT_PUBLISHER_INCOMPATIBLE_TYPE = 10,
};

/// The status of an event: the counts its kind has, the others 0. The
/// changes are since the last take.
typedef struct rrmw_event_status
{
  uint64_t total_count;
  uint64_t total_count_change;
  /// Matched: how many now. Liveliness changed: how many alive.
  uint64_t current_count;
  int64_t current_count_change;
  uint64_t not_alive_count;
  int64_t not_alive_count_change;
  /// The id DDS gives the last policy that did not fit, 0 for none.
  uint32_t last_policy_id;
} rrmw_event_status;

/// NULL when the kind is not one of a publisher (of a subscription).
rrmw_event * rrmw_publisher_event(const rrmw_publisher * publisher, uint32_t kind);
rrmw_event * rrmw_subscription_event(const rrmw_subscription * subscription, uint32_t kind);
/// An event may be freed after its publisher or subscription.
void rrmw_event_free(rrmw_event * event);
/// The status, after which the event is not ready until it happens again.
void rrmw_event_take(const rrmw_event * event, rrmw_event_status * status);
void rrmw_event_set_callback(
  const rrmw_event * event,
  void (* callback)(const void * user_data, size_t count), const void * user_data);

rrmw_wait_set * rrmw_wait_set_new(void);
void rrmw_wait_set_free(rrmw_wait_set * wait_set);
/// Waits until a subscription has a message, a service a request, a
/// client a response, an event happened or a guard condition is
/// triggered, at most timeout_ns. On return the entries that are not ready are NULL, and the
/// guard conditions left are not triggered any more. 1: something is
/// ready; 0: nothing; -1: an error.
int32_t rrmw_wait(
  const rrmw_wait_set * wait_set,
  const rrmw_subscription ** subscriptions, size_t subscription_count,
  const rrmw_guard ** guards, size_t guard_count,
  const rrmw_service ** services, size_t service_count,
  const rrmw_client ** clients, size_t client_count,
  const rrmw_event ** events, size_t event_count,
  uint64_t timeout_ns);

// ---- Services and clients (core/src/services.rs) ----

/// What is known of a request or a response taken. The times are in
/// nanoseconds since the epoch.
typedef struct rrmw_service_info
{
  int64_t source_timestamp;
  int64_t received_timestamp;
  /// Of the request (for a response: of the request it answers).
  int64_t sequence_number;
  /// Who asked: what a response must name.
  uint8_t writer_guid[16];
} rrmw_service_info;

/// A client of the service `service` (a fully qualified ROS name).
/// service_hash is NULL or 33 octets, the version of the type hash of
/// the service and its value, which its endpoints then announce.
rrmw_client * rrmw_client_new(
  const rrmw_node * node, const rrmw_type * request, const rrmw_type * response,
  const char * service, const rrmw_qos * qos, const uint8_t * service_hash);
void rrmw_client_free(rrmw_client * client);
void rrmw_client_gid(const rrmw_client * client, uint8_t * gid);
bool rrmw_client_server_available(const rrmw_client * client);
bool rrmw_client_send(
  const rrmw_client * client, const void * message, int64_t * sequence_number);
/// 1: a response was taken (info, when not NULL, is filled); 0: there is
/// none; -1: an error.
int32_t rrmw_client_take(
  const rrmw_client * client, void * message, rrmw_service_info * info);
void rrmw_client_set_callback(
  const rrmw_client * client,
  void (* callback)(const void * user_data, size_t count), const void * user_data);

rrmw_service * rrmw_service_new(
  const rrmw_node * node, const rrmw_type * request, const rrmw_type * response,
  const char * service, const rrmw_qos * qos, const uint8_t * service_hash);
void rrmw_service_free(rrmw_service * service);
/// As rrmw_client_take, for a request.
int32_t rrmw_service_take(
  const rrmw_service * service, void * message, rrmw_service_info * info);
/// Sends a response to the request taken with writer_guid (16 octets) and
/// sequence_number.
bool rrmw_service_send(
  const rrmw_service * service, const uint8_t * writer_guid, int64_t sequence_number,
  const void * message);
void rrmw_service_set_callback(
  const rrmw_service * service,
  void (* callback)(const void * user_data, size_t count), const void * user_data);

// ---- The graph (core/src/graph.rs) ----

/// Rows of strings: an answer about the graph.
typedef struct rrmw_rows rrmw_rows;
/// The publishers or the subscriptions of a topic.
typedef struct rrmw_endpoints rrmw_endpoints;

/// What names and types, or what endpoints, are asked for.
enum
{
  RRMW_TOPICS = 0,
  RRMW_SERVICES = 1,
  RRMW_PUBLISHERS = 2,
  RRMW_SUBSCRIPTIONS = 3,
  RRMW_SERVERS = 4,
  RRMW_CLIENTS = 5,
};

enum
{
  RRMW_HISTORY_UNKNOWN = 0,
  RRMW_HISTORY_KEEP_LAST = 1,
  RRMW_HISTORY_KEEP_ALL = 2,
};

enum
{
  RRMW_LIVELINESS_AUTOMATIC = 0,
  RRMW_LIVELINESS_MANUAL_BY_TOPIC = 1,
  RRMW_LIVELINESS_OTHER = 2,
};

/// A publisher or a subscription of a topic. The strings live as long
/// as the rrmw_endpoints it was read from.
typedef struct rrmw_endpoint_info
{
  const char * node_name;
  const char * node_namespace;
  const char * type_name;
  /// 0 when the endpoint announced no type hash.
  uint8_t hash_version;
  uint8_t hash[32];
  uint8_t gid[16];
  bool reliable;
  bool transient_local;
  /// RRMW_HISTORY_*.
  uint8_t history;
  /// RRMW_LIVELINESS_*.
  uint8_t liveliness;
  size_t depth;
  uint64_t deadline_ns;
  uint64_t lifespan_ns;
  uint64_t lease_ns;
} rrmw_endpoint_info;

/// The nodes: a row of name, namespace and enclave for each. NULL when
/// the graph cannot be read.
rrmw_rows * rrmw_node_names(const rrmw_context * context);
/// The names and types of `kind` (RRMW_TOPICS ... RRMW_CLIENTS; from
/// RRMW_PUBLISHERS on a node is needed): a row of the name and then its
/// types for each. Of one node when node_name and node_namespace are not
/// NULL; found then says whether the graph has that node.
rrmw_rows * rrmw_names_and_types(
  const rrmw_context * context, uint32_t kind, const char * node_name,
  const char * node_namespace, bool no_demangle, bool * found);
/// How many endpoints of `kind` (RRMW_PUBLISHERS ... RRMW_CLIENTS) the
/// topic or service has.
bool rrmw_count(
  const rrmw_context * context, uint32_t kind, const char * name, size_t * count);
size_t rrmw_rows_len(const rrmw_rows * rows);
size_t rrmw_row_len(const rrmw_rows * rows, size_t row);
/// NULL when there is no such string.
const char * rrmw_row_get(const rrmw_rows * rows, size_t row, size_t column);
void rrmw_rows_free(rrmw_rows * rows);

/// The publishers (writers) or the subscriptions of a ROS topic, or with
/// no_mangle of the DDS topic of that name. NULL when the graph cannot be
/// read.
rrmw_endpoints * rrmw_endpoints_of(
  const rrmw_context * context, bool writers, const char * topic, bool no_mangle);
/// The clients (or the servers) of a ROS service: two endpoints for
/// each, its reader and then its writer, with the type of the service.
/// NULL when the graph cannot be read.
rrmw_endpoints * rrmw_service_endpoints_of(
  const rrmw_context * context, bool clients, const char * service);
size_t rrmw_endpoints_len(const rrmw_endpoints * endpoints);
bool rrmw_endpoints_get(
  const rrmw_endpoints * endpoints, size_t index, rrmw_endpoint_info * info);
void rrmw_endpoints_free(rrmw_endpoints * endpoints);

#ifdef __cplusplus
}
#endif

#endif  // RMW_RUSTORB__CORE_H_
