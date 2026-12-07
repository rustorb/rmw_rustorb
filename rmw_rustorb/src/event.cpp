// Events: what happens to a publisher or a subscription besides its
// messages. The counts are kept by the core (core/src/events.rs).
//
// The incompatible type events are of the topic in DDS (INCONSISTENT_TOPIC):
// every publisher and subscription of the topic in the context is told
// when another context has it with another type.

#include "rmw/event.h"
#include "rmw/events_statuses/events_statuses.h"

#include "common.hpp"

namespace
{

// The kind the core gives the event type, or -1 for one that is not
// supported.
int kind_of(rmw_event_type_t type)
{
  switch (type) {
    case RMW_EVENT_LIVELINESS_CHANGED:
      return RRMW_EVENT_LIVELINESS_CHANGED;
    case RMW_EVENT_REQUESTED_DEADLINE_MISSED:
      return RRMW_EVENT_REQUESTED_DEADLINE_MISSED;
    case RMW_EVENT_REQUESTED_QOS_INCOMPATIBLE:
      return RRMW_EVENT_REQUESTED_QOS_INCOMPATIBLE;
    case RMW_EVENT_MESSAGE_LOST:
      return RRMW_EVENT_MESSAGE_LOST;
    case RMW_EVENT_SUBSCRIPTION_MATCHED:
      return RRMW_EVENT_SUBSCRIPTION_MATCHED;
    case RMW_EVENT_LIVELINESS_LOST:
      return RRMW_EVENT_LIVELINESS_LOST;
    case RMW_EVENT_OFFERED_DEADLINE_MISSED:
      return RRMW_EVENT_OFFERED_DEADLINE_MISSED;
    case RMW_EVENT_OFFERED_QOS_INCOMPATIBLE:
      return RRMW_EVENT_OFFERED_QOS_INCOMPATIBLE;
    case RMW_EVENT_PUBLICATION_MATCHED:
      return RRMW_EVENT_PUBLICATION_MATCHED;
    case RMW_EVENT_SUBSCRIPTION_INCOMPATIBLE_TYPE:
      return RRMW_EVENT_SUBSCRIPTION_INCOMPATIBLE_TYPE;
    case RMW_EVENT_PUBLISHER_INCOMPATIBLE_TYPE:
      return RRMW_EVENT_PUBLISHER_INCOMPATIBLE_TYPE;
    default:
      return -1;
  }
}

// The policy of rmw for the id DDS gives a QoS policy.
rmw_qos_policy_kind_t policy_of(uint32_t dds_id)
{
  switch (dds_id) {
    case 2:
      return RMW_QOS_POLICY_DURABILITY;
    case 4:
      return RMW_QOS_POLICY_DEADLINE;
    case 8:
      return RMW_QOS_POLICY_LIVELINESS;
    case 11:
      return RMW_QOS_POLICY_RELIABILITY;
    case 13:
      return RMW_QOS_POLICY_HISTORY;
    case 21:
      return RMW_QOS_POLICY_LIFESPAN;
    default:
      return RMW_QOS_POLICY_INVALID;
  }
}

// What the event functions share: the checks, and the event of the core
// in the handle.
rmw_ret_t init(
  rmw_event_t * rmw_event, rmw_event_type_t event_type, bool of_publisher,
  rrmw_event * (*make)(const void *, uint32_t), const void * entity)
{
  const int kind = kind_of(event_type);
  const bool publishers =
    (kind >= RRMW_EVENT_LIVELINESS_LOST && kind <= RRMW_EVENT_PUBLICATION_MATCHED) ||
    kind == RRMW_EVENT_PUBLISHER_INCOMPATIBLE_TYPE;
  if (kind < 0 || publishers != of_publisher) {
    RMW_SET_ERROR_MSG("the event type is not supported");
    return RMW_RET_UNSUPPORTED;
  }
  rrmw_event * core = make(entity, static_cast<uint32_t>(kind));
  if (!core) {
    RMW_SET_ERROR_MSG("the event type is not supported");
    return RMW_RET_UNSUPPORTED;
  }
  rmw_event->implementation_identifier = rrmw_identifier();
  rmw_event->data = core;
  rmw_event->event_type = event_type;
  return RMW_RET_OK;
}

}  // namespace

