// The rmw functions of the stages to come: services and clients, the
// graph, and what is not planned (network flow endpoints, dynamic
// messages). Each says it is not supported. See README.md for the plan.

#include "rmw/dynamic_message_type_support.h"
#include "rmw/get_network_flow_endpoints.h"
#include "rmw/get_node_info_and_types.h"
#include "rmw/get_service_names_and_types.h"
#include "rmw/get_topic_endpoint_info.h"
#include "rmw/get_topic_names_and_types.h"

// Since Lyrical.
#if __has_include("rmw/get_service_endpoint_info.h")
#include "rmw/get_service_endpoint_info.h"
#define RRMW_HAS_SERVICE_ENDPOINT_INFO
#endif

#include "common.hpp"

#define NOT_YET(name) \
  RMW_SET_ERROR_MSG(#name " is not supported yet by rmw_rustorb"); \
  return RMW_RET_UNSUPPORTED;

// The response is `void *` up to Lyrical and `const void *` in Rolling:
// take the type from the declaration.
template<typename F>
struct ThirdArgument;
template<typename R, typename A, typename B, typename C>
struct ThirdArgument<R(A, B, C)>
{
  using type = C;
};
using ResponsePointer = ThirdArgument<decltype(rmw_send_response)>::type;

extern "C"
{
// ---- Services and clients ----

rmw_client_t *
rmw_create_client(
  const rmw_node_t *, const rosidl_service_type_support_t *, const char *,
  const rmw_qos_profile_t *)
{
  RMW_SET_ERROR_MSG("rmw_create_client is not supported yet by rmw_rustorb");
  return nullptr;
}

rmw_ret_t
rmw_destroy_client(rmw_node_t *, rmw_client_t *)
{
  NOT_YET(rmw_destroy_client)
}

rmw_ret_t
rmw_send_request(const rmw_client_t *, const void *, int64_t *)
{
  NOT_YET(rmw_send_request)
}

rmw_ret_t
rmw_take_response(const rmw_client_t *, rmw_service_info_t *, void *, bool *)
{
  NOT_YET(rmw_take_response)
}

rmw_ret_t
rmw_client_request_publisher_get_actual_qos(const rmw_client_t *, rmw_qos_profile_t *)
{
  NOT_YET(rmw_client_request_publisher_get_actual_qos)
}

rmw_ret_t
rmw_client_response_subscription_get_actual_qos(const rmw_client_t *, rmw_qos_profile_t *)
{
  NOT_YET(rmw_client_response_subscription_get_actual_qos)
}

rmw_ret_t
rmw_client_set_on_new_response_callback(rmw_client_t *, rmw_event_callback_t, const void *)
{
  NOT_YET(rmw_client_set_on_new_response_callback)
}

rmw_ret_t
rmw_get_gid_for_client(const rmw_client_t *, rmw_gid_t *)
{
  NOT_YET(rmw_get_gid_for_client)
}

rmw_ret_t
rmw_service_server_is_available(const rmw_node_t *, const rmw_client_t *, bool *)
{
  NOT_YET(rmw_service_server_is_available)
}

rmw_service_t *
rmw_create_service(
  const rmw_node_t *, const rosidl_service_type_support_t *, const char *,
  const rmw_qos_profile_t *)
{
  RMW_SET_ERROR_MSG("rmw_create_service is not supported yet by rmw_rustorb");
  return nullptr;
}

rmw_ret_t
rmw_destroy_service(rmw_node_t *, rmw_service_t *)
{
  NOT_YET(rmw_destroy_service)
}

rmw_ret_t
rmw_take_request(const rmw_service_t *, rmw_service_info_t *, void *, bool *)
{
  NOT_YET(rmw_take_request)
}

rmw_ret_t
rmw_send_response(const rmw_service_t *, rmw_request_id_t *, ResponsePointer)
{
  NOT_YET(rmw_send_response)
}

rmw_ret_t
rmw_service_request_subscription_get_actual_qos(const rmw_service_t *, rmw_qos_profile_t *)
{
  NOT_YET(rmw_service_request_subscription_get_actual_qos)
}

rmw_ret_t
rmw_service_response_publisher_get_actual_qos(const rmw_service_t *, rmw_qos_profile_t *)
{
  NOT_YET(rmw_service_response_publisher_get_actual_qos)
}

rmw_ret_t
rmw_service_set_on_new_request_callback(rmw_service_t *, rmw_event_callback_t, const void *)
{
  NOT_YET(rmw_service_set_on_new_request_callback)
}

// ---- The graph ----

rmw_ret_t
rmw_get_node_names(const rmw_node_t *, rcutils_string_array_t *, rcutils_string_array_t *)
{
  NOT_YET(rmw_get_node_names)
}

rmw_ret_t
rmw_get_node_names_with_enclaves(
  const rmw_node_t *, rcutils_string_array_t *, rcutils_string_array_t *,
  rcutils_string_array_t *)
{
  NOT_YET(rmw_get_node_names_with_enclaves)
}

rmw_ret_t
rmw_count_publishers(const rmw_node_t *, const char *, size_t *)
{
  NOT_YET(rmw_count_publishers)
}

rmw_ret_t
rmw_count_subscribers(const rmw_node_t *, const char *, size_t *)
{
  NOT_YET(rmw_count_subscribers)
}

rmw_ret_t
rmw_count_clients(const rmw_node_t *, const char *, size_t *)
{
  NOT_YET(rmw_count_clients)
}

rmw_ret_t
rmw_count_services(const rmw_node_t *, const char *, size_t *)
{
  NOT_YET(rmw_count_services)
}

rmw_ret_t
rmw_get_topic_names_and_types(
  const rmw_node_t *, rcutils_allocator_t *, bool, rmw_names_and_types_t *)
{
  NOT_YET(rmw_get_topic_names_and_types)
}

rmw_ret_t
rmw_get_service_names_and_types(
  const rmw_node_t *, rcutils_allocator_t *, rmw_names_and_types_t *)
{
  NOT_YET(rmw_get_service_names_and_types)
}

rmw_ret_t
rmw_get_subscriber_names_and_types_by_node(
  const rmw_node_t *, rcutils_allocator_t *, const char *, const char *, bool,
  rmw_names_and_types_t *)
{
  NOT_YET(rmw_get_subscriber_names_and_types_by_node)
}

rmw_ret_t
rmw_get_publisher_names_and_types_by_node(
  const rmw_node_t *, rcutils_allocator_t *, const char *, const char *, bool,
  rmw_names_and_types_t *)
{
  NOT_YET(rmw_get_publisher_names_and_types_by_node)
}

rmw_ret_t
rmw_get_service_names_and_types_by_node(
  const rmw_node_t *, rcutils_allocator_t *, const char *, const char *,
  rmw_names_and_types_t *)
{
  NOT_YET(rmw_get_service_names_and_types_by_node)
}

rmw_ret_t
rmw_get_client_names_and_types_by_node(
  const rmw_node_t *, rcutils_allocator_t *, const char *, const char *,
  rmw_names_and_types_t *)
{
  NOT_YET(rmw_get_client_names_and_types_by_node)
}

rmw_ret_t
rmw_get_publishers_info_by_topic(
  const rmw_node_t *, rcutils_allocator_t *, const char *, bool,
  rmw_topic_endpoint_info_array_t *)
{
  NOT_YET(rmw_get_publishers_info_by_topic)
}

rmw_ret_t
rmw_get_subscriptions_info_by_topic(
  const rmw_node_t *, rcutils_allocator_t *, const char *, bool,
  rmw_topic_endpoint_info_array_t *)
{
  NOT_YET(rmw_get_subscriptions_info_by_topic)
}

#ifdef RRMW_HAS_SERVICE_ENDPOINT_INFO
rmw_ret_t
rmw_get_clients_info_by_service(
  const rmw_node_t *, rcutils_allocator_t *, const char *, bool,
  rmw_service_endpoint_info_array_t *)
{
  NOT_YET(rmw_get_clients_info_by_service)
}

rmw_ret_t
rmw_get_servers_info_by_service(
  const rmw_node_t *, rcutils_allocator_t *, const char *, bool,
  rmw_service_endpoint_info_array_t *)
{
  NOT_YET(rmw_get_servers_info_by_service)
}
#endif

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
