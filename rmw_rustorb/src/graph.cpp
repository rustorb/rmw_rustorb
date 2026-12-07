// The graph: the nodes, the topics and services with their types, how
// many publishers, subscriptions, servers and clients a name has, and
// who publishes and subscribes to a topic. The answers come from the
// core (core/src/graph.rs).

#include <memory>

#include "rcutils/allocator.h"
#include "rcutils/strdup.h"
#include "rcutils/types/string_array.h"
#include "rmw/get_node_info_and_types.h"
#include "rmw/get_service_names_and_types.h"
#include "rmw/get_topic_endpoint_info.h"
#include "rmw/get_topic_names_and_types.h"
#include "rmw/names_and_types.h"
#include "rmw/sanity_checks.h"
#include "rmw/topic_endpoint_info_array.h"
#include "rmw/validate_full_topic_name.h"
#include "rmw/validate_namespace.h"
#include "rmw/validate_node_name.h"
#include "rosidl_runtime_c/type_hash.h"

// Since Lyrical.
#if __has_include("rmw/get_service_endpoint_info.h")
#include "rmw/get_service_endpoint_info.h"
#define RRMW_HAS_SERVICE_ENDPOINT_INFO
#endif

#include "common.hpp"

namespace
{

struct FreeRows
{
  void operator()(rrmw_rows * rows) const {rrmw_rows_free(rows);}
};
using Rows = std::unique_ptr<rrmw_rows, FreeRows>;

struct FreeEndpoints
{
  void operator()(rrmw_endpoints * endpoints) const {rrmw_endpoints_free(endpoints);}
};
using Endpoints = std::unique_ptr<rrmw_endpoints, FreeEndpoints>;

// The context of a node of ours, or NULL with the error set.
const rrmw_context * context_of(const rmw_node_t * node)
{
  if (!node->context || !node->context->impl || !node->context->impl->core) {
    RMW_SET_ERROR_MSG("the node has no context");
    return nullptr;
  }
  return node->context->impl->core;
}

// Checks the node of a question about the graph.
#define RRMW_CHECK_NODE(node) \
  RRMW_CHECK_NULL(node, RMW_RET_INVALID_ARGUMENT); \
  RRMW_CHECK_OURS(node, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);

#define RRMW_CHECK_ALLOCATOR(allocator) \
  if (!(allocator) || !rcutils_allocator_is_valid(allocator)) { \
    RMW_SET_ERROR_MSG("allocator is not valid"); \
    return RMW_RET_INVALID_ARGUMENT; \
  }

// Copies column `column` of the rows into a zero-initialized array.
rmw_ret_t copy_column(
  const rrmw_rows * rows, size_t column, rcutils_string_array_t * array,
  rcutils_allocator_t * allocator)
{
  const size_t count = rrmw_rows_len(rows);
  if (rcutils_string_array_init(array, count, allocator) != RCUTILS_RET_OK) {
    RMW_SET_ERROR_MSG("no memory for the names");
    return RMW_RET_BAD_ALLOC;
  }
  for (size_t i = 0; i < count; ++i) {
    const char * s = rrmw_row_get(rows, i, column);
    array->data[i] = rcutils_strdup(s ? s : "", *allocator);
    if (!array->data[i]) {
      RMW_SET_ERROR_MSG("no memory for the names");
      return RMW_RET_BAD_ALLOC;
    }
  }
  return RMW_RET_OK;
}

void fini(rcutils_string_array_t * array)
{
  if (array && rcutils_string_array_fini(array) != RCUTILS_RET_OK) {
    rcutils_reset_error();
  }
}

rmw_ret_t node_names(
  const rmw_node_t * node, rcutils_string_array_t * node_names,
  rcutils_string_array_t * node_namespaces, rcutils_string_array_t * enclaves)
{
  RRMW_CHECK_NODE(node);
  if (rmw_check_zero_rmw_string_array(node_names) != RMW_RET_OK ||
    rmw_check_zero_rmw_string_array(node_namespaces) != RMW_RET_OK ||
    (enclaves && rmw_check_zero_rmw_string_array(enclaves) != RMW_RET_OK))
  {
    return RMW_RET_INVALID_ARGUMENT;
  }
  const rrmw_context * context = context_of(node);
  if (!context) {
    return RMW_RET_ERROR;
  }
  Rows rows(rrmw_node_names(context));
  if (!rows) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  rcutils_allocator_t allocator = rcutils_get_default_allocator();
  rmw_ret_t ret = copy_column(rows.get(), 0, node_names, &allocator);
  if (ret == RMW_RET_OK) {
    ret = copy_column(rows.get(), 1, node_namespaces, &allocator);
  }
  if (ret == RMW_RET_OK && enclaves) {
    ret = copy_column(rows.get(), 2, enclaves, &allocator);
  }
  if (ret != RMW_RET_OK) {
    fini(node_names);
    fini(node_namespaces);
    fini(enclaves);
  }
  return ret;
}

rmw_ret_t count(const rmw_node_t * node, uint32_t kind, const char * name, size_t * count)
{
  RRMW_CHECK_NODE(node);
  RRMW_CHECK_NULL(name, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(count, RMW_RET_INVALID_ARGUMENT);
  int result = RMW_TOPIC_VALID;
  if (rmw_validate_full_topic_name(name, &result, nullptr) != RMW_RET_OK) {
    return RMW_RET_ERROR;
  }
  if (result != RMW_TOPIC_VALID) {
    RMW_SET_ERROR_MSG_WITH_FORMAT_STRING(
      "'%s' is not a fully qualified name: %s", name,
      rmw_full_topic_name_validation_result_string(result));
    return RMW_RET_INVALID_ARGUMENT;
  }
  const rrmw_context * context = context_of(node);
  if (!context) {
    return RMW_RET_ERROR;
  }
  if (!rrmw_count(context, kind, name, count)) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

// The names and types of `kind`, of the whole graph or of one node
// (`by_node`).
rmw_ret_t names_and_types(
  const rmw_node_t * node, rcutils_allocator_t * allocator, uint32_t kind, bool by_node,
  const char * node_name, const char * node_namespace, bool no_demangle,
  rmw_names_and_types_t * names_and_types)
{
  RRMW_CHECK_NODE(node);
  RRMW_CHECK_ALLOCATOR(allocator);
  if (by_node) {
    int result = RMW_NODE_NAME_VALID;
    if (!node_name || rmw_validate_node_name(node_name, &result, nullptr) != RMW_RET_OK ||
      result != RMW_NODE_NAME_VALID)
    {
      rmw_reset_error();
      RMW_SET_ERROR_MSG("node_name is not a valid node name");
      return RMW_RET_INVALID_ARGUMENT;
    }
    result = RMW_NAMESPACE_VALID;
    if (!node_namespace ||
      rmw_validate_namespace(node_namespace, &result, nullptr) != RMW_RET_OK ||
      result != RMW_NAMESPACE_VALID)
    {
      rmw_reset_error();
      RMW_SET_ERROR_MSG("node_namespace is not a valid namespace");
      return RMW_RET_INVALID_ARGUMENT;
    }
  }
  if (rmw_names_and_types_check_zero(names_and_types) != RMW_RET_OK) {
    return RMW_RET_INVALID_ARGUMENT;
  }
  const rrmw_context * context = context_of(node);
  if (!context) {
    return RMW_RET_ERROR;
  }
  bool found = true;
  Rows rows(rrmw_names_and_types(
      context, kind, by_node ? node_name : nullptr, by_node ? node_namespace : nullptr,
      no_demangle, &found));
  if (!rows) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  if (!found) {
    RMW_SET_ERROR_MSG_WITH_FORMAT_STRING(
      "the graph has no node '%s' in '%s'", node_name, node_namespace);
    return RMW_RET_NODE_NAME_NON_EXISTENT;
  }
  const size_t count = rrmw_rows_len(rows.get());
  if (count == 0) {
    return RMW_RET_OK;
  }
  rmw_ret_t ret = rmw_names_and_types_init(names_and_types, count, allocator);
  if (ret != RMW_RET_OK) {
    return ret;
  }
  for (size_t i = 0; i < count && ret == RMW_RET_OK; ++i) {
    names_and_types->names.data[i] = rcutils_strdup(rrmw_row_get(rows.get(), i, 0), *allocator);
    const size_t types = rrmw_row_len(rows.get(), i) - 1;
    if (!names_and_types->names.data[i] ||
      rcutils_string_array_init(&names_and_types->types[i], types, allocator) !=
      RCUTILS_RET_OK)
    {
      ret = RMW_RET_BAD_ALLOC;
      break;
    }
    for (size_t t = 0; t < types; ++t) {
      names_and_types->types[i].data[t] =
        rcutils_strdup(rrmw_row_get(rows.get(), i, t + 1), *allocator);
      if (!names_and_types->types[i].data[t]) {
        ret = RMW_RET_BAD_ALLOC;
        break;
      }
    }
  }
  if (ret != RMW_RET_OK) {
    rmw_reset_error();
    if (rmw_names_and_types_fini(names_and_types) != RMW_RET_OK) {
      rmw_reset_error();
    }
    RMW_SET_ERROR_MSG("no memory for the names and types");
  }
  return ret;
}

rmw_qos_profile_t qos_of(const rrmw_endpoint_info & e)
{
  rmw_qos_profile_t qos{};
  switch (e.history) {
    case RRMW_HISTORY_KEEP_LAST:
      qos.history = RMW_QOS_POLICY_HISTORY_KEEP_LAST;
      qos.depth = e.depth;
      break;
    case RRMW_HISTORY_KEEP_ALL:
      qos.history = RMW_QOS_POLICY_HISTORY_KEEP_ALL;
      break;
    default:
      // DDS discovery does not tell the history of another participant's
      // endpoint.
      qos.history = RMW_QOS_POLICY_HISTORY_UNKNOWN;
      break;
  }
  qos.reliability = e.reliable ?
    RMW_QOS_POLICY_RELIABILITY_RELIABLE : RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
  qos.durability = e.transient_local ?
    RMW_QOS_POLICY_DURABILITY_TRANSIENT_LOCAL : RMW_QOS_POLICY_DURABILITY_VOLATILE;
  qos.deadline = rmw_rustorb::duration(e.deadline_ns);
  qos.lifespan = rmw_rustorb::duration(e.lifespan_ns);
  switch (e.liveliness) {
    case RRMW_LIVELINESS_AUTOMATIC:
      qos.liveliness = RMW_QOS_POLICY_LIVELINESS_AUTOMATIC;
      break;
    case RRMW_LIVELINESS_MANUAL_BY_TOPIC:
      qos.liveliness = RMW_QOS_POLICY_LIVELINESS_MANUAL_BY_TOPIC;
      break;
    default:
      qos.liveliness = RMW_QOS_POLICY_LIVELINESS_UNKNOWN;
      break;
  }
  qos.liveliness_lease_duration = rmw_rustorb::duration(e.lease_ns);
  qos.avoid_ros_namespace_conventions = false;
  return qos;
}

rmw_ret_t endpoints_info(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * topic_name,
  bool no_mangle, bool writers, rmw_topic_endpoint_info_array_t * info_array)
{
  RRMW_CHECK_NODE(node);
  RRMW_CHECK_ALLOCATOR(allocator);
  RRMW_CHECK_NULL(topic_name, RMW_RET_INVALID_ARGUMENT);
  if (rmw_topic_endpoint_info_array_check_zero(info_array) != RMW_RET_OK) {
    return RMW_RET_INVALID_ARGUMENT;
  }
  const rrmw_context * context = context_of(node);
  if (!context) {
    return RMW_RET_ERROR;
  }
  Endpoints endpoints(rrmw_endpoints_of(context, writers, topic_name, no_mangle));
  if (!endpoints) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  const size_t count = rrmw_endpoints_len(endpoints.get());
  if (count == 0) {
    return RMW_RET_OK;
  }
  rmw_ret_t ret = rmw_topic_endpoint_info_array_init_with_size(info_array, count, allocator);
  if (ret != RMW_RET_OK) {
    return ret;
  }
  for (size_t i = 0; i < count && ret == RMW_RET_OK; ++i) {
    rrmw_endpoint_info e{};
    if (!rrmw_endpoints_get(endpoints.get(), i, &e)) {
      RMW_SET_ERROR_MSG("an endpoint of the graph is missing");
      ret = RMW_RET_ERROR;
      break;
    }
    rmw_topic_endpoint_info_t * info = &info_array->info_array[i];
    rosidl_type_hash_t hash = rosidl_get_zero_initialized_type_hash();
    hash.version = e.hash_version;
    std::memcpy(hash.value, e.hash, sizeof(hash.value));
    const rmw_qos_profile_t qos = qos_of(e);
    ret = rmw_topic_endpoint_info_set_node_name(info, e.node_name, allocator);
    if (ret == RMW_RET_OK) {
      ret = rmw_topic_endpoint_info_set_node_namespace(info, e.node_namespace, allocator);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_topic_endpoint_info_set_topic_type(info, e.type_name, allocator);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_topic_endpoint_info_set_topic_type_hash(info, &hash);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_topic_endpoint_info_set_endpoint_type(
        info, writers ? RMW_ENDPOINT_PUBLISHER : RMW_ENDPOINT_SUBSCRIPTION);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_topic_endpoint_info_set_gid(info, e.gid, sizeof(e.gid));
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_topic_endpoint_info_set_qos_profile(info, &qos);
    }
  }
  if (ret != RMW_RET_OK) {
    // Keep the first error: what the cleaning up says is of no use.
    rcutils_error_string_t first = rmw_get_error_string();
    rmw_reset_error();
    if (rmw_topic_endpoint_info_array_fini(info_array, allocator) != RMW_RET_OK) {
      rmw_reset_error();
    }
    RMW_SET_ERROR_MSG(first.str);
  }
  return ret;
}

#ifdef RRMW_HAS_SERVICE_ENDPOINT_INFO
// The clients or the servers of a service: each has two endpoints, its
// reader and its writer, in that order.
rmw_ret_t service_endpoints_info(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * service_name,
  bool no_mangle, bool clients, rmw_service_endpoint_info_array_t * info_array)
{
  RRMW_CHECK_NODE(node);
  RRMW_CHECK_ALLOCATOR(allocator);
  RRMW_CHECK_NULL(service_name, RMW_RET_INVALID_ARGUMENT);
  if (rmw_service_endpoint_info_array_check_zero(info_array) != RMW_RET_OK) {
    return RMW_RET_INVALID_ARGUMENT;
  }
  if (no_mangle) {
    // A service is two DDS topics: there is no name of DDS to look for.
    RMW_SET_ERROR_MSG(
      "no_mangle is not supported for services: ask for the endpoints of their topics");
    return RMW_RET_INVALID_ARGUMENT;
  }
  const rrmw_context * context = context_of(node);
  if (!context) {
    return RMW_RET_ERROR;
  }
  Endpoints endpoints(rrmw_service_endpoints_of(context, clients, service_name));
  if (!endpoints) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  const size_t count = rrmw_endpoints_len(endpoints.get()) / 2;
  if (count == 0) {
    return RMW_RET_OK;
  }
  rmw_ret_t ret = rmw_service_endpoint_info_array_init_with_size(info_array, count, allocator);
  if (ret != RMW_RET_OK) {
    return ret;
  }
  for (size_t i = 0; i < count && ret == RMW_RET_OK; ++i) {
    rrmw_endpoint_info reader{};
    rrmw_endpoint_info writer{};
    if (!rrmw_endpoints_get(endpoints.get(), 2 * i, &reader) ||
      !rrmw_endpoints_get(endpoints.get(), 2 * i + 1, &writer))
    {
      RMW_SET_ERROR_MSG("an endpoint of the graph is missing");
      ret = RMW_RET_ERROR;
      break;
    }
    rmw_service_endpoint_info_t * info = &info_array->info_array[i];
    // What tells the request: of a client its writer, of a server its
    // reader.
    const rrmw_endpoint_info & request = clients ? writer : reader;
    rosidl_type_hash_t hash = rosidl_get_zero_initialized_type_hash();
    hash.version = request.hash_version;
    std::memcpy(hash.value, request.hash, sizeof(hash.value));
    uint8_t gids[2 * RMW_GID_STORAGE_SIZE] = {};
    std::memcpy(gids, reader.gid, sizeof(reader.gid));
    std::memcpy(gids + RMW_GID_STORAGE_SIZE, writer.gid, sizeof(writer.gid));
    const rmw_qos_profile_t qos[2] = {qos_of(reader), qos_of(writer)};
    ret = rmw_service_endpoint_info_set_node_name(info, request.node_name, allocator);
    if (ret == RMW_RET_OK) {
      ret = rmw_service_endpoint_info_set_node_namespace(
        info, request.node_namespace, allocator);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_service_endpoint_info_set_service_type(info, request.type_name, allocator);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_service_endpoint_info_set_service_type_hash(info, &hash);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_service_endpoint_info_set_endpoint_type(
        info, clients ? RMW_ENDPOINT_CLIENT : RMW_ENDPOINT_SERVER);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_service_endpoint_info_set_endpoint_count(info, 2);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_service_endpoint_info_set_gids(info, gids, 2, RMW_GID_STORAGE_SIZE, allocator);
    }
    if (ret == RMW_RET_OK) {
      ret = rmw_service_endpoint_info_set_qos_profiles(info, qos, 2, allocator);
    }
  }
  if (ret != RMW_RET_OK) {
    rcutils_error_string_t first = rmw_get_error_string();
    rmw_reset_error();
    if (rmw_service_endpoint_info_array_fini(info_array, allocator) != RMW_RET_OK) {
      rmw_reset_error();
    }
    RMW_SET_ERROR_MSG(first.str);
  }
  return ret;
}
#endif

}  // namespace

extern "C"
{
rmw_ret_t
rmw_get_node_names(
  const rmw_node_t * node, rcutils_string_array_t * node_names,
  rcutils_string_array_t * node_namespaces)
{
  return ::node_names(node, node_names, node_namespaces, nullptr);
}

rmw_ret_t
rmw_get_node_names_with_enclaves(
  const rmw_node_t * node, rcutils_string_array_t * node_names,
  rcutils_string_array_t * node_namespaces, rcutils_string_array_t * enclaves)
{
  RRMW_CHECK_NULL(enclaves, RMW_RET_INVALID_ARGUMENT);
  return ::node_names(node, node_names, node_namespaces, enclaves);
}

rmw_ret_t
rmw_count_publishers(const rmw_node_t * node, const char * topic_name, size_t * count)
{
  return ::count(node, RRMW_PUBLISHERS, topic_name, count);
}

rmw_ret_t
rmw_count_subscribers(const rmw_node_t * node, const char * topic_name, size_t * count)
{
  return ::count(node, RRMW_SUBSCRIPTIONS, topic_name, count);
}

rmw_ret_t
rmw_count_clients(const rmw_node_t * node, const char * service_name, size_t * count)
{
  return ::count(node, RRMW_CLIENTS, service_name, count);
}

rmw_ret_t
rmw_count_services(const rmw_node_t * node, const char * service_name, size_t * count)
{
  return ::count(node, RRMW_SERVERS, service_name, count);
}

rmw_ret_t
rmw_get_topic_names_and_types(
  const rmw_node_t * node, rcutils_allocator_t * allocator, bool no_demangle,
  rmw_names_and_types_t * topic_names_and_types)
{
  return ::names_and_types(
    node, allocator, RRMW_TOPICS, false, nullptr, nullptr, no_demangle,
    topic_names_and_types);
}

rmw_ret_t
rmw_get_service_names_and_types(
  const rmw_node_t * node, rcutils_allocator_t * allocator,
  rmw_names_and_types_t * service_names_and_types)
{
  return ::names_and_types(
    node, allocator, RRMW_SERVICES, false, nullptr, nullptr, false,
    service_names_and_types);
}

rmw_ret_t
rmw_get_subscriber_names_and_types_by_node(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * node_name,
  const char * node_namespace, bool no_demangle, rmw_names_and_types_t * topic_names_and_types)
{
  return ::names_and_types(
    node, allocator, RRMW_SUBSCRIPTIONS, true, node_name, node_namespace, no_demangle,
    topic_names_and_types);
}

rmw_ret_t
rmw_get_publisher_names_and_types_by_node(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * node_name,
  const char * node_namespace, bool no_demangle, rmw_names_and_types_t * topic_names_and_types)
{
  return ::names_and_types(
    node, allocator, RRMW_PUBLISHERS, true, node_name, node_namespace, no_demangle,
    topic_names_and_types);
}

rmw_ret_t
rmw_get_service_names_and_types_by_node(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * node_name,
  const char * node_namespace, rmw_names_and_types_t * service_names_and_types)
{
  return ::names_and_types(
    node, allocator, RRMW_SERVERS, true, node_name, node_namespace, false,
    service_names_and_types);
}

rmw_ret_t
rmw_get_client_names_and_types_by_node(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * node_name,
  const char * node_namespace, rmw_names_and_types_t * service_names_and_types)
{
  return ::names_and_types(
    node, allocator, RRMW_CLIENTS, true, node_name, node_namespace, false,
    service_names_and_types);
}

rmw_ret_t
rmw_get_publishers_info_by_topic(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * topic_name,
  bool no_mangle, rmw_topic_endpoint_info_array_t * publishers_info)
{
  return ::endpoints_info(node, allocator, topic_name, no_mangle, true, publishers_info);
}

rmw_ret_t
rmw_get_subscriptions_info_by_topic(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * topic_name,
  bool no_mangle, rmw_topic_endpoint_info_array_t * subscriptions_info)
{
  return ::endpoints_info(node, allocator, topic_name, no_mangle, false, subscriptions_info);
}

#ifdef RRMW_HAS_SERVICE_ENDPOINT_INFO
rmw_ret_t
rmw_get_clients_info_by_service(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * service_name,
  bool no_mangle, rmw_service_endpoint_info_array_t * clients_info)
{
  return ::service_endpoints_info(node, allocator, service_name, no_mangle, true, clients_info);
}

rmw_ret_t
rmw_get_servers_info_by_service(
  const rmw_node_t * node, rcutils_allocator_t * allocator, const char * service_name,
  bool no_mangle, rmw_service_endpoint_info_array_t * servers_info)
{
  return ::service_endpoints_info(node, allocator, service_name, no_mangle, false, servers_info);
}
#endif
}  // extern "C"
