// What the rmw functions share: what is behind the handles, and checks.
#ifndef RMW_RUSTORB__COMMON_HPP_
#define RMW_RUSTORB__COMMON_HPP_

#include <cstring>
#include <string>

#include "rmw/error_handling.h"
#include "rmw/rmw.h"

#include "core.h"

// Behind rmw_context_t::impl.
struct rmw_context_impl_s
{
  const rrmw_context * core = nullptr;
  bool is_shutdown = false;
};

namespace rmw_rustorb
{

// Behind rmw_node_t::data.
struct Node
{
  rrmw_node * core = nullptr;
  rmw_guard_condition_t graph_guard{};
};

// Behind rmw_publisher_t::data.
struct Publisher
{
  rrmw_publisher * core = nullptr;
  // The QoS it has.
  rmw_qos_profile_t qos{};
};

// Behind rmw_subscription_t::data.
struct Subscription
{
  rrmw_subscription * core = nullptr;
  rmw_qos_profile_t qos{};
};

// Behind rmw_client_t::data.
struct Client
{
  rrmw_client * core = nullptr;
  // The QoS of its writer and of its reader.
  rmw_qos_profile_t qos{};
};

// Behind rmw_service_t::data.
struct Service
{
  rrmw_service * core = nullptr;
  rmw_qos_profile_t qos{};
};

// The response of rmw_send_response is `void *` up to Lyrical and
// `const void *` in Rolling: take the type from the declaration.
template<typename R, typename A, typename B, typename C>
C third_argument(R (*)(A, B, C));
using ResponsePointer = decltype(third_argument(&rmw_send_response));

/// Whether an identifier is that of this implementation.
inline bool ours(const char * identifier)
{
  return identifier &&
         (identifier == rrmw_identifier() || std::strcmp(identifier, rrmw_identifier()) == 0);
}

/// Decides each policy of a profile for a publisher or a subscription:
/// `decided` for the core, `actual` as rmw reports it. False, with the
/// error set, for a profile that cannot be used.
bool decide_qos(
  const rmw_qos_profile_t & asked, bool publisher, rrmw_qos & decided,
  rmw_qos_profile_t & actual);

/// A duration in nanoseconds as rmw writes it (RRMW_INFINITE is
/// RMW_DURATION_INFINITE).
rmw_time_t duration(uint64_t ns);

/// The name on DDS of the ROS topic `topic_name`.
std::string dds_topic_name(const char * topic_name, bool avoid_ros_namespace_conventions);

/// Whether the topic name can be used (the error is set when not).
bool valid_topic_name(const char * topic_name, bool avoid_ros_namespace_conventions);

/// Makes room for `len` octets in the rmw_serialized_message_t at
/// `context`, and gives where they go: what rrmw_serialize and
/// rrmw_take_serialized ask for.
uint8_t * reserve_serialized(void * context, size_t len);

/// A copy of a string made with rmw_allocate, or NULL.
char * copy_string(const char * s);

}  // namespace rmw_rustorb

// What rmw_service_server_is_available and rmw_destroy_wait_set answer
// to a missing argument: an error up to Jazzy, an invalid argument
// since (the tests of rmw implementations of each ask so). The header
// that came with Lyrical tells which.
#if __has_include("rmw/get_service_endpoint_info.h")
#define RRMW_RET_MISSING RMW_RET_INVALID_ARGUMENT
#else
#define RRMW_RET_MISSING RMW_RET_ERROR
#endif

#define RRMW_CHECK_NULL(argument, result) \
  if (!(argument)) { \
    RMW_SET_ERROR_MSG(#argument " is null"); \
    return result; \
  }

#define RRMW_CHECK_OURS(handle, result) \
  if (!rmw_rustorb::ours((handle)->implementation_identifier)) { \
    RMW_SET_ERROR_MSG(#handle " is not of rmw_rustorb"); \
    return result; \
  }

#endif  // RMW_RUSTORB__COMMON_HPP_
