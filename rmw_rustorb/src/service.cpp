// Services and clients: create and destroy, send and take requests and
// responses, whether a server is there, the QoS they have, and the
// callbacks for new requests and responses.

#include <cstring>
#include <new>

#include "rmw/allocators.h"
#include "rosidl_runtime_c/service_type_support_struct.h"
#include "rcutils/error_handling.h"
#include "rosidl_runtime_c/type_hash.h"
#include "rosidl_typesupport_introspection_c/identifier.h"
#include "rosidl_typesupport_introspection_cpp/identifier.hpp"

#include "common.hpp"
#include "typesupport.hpp"

namespace
{

rmw_rustorb::Client * data_of(const rmw_client_t * client)
{
  return static_cast<rmw_rustorb::Client *>(client->data);
}

rmw_rustorb::Service * data_of(const rmw_service_t * service)
{
  return static_cast<rmw_rustorb::Service *>(service->data);
}

// What the making of a client and of a service share: the checks, the
// QoS and the two types. False with the error set.
bool prepare(
  const rmw_node_t * node, const rosidl_service_type_support_t * type_support,
  const char * service_name, const rmw_qos_profile_t * qos_policies, rrmw_qos & qos,
  rmw_qos_profile_t & actual, const rrmw_type * & request, const rrmw_type * & response)
{
  RRMW_CHECK_NULL(node, false);
  RRMW_CHECK_OURS(node, false);
  RRMW_CHECK_NULL(type_support, false);
  RRMW_CHECK_NULL(service_name, false);
  RRMW_CHECK_NULL(qos_policies, false);
  if (!rmw_rustorb::valid_topic_name(
      service_name, qos_policies->avoid_ros_namespace_conventions))
  {
    return false;
  }
  // One profile for the writer and the reader of a service: what is
  // left to the system is decided as for a publisher (reliable).
  if (!rmw_rustorb::decide_qos(*qos_policies, true, qos, actual)) {
    return false;
  }
  // The type support must be one this implementation reads: asked by
  // its handle, as a type support of another kind has no such handle.
  if (!get_service_typesupport_handle(type_support, rosidl_typesupport_introspection_c__identifier)) {
    rcutils_reset_error();
    if (!get_service_typesupport_handle(
        type_support, rosidl_typesupport_introspection_cpp::typesupport_identifier))
    {
      rcutils_reset_error();
      RMW_SET_ERROR_MSG(
        "service type support offers neither rosidl_typesupport_introspection_c "
        "nor rosidl_typesupport_introspection_cpp");
      return false;
    }
  }
  if (!type_support->request_typesupport || !type_support->response_typesupport) {
    RMW_SET_ERROR_MSG("the service type support does not give its request and response");
    return false;
  }
  request = rmw_rustorb::message_type(type_support->request_typesupport);
  if (!request) {
    return false;
  }
  response = rmw_rustorb::message_type(type_support->response_typesupport);
  return response != nullptr;
}

// The type hash of the service for the core (its version, then its
// value) in `octets`: announced by the endpoints of clients and services
// since Lyrical, where the graph tells it (rmw_get_clients_info_by_service).
// NULL before, and when the type support has none.
const uint8_t * service_hash(
  const rosidl_service_type_support_t * type_support, uint8_t (& octets)[33])
{
#if __has_include("rmw/get_service_endpoint_info.h")
  const rosidl_type_hash_t * hash =
    type_support->get_type_hash_func ? type_support->get_type_hash_func(type_support) : nullptr;
  if (hash && hash->version != 0) {
    octets[0] = hash->version;
    std::memcpy(octets + 1, hash->value, 32);
    return octets;
  }
#else
  (void)type_support;
  (void)octets;
#endif
  return nullptr;
}

void fill(rmw_service_info_t * to, const rrmw_service_info & from)
{
  to->source_timestamp = from.source_timestamp;
  to->received_timestamp = from.received_timestamp;
  to->request_id.sequence_number = from.sequence_number;
  std::memset(to->request_id.writer_guid, 0, sizeof(to->request_id.writer_guid));
  std::memcpy(to->request_id.writer_guid, from.writer_guid, sizeof(from.writer_guid));
}

rmw_ret_t taken_or_not(int32_t result, bool * taken)
{
  switch (result) {
    case 1:
      *taken = true;
      return RMW_RET_OK;
    case 0:
      return RMW_RET_OK;
    default:
      RMW_SET_ERROR_MSG(rrmw_last_error());
      return RMW_RET_ERROR;
  }
}

}  // namespace

