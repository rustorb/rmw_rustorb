// QoS profiles: from what is asked to what DDS gets, and names.

#include <cinttypes>
#include <cstdio>
#include <string>

#include "rmw/allocators.h"
#include "rmw/qos_profiles.h"
#include "rmw/validate_full_topic_name.h"

#include "common.hpp"

namespace rmw_rustorb
{
namespace
{

// "Without end" as rmw writes it (RMW_DURATION_INFINITE); the "best
// available" of deadlines and leases is one nanosecond less.
const uint64_t infinite_seconds = 9223372036u;

// A duration of a profile in nanoseconds. Not specified is without end,
// as in DDS.
uint64_t nanoseconds(const rmw_time_t & t)
{
  if ((t.sec == 0 && t.nsec == 0) || t.sec >= infinite_seconds) {
    return RRMW_INFINITE;
  }
  return t.sec * 1000000000u + t.nsec;
}

}  // namespace

rmw_time_t duration(uint64_t ns)
{
  if (ns == RRMW_INFINITE) {
    return RMW_DURATION_INFINITE;
  }
  return {ns / 1000000000u, ns % 1000000000u};
}

bool decide_qos(
  const rmw_qos_profile_t & asked, bool publisher, rrmw_qos & decided,
  rmw_qos_profile_t & actual)
{
  decided = rrmw_qos{};
  switch (asked.history) {
    case RMW_QOS_POLICY_HISTORY_KEEP_ALL:
      decided.keep_all = true;
      break;
    case RMW_QOS_POLICY_HISTORY_KEEP_LAST:
    case RMW_QOS_POLICY_HISTORY_SYSTEM_DEFAULT:
      break;
    default:
      RMW_SET_ERROR_MSG("the history of the QoS profile is not known");
      return false;
  }
  // A depth left to the system is that of DDS: 1.
  decided.depth = asked.depth == RMW_QOS_POLICY_DEPTH_SYSTEM_DEFAULT ? 1 : asked.depth;

  // Left to the system, a policy is as DDS has it by default; "best
  // available" is the most a publisher can offer and the least a
  // subscription can ask, so that they match whatever the other side has.
  switch (asked.reliability) {
    case RMW_QOS_POLICY_RELIABILITY_RELIABLE:
      decided.reliable = true;
      break;
    case RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT:
      break;
    case RMW_QOS_POLICY_RELIABILITY_SYSTEM_DEFAULT:
    case RMW_QOS_POLICY_RELIABILITY_BEST_AVAILABLE:
      decided.reliable = publisher;
      break;
    default:
      RMW_SET_ERROR_MSG("the reliability of the QoS profile is not known");
      return false;
  }
  switch (asked.durability) {
    case RMW_QOS_POLICY_DURABILITY_TRANSIENT_LOCAL:
      decided.transient_local = true;
      break;
    case RMW_QOS_POLICY_DURABILITY_VOLATILE:
    case RMW_QOS_POLICY_DURABILITY_SYSTEM_DEFAULT:
      break;
    case RMW_QOS_POLICY_DURABILITY_BEST_AVAILABLE:
      decided.transient_local = publisher;
      break;
    default:
      RMW_SET_ERROR_MSG("the durability of the QoS profile is not known");
      return false;
  }
  switch (static_cast<int>(asked.liveliness)) {
    case RMW_QOS_POLICY_LIVELINESS_MANUAL_BY_TOPIC:
      decided.manual_liveliness = true;
      break;
    case RMW_QOS_POLICY_LIVELINESS_AUTOMATIC:
    case RMW_QOS_POLICY_LIVELINESS_SYSTEM_DEFAULT:
    case RMW_QOS_POLICY_LIVELINESS_BEST_AVAILABLE:
      break;
    default:
      RMW_SET_ERROR_MSG("the liveliness of the QoS profile is not supported");
      return false;
  }
  decided.deadline_ns = nanoseconds(asked.deadline);
  decided.lifespan_ns = publisher ? nanoseconds(asked.lifespan) : RRMW_INFINITE;
  decided.lease_ns = nanoseconds(asked.liveliness_lease_duration);

  actual = asked;
  actual.history = decided.keep_all ?
    RMW_QOS_POLICY_HISTORY_KEEP_ALL : RMW_QOS_POLICY_HISTORY_KEEP_LAST;
  actual.depth = decided.depth;
  actual.reliability = decided.reliable ?
    RMW_QOS_POLICY_RELIABILITY_RELIABLE : RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
  actual.durability = decided.transient_local ?
    RMW_QOS_POLICY_DURABILITY_TRANSIENT_LOCAL : RMW_QOS_POLICY_DURABILITY_VOLATILE;
  actual.liveliness = decided.manual_liveliness ?
    RMW_QOS_POLICY_LIVELINESS_MANUAL_BY_TOPIC : RMW_QOS_POLICY_LIVELINESS_AUTOMATIC;
  actual.deadline = duration(decided.deadline_ns);
  actual.lifespan = duration(decided.lifespan_ns);
  actual.liveliness_lease_duration = duration(decided.lease_ns);
  return true;
}

std::string dds_topic_name(const char * topic_name, bool avoid_ros_namespace_conventions)
{
  if (avoid_ros_namespace_conventions) {
    // The name as it is, without the slash DDS names do not start with.
    return topic_name[0] == '/' ? topic_name + 1 : topic_name;
  }
  // "Topic and Service name mapping to DDS" (design.ros2.org): rt, then
  // the name.
  return std::string("rt") + topic_name;
}

bool valid_topic_name(const char * topic_name, bool avoid_ros_namespace_conventions)
{
  if (topic_name[0] == '\0') {
    RMW_SET_ERROR_MSG("topic name is empty");
    return false;
  }
  if (avoid_ros_namespace_conventions) {
    return true;
  }
  int result = RMW_TOPIC_VALID;
  if (rmw_validate_full_topic_name(topic_name, &result, nullptr) != RMW_RET_OK) {
    return false;
  }
  if (result != RMW_TOPIC_VALID) {
    RMW_SET_ERROR_MSG_WITH_FORMAT_STRING(
      "topic name '%s' is not valid: %s", topic_name,
      rmw_full_topic_name_validation_result_string(result));
    return false;
  }
  return true;
}

char * copy_string(const char * s)
{
  size_t size = std::strlen(s) + 1;
  char * copy = static_cast<char *>(rmw_allocate(size));
  if (copy) {
    std::memcpy(copy, s, size);
  }
  return copy;
}

}  // namespace rmw_rustorb

