// The small ones: features, the log level, events (none yet).

#include "rmw/event.h"
#include "rmw/features.h"

#include "common.hpp"

extern "C"
{
bool
rmw_feature_supported(rmw_feature_t feature)
{
  // Of a message taken, its sequence number at its publisher is known.
  return feature == RMW_FEATURE_MESSAGE_INFO_PUBLICATION_SEQUENCE_NUMBER;
}

rmw_ret_t
rmw_set_log_severity(rmw_log_severity_t /*severity*/)
{
  // The DDS underneath does not log.
  return RMW_RET_OK;
}

// Events (deadlines missed, incompatible QoS, matches, ...) are not
// done yet: none is supported, and the callers are told so.

bool
rmw_event_type_is_supported(rmw_event_type_t /*rmw_event_type*/)
{
  return false;
}

rmw_ret_t
rmw_publisher_event_init(
  rmw_event_t * /*rmw_event*/,
  const rmw_publisher_t * /*publisher*/,
  rmw_event_type_t /*event_type*/)
{
  RMW_SET_ERROR_MSG("events are not supported yet");
  return RMW_RET_UNSUPPORTED;
}

rmw_ret_t
rmw_subscription_event_init(
  rmw_event_t * /*rmw_event*/,
  const rmw_subscription_t * /*subscription*/,
  rmw_event_type_t /*event_type*/)
{
  RMW_SET_ERROR_MSG("events are not supported yet");
  return RMW_RET_UNSUPPORTED;
}

rmw_ret_t
rmw_take_event(const rmw_event_t * /*event_handle*/, void * /*event_info*/, bool * /*taken*/)
{
  RMW_SET_ERROR_MSG("events are not supported yet");
  return RMW_RET_UNSUPPORTED;
}

rmw_ret_t
rmw_event_set_callback(
  rmw_event_t * /*event*/, rmw_event_callback_t /*callback*/, const void * /*user_data*/)
{
  RMW_SET_ERROR_MSG("events are not supported yet");
  return RMW_RET_UNSUPPORTED;
}

rmw_ret_t
rmw_event_fini(rmw_event_t * event)
{
  RRMW_CHECK_NULL(event, RMW_RET_INVALID_ARGUMENT);
  *event = rmw_get_zero_initialized_event();
  return RMW_RET_OK;
}
}  // extern "C"
