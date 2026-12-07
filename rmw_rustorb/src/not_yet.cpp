// The rmw functions that are not planned (network flow endpoints,
// dynamic messages). Each says it is not supported.

#include "rmw/dynamic_message_type_support.h"
#include "rmw/get_network_flow_endpoints.h"

#include "common.hpp"

#define NOT_YET(name) \
  RMW_SET_ERROR_MSG(#name " is not supported yet by rmw_rustorb"); \
  return RMW_RET_UNSUPPORTED;

extern "C"
{
// ---- Not planned ----

rmw_ret_t
rmw_publisher_get_network_flow_endpoints(
  const rmw_publisher_t *, rcutils_allocator_t *, rmw_network_flow_endpoint_array_t *)
{
  NOT_YET(rmw_publisher_get_network_flow_endpoints)
}

rmw_ret_t
rmw_subscription_get_network_flow_endpoints(
  const rmw_subscription_t *, rcutils_allocator_t *, rmw_network_flow_endpoint_array_t *)
{
  NOT_YET(rmw_subscription_get_network_flow_endpoints)
}

rmw_ret_t
rmw_take_dynamic_message(
  const rmw_subscription_t *, rosidl_dynamic_typesupport_dynamic_data_t *, bool *,
  rmw_subscription_allocation_t *)
{
  NOT_YET(rmw_take_dynamic_message)
}

rmw_ret_t
rmw_take_dynamic_message_with_info(
  const rmw_subscription_t *, rosidl_dynamic_typesupport_dynamic_data_t *, bool *,
  rmw_message_info_t *, rmw_subscription_allocation_t *)
{
  NOT_YET(rmw_take_dynamic_message_with_info)
}

rmw_ret_t
rmw_serialization_support_init(
  const char *, rcutils_allocator_t *, rosidl_dynamic_typesupport_serialization_support_t *)
{
  NOT_YET(rmw_serialization_support_init)
}
}  // extern "C"