namespace
{

// Writes why two profiles do not go together, after what is there.
void add_reason(char * reason, size_t reason_size, const char * text)
{
  if (!reason || reason_size == 0) {
    return;
  }
  size_t used = std::strlen(reason);
  if (used + 1 < reason_size) {
    std::snprintf(reason + used, reason_size - used, "%s%s", used ? " " : "", text);
  }
}

// Whether a policy of the profile is not said. Liveliness left to the
// system counts too, although it is automatic on both sides here: a
// caller cannot know that, and rmw_fastrtps_cpp answers the same.
bool undecided(const rmw_qos_profile_t & p)
{
  return p.reliability == RMW_QOS_POLICY_RELIABILITY_SYSTEM_DEFAULT ||
         p.reliability == RMW_QOS_POLICY_RELIABILITY_UNKNOWN ||
         p.reliability == RMW_QOS_POLICY_RELIABILITY_BEST_AVAILABLE ||
         p.durability == RMW_QOS_POLICY_DURABILITY_SYSTEM_DEFAULT ||
         p.durability == RMW_QOS_POLICY_DURABILITY_UNKNOWN ||
         p.durability == RMW_QOS_POLICY_DURABILITY_BEST_AVAILABLE ||
         p.liveliness == RMW_QOS_POLICY_LIVELINESS_UNKNOWN ||
         p.liveliness == RMW_QOS_POLICY_LIVELINESS_SYSTEM_DEFAULT ||
         p.liveliness == RMW_QOS_POLICY_LIVELINESS_BEST_AVAILABLE;
}

}  // namespace

extern "C"
{
// Whether a publisher and a subscription of these profiles match: what
// is offered must be at least what is requested (DDS 1.4, 2.2.3, the
// policies marked RxO).
rmw_ret_t
rmw_qos_profile_check_compatible(
  const rmw_qos_profile_t publisher_profile,
  const rmw_qos_profile_t subscription_profile,
  rmw_qos_compatibility_type_t * compatibility,
  char * reason,
  size_t reason_size)
{
  RRMW_CHECK_NULL(compatibility, RMW_RET_INVALID_ARGUMENT);
  if (!reason && reason_size != 0) {
    RMW_SET_ERROR_MSG("reason is null, but reason_size is not zero");
    return RMW_RET_INVALID_ARGUMENT;
  }
  if (reason && reason_size != 0) {
    reason[0] = '\0';
  }
  *compatibility = RMW_QOS_COMPATIBILITY_OK;
  using rmw_rustorb::nanoseconds;

  if (publisher_profile.reliability == RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT &&
    subscription_profile.reliability == RMW_QOS_POLICY_RELIABILITY_RELIABLE)
  {
    *compatibility = RMW_QOS_COMPATIBILITY_ERROR;
    add_reason(
      reason, reason_size,
      "ERROR: Best effort publisher and reliable subscription;");
  }
  if (publisher_profile.durability == RMW_QOS_POLICY_DURABILITY_VOLATILE &&
    subscription_profile.durability == RMW_QOS_POLICY_DURABILITY_TRANSIENT_LOCAL)
  {
    *compatibility = RMW_QOS_COMPATIBILITY_ERROR;
    add_reason(
      reason, reason_size,
      "ERROR: Volatile publisher and transient local subscription;");
  }
  if (nanoseconds(publisher_profile.deadline) > nanoseconds(subscription_profile.deadline)) {
    *compatibility = RMW_QOS_COMPATIBILITY_ERROR;
    add_reason(
      reason, reason_size,
      "ERROR: Subscription deadline is less than publisher deadline;");
  }
  if (publisher_profile.liveliness == RMW_QOS_POLICY_LIVELINESS_AUTOMATIC &&
    subscription_profile.liveliness == RMW_QOS_POLICY_LIVELINESS_MANUAL_BY_TOPIC)
  {
    *compatibility = RMW_QOS_COMPATIBILITY_ERROR;
    add_reason(
      reason, reason_size,
      "ERROR: Publisher's liveliness is automatic and subscription's is manual by topic;");
  }
  if (nanoseconds(publisher_profile.liveliness_lease_duration) >
    nanoseconds(subscription_profile.liveliness_lease_duration))
  {
    *compatibility = RMW_QOS_COMPATIBILITY_ERROR;
    add_reason(
      reason, reason_size,
      "ERROR: Subscription liveliness lease duration is less than publisher;");
  }
  // A policy not decided in a profile may come out either way.
  if (*compatibility == RMW_QOS_COMPATIBILITY_OK &&
    (undecided(publisher_profile) || undecided(subscription_profile)))
  {
    *compatibility = RMW_QOS_COMPATIBILITY_WARNING;
    add_reason(
      reason, reason_size,
      "WARNING: A policy is left to the system, to best available or is unknown;");
  }
  return RMW_RET_OK;
}
}  // extern "C"