extern "C"
{
rmw_client_t *
rmw_create_client(
  const rmw_node_t * node, const rosidl_service_type_support_t * type_support,
  const char * service_name, const rmw_qos_profile_t * qos_policies)
{
  rrmw_qos qos;
  rmw_qos_profile_t actual;
  const rrmw_type * request = nullptr;
  const rrmw_type * response = nullptr;
  if (!prepare(node, type_support, service_name, qos_policies, qos, actual, request, response)) {
    return nullptr;
  }
  auto data = new (std::nothrow) rmw_rustorb::Client();
  rmw_client_t * client = rmw_client_allocate();
  char * name_copy = rmw_rustorb::copy_string(service_name);
  if (data && client && name_copy) {
    uint8_t hash[33] = {};
    data->core = rrmw_client_new(
      static_cast<rmw_rustorb::Node *>(node->data)->core, request, response, service_name,
      &qos, service_hash(type_support, hash));
    if (!data->core) {
      RMW_SET_ERROR_MSG(rrmw_last_error());
    }
  } else {
    RMW_SET_ERROR_MSG("no memory for the client");
  }
  if (!data || !data->core) {
    delete data;
    rmw_free(name_copy);
    if (client) {
      rmw_client_free(client);
    }
    return nullptr;
  }
  data->qos = actual;
  client->implementation_identifier = rrmw_identifier();
  client->data = data;
  client->service_name = name_copy;
  return client;
}

rmw_ret_t
rmw_destroy_client(rmw_node_t * node, rmw_client_t * client)
{
  RRMW_CHECK_NULL(node, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(node, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(client, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(client, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  auto data = data_of(client);
  rrmw_client_free(data->core);
  delete data;
  rmw_free(const_cast<char *>(client->service_name));
  rmw_client_free(client);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_send_request(const rmw_client_t * client, const void * ros_request, int64_t * sequence_id)
{
  RRMW_CHECK_NULL(client, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(client, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(ros_request, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(sequence_id, RMW_RET_INVALID_ARGUMENT);
  if (!rrmw_client_send(data_of(client)->core, ros_request, sequence_id)) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

rmw_ret_t
rmw_take_response(
  const rmw_client_t * client, rmw_service_info_t * request_header, void * ros_response,
  bool * taken)
{
  RRMW_CHECK_NULL(client, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(client, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(request_header, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(ros_response, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(taken, RMW_RET_INVALID_ARGUMENT);
  *taken = false;
  rrmw_service_info info;
  rmw_ret_t ret = taken_or_not(rrmw_client_take(data_of(client)->core, ros_response, &info), taken);
  if (*taken) {
    fill(request_header, info);
  }
  return ret;
}

rmw_ret_t
rmw_client_request_publisher_get_actual_qos(const rmw_client_t * client, rmw_qos_profile_t * qos)
{
  RRMW_CHECK_NULL(client, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(client, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(qos, RMW_RET_INVALID_ARGUMENT);
  *qos = data_of(client)->qos;
  return RMW_RET_OK;
}

rmw_ret_t
rmw_client_response_subscription_get_actual_qos(
  const rmw_client_t * client, rmw_qos_profile_t * qos)
{
  return rmw_client_request_publisher_get_actual_qos(client, qos);
}

rmw_ret_t
rmw_client_set_on_new_response_callback(
  rmw_client_t * client, rmw_event_callback_t callback, const void * user_data)
{
  RRMW_CHECK_NULL(client, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(client, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  rrmw_client_set_callback(data_of(client)->core, callback, user_data);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_get_gid_for_client(const rmw_client_t * client, rmw_gid_t * gid)
{
  RRMW_CHECK_NULL(client, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(client, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(gid, RMW_RET_INVALID_ARGUMENT);
  gid->implementation_identifier = rrmw_identifier();
  std::memset(gid->data, 0, sizeof(gid->data));
  rrmw_client_gid(data_of(client)->core, gid->data);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_service_server_is_available(
  const rmw_node_t * node, const rmw_client_t * client, bool * is_available)
{
  RRMW_CHECK_NULL(node, RRMW_RET_MISSING);
  RRMW_CHECK_OURS(node, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(client, RRMW_RET_MISSING);
  RRMW_CHECK_OURS(client, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(is_available, RRMW_RET_MISSING);
  *is_available = rrmw_client_server_available(data_of(client)->core);
  return RMW_RET_OK;
}

rmw_service_t *
rmw_create_service(
  const rmw_node_t * node, const rosidl_service_type_support_t * type_support,
  const char * service_name, const rmw_qos_profile_t * qos_policies)
{
  rrmw_qos qos;
  rmw_qos_profile_t actual;
  const rrmw_type * request = nullptr;
  const rrmw_type * response = nullptr;
  if (!prepare(node, type_support, service_name, qos_policies, qos, actual, request, response)) {
    return nullptr;
  }
  auto data = new (std::nothrow) rmw_rustorb::Service();
  rmw_service_t * service = rmw_service_allocate();
  char * name_copy = rmw_rustorb::copy_string(service_name);
  if (data && service && name_copy) {
    uint8_t hash[33] = {};
    data->core = rrmw_service_new(
      static_cast<rmw_rustorb::Node *>(node->data)->core, request, response, service_name,
      &qos, service_hash(type_support, hash));
    if (!data->core) {
      RMW_SET_ERROR_MSG(rrmw_last_error());
    }
  } else {
    RMW_SET_ERROR_MSG("no memory for the service");
  }
  if (!data || !data->core) {
    delete data;
    rmw_free(name_copy);
    if (service) {
      rmw_service_free(service);
    }
    return nullptr;
  }
  data->qos = actual;
  service->implementation_identifier = rrmw_identifier();
  service->data = data;
  service->service_name = name_copy;
  return service;
}

rmw_ret_t
rmw_destroy_service(rmw_node_t * node, rmw_service_t * service)
{
  RRMW_CHECK_NULL(node, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(node, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(service, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(service, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  auto data = data_of(service);
  rrmw_service_free(data->core);
  delete data;
  rmw_free(const_cast<char *>(service->service_name));
  rmw_service_free(service);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_take_request(
  const rmw_service_t * service, rmw_service_info_t * request_header, void * ros_request,
  bool * taken)
{
  RRMW_CHECK_NULL(service, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(service, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(request_header, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(ros_request, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(taken, RMW_RET_INVALID_ARGUMENT);
  *taken = false;
  rrmw_service_info info;
  rmw_ret_t ret =
    taken_or_not(rrmw_service_take(data_of(service)->core, ros_request, &info), taken);
  if (*taken) {
    fill(request_header, info);
  }
  return ret;
}

rmw_ret_t
rmw_send_response(
  const rmw_service_t * service, rmw_request_id_t * request_header,
  rmw_rustorb::ResponsePointer ros_response)
{
  RRMW_CHECK_NULL(service, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(service, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(request_header, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(ros_response, RMW_RET_INVALID_ARGUMENT);
  if (!rrmw_service_send(
      data_of(service)->core, request_header->writer_guid, request_header->sequence_number,
      ros_response))
  {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

rmw_ret_t
rmw_service_request_subscription_get_actual_qos(
  const rmw_service_t * service, rmw_qos_profile_t * qos)
{
  RRMW_CHECK_NULL(service, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(service, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(qos, RMW_RET_INVALID_ARGUMENT);
  *qos = data_of(service)->qos;
  return RMW_RET_OK;
}

rmw_ret_t
rmw_service_response_publisher_get_actual_qos(
  const rmw_service_t * service, rmw_qos_profile_t * qos)
{
  return rmw_service_request_subscription_get_actual_qos(service, qos);
}

rmw_ret_t
rmw_service_set_on_new_request_callback(
  rmw_service_t * service, rmw_event_callback_t callback, const void * user_data)
{
  RRMW_CHECK_NULL(service, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(service, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  rrmw_service_set_callback(data_of(service)->core, callback, user_data);
  return RMW_RET_OK;
}
}  // extern "C"