extern "C"
{
bool
rmw_event_type_is_supported(rmw_event_type_t rmw_event_type)
{
  return kind_of(rmw_event_type) >= 0;
}

rmw_ret_t
rmw_publisher_event_init(
  rmw_event_t * rmw_event, const rmw_publisher_t * publisher, rmw_event_type_t event_type)
{
  RRMW_CHECK_NULL(rmw_event, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  return init(
    rmw_event, event_type, true,
    [](const void * entity, uint32_t kind) {
      return rrmw_publisher_event(static_cast<const rrmw_publisher *>(entity), kind);
    },
    static_cast<rmw_rustorb::Publisher *>(publisher->data)->core);
}

rmw_ret_t
rmw_subscription_event_init(
  rmw_event_t * rmw_event, const rmw_subscription_t * subscription,
  rmw_event_type_t event_type)
{
  RRMW_CHECK_NULL(rmw_event, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  return init(
    rmw_event, event_type, false,
    [](const void * entity, uint32_t kind) {
      return rrmw_subscription_event(static_cast<const rrmw_subscription *>(entity), kind);
    },
    static_cast<rmw_rustorb::Subscription *>(subscription->data)->core);
}

rmw_ret_t
rmw_take_event(const rmw_event_t * event_handle, void * event_info, bool * taken)
{
  RRMW_CHECK_NULL(event_handle, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(event_handle, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(event_info, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(taken, RMW_RET_INVALID_ARGUMENT);
  *taken = false;
  RRMW_CHECK_NULL(event_handle->data, RMW_RET_INVALID_ARGUMENT);
  rrmw_event_status status{};
  rrmw_event_take(static_cast<const rrmw_event *>(event_handle->data), &status);
  const auto total = static_cast<int32_t>(status.total_count);
  const auto total_change = static_cast<int32_t>(status.total_count_change);
  switch (event_handle->event_type) {
    case RMW_EVENT_LIVELINESS_CHANGED: {
        auto info = static_cast<rmw_liveliness_changed_status_t *>(event_info);
        info->alive_count = static_cast<int32_t>(status.current_count);
        info->not_alive_count = static_cast<int32_t>(status.not_alive_count);
        info->alive_count_change = static_cast<int32_t>(status.current_count_change);
        info->not_alive_count_change = static_cast<int32_t>(status.not_alive_count_change);
        break;
      }
    case RMW_EVENT_REQUESTED_DEADLINE_MISSED: {
        auto info = static_cast<rmw_requested_deadline_missed_status_t *>(event_info);
        info->total_count = total;
        info->total_count_change = total_change;
        break;
      }
    case RMW_EVENT_OFFERED_DEADLINE_MISSED: {
        auto info = static_cast<rmw_offered_deadline_missed_status_t *>(event_info);
        info->total_count = total;
        info->total_count_change = total_change;
        break;
      }
    case RMW_EVENT_LIVELINESS_LOST: {
        auto info = static_cast<rmw_liveliness_lost_status_t *>(event_info);
        info->total_count = total;
        info->total_count_change = total_change;
        break;
      }
    case RMW_EVENT_REQUESTED_QOS_INCOMPATIBLE:
    case RMW_EVENT_OFFERED_QOS_INCOMPATIBLE: {
        auto info = static_cast<rmw_qos_incompatible_event_status_t *>(event_info);
        info->total_count = total;
        info->total_count_change = total_change;
        info->last_policy_kind = policy_of(status.last_policy_id);
        break;
      }
    case RMW_EVENT_MESSAGE_LOST: {
        auto info = static_cast<rmw_message_lost_status_t *>(event_info);
        info->total_count = static_cast<size_t>(status.total_count);
        info->total_count_change = static_cast<size_t>(status.total_count_change);
        break;
      }
    case RMW_EVENT_SUBSCRIPTION_MATCHED:
    case RMW_EVENT_PUBLICATION_MATCHED: {
        auto info = static_cast<rmw_matched_status_t *>(event_info);
        info->total_count = static_cast<size_t>(status.total_count);
        info->total_count_change = static_cast<size_t>(status.total_count_change);
        info->current_count = static_cast<size_t>(status.current_count);
        info->current_count_change = static_cast<int32_t>(status.current_count_change);
        break;
      }
    case RMW_EVENT_SUBSCRIPTION_INCOMPATIBLE_TYPE:
    case RMW_EVENT_PUBLISHER_INCOMPATIBLE_TYPE: {
        auto info = static_cast<rmw_incompatible_type_status_t *>(event_info);
        info->total_count = total;
        info->total_count_change = total_change;
        break;
      }
    default:
      RMW_SET_ERROR_MSG("the event type is not supported");
      return RMW_RET_UNSUPPORTED;
  }
  *taken = true;
  return RMW_RET_OK;
}

rmw_ret_t
rmw_event_set_callback(
  rmw_event_t * event, rmw_event_callback_t callback, const void * user_data)
{
  RRMW_CHECK_NULL(event, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(event, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(event->data, RMW_RET_INVALID_ARGUMENT);
  rrmw_event_set_callback(static_cast<const rrmw_event *>(event->data), callback, user_data);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_event_fini(rmw_event_t * event)
{
  RRMW_CHECK_NULL(event, RMW_RET_INVALID_ARGUMENT);
  if (event->data) {
    RRMW_CHECK_OURS(event, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
    rrmw_event_free(static_cast<rrmw_event *>(event->data));
  }
  *event = rmw_get_zero_initialized_event();
  return RMW_RET_OK;
}
}  // extern "C"
