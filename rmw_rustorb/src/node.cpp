// Nodes: rmw_create_node, rmw_destroy_node,
// rmw_node_get_graph_guard_condition.

#include <new>

#include "rmw/allocators.h"
#include "rmw/validate_namespace.h"
#include "rmw/validate_node_name.h"

#include "common.hpp"

extern "C"
{
rmw_node_t *
rmw_create_node(rmw_context_t * context, const char * name, const char * namespace_)
{
  RRMW_CHECK_NULL(context, nullptr);
  RRMW_CHECK_OURS(context, nullptr);
  if (!context->impl) {
    RMW_SET_ERROR_MSG("expected initialized context");
    return nullptr;
  }
  if (context->impl->is_shutdown) {
    RMW_SET_ERROR_MSG("context has been shutdown");
    return nullptr;
  }
  RRMW_CHECK_NULL(name, nullptr);
  RRMW_CHECK_NULL(namespace_, nullptr);
  int result = RMW_NODE_NAME_VALID;
  if (rmw_validate_node_name(name, &result, nullptr) != RMW_RET_OK) {
    return nullptr;
  }
  if (result != RMW_NODE_NAME_VALID) {
    RMW_SET_ERROR_MSG_WITH_FORMAT_STRING(
      "node name '%s' is not valid: %s", name, rmw_node_name_validation_result_string(result));
    return nullptr;
  }
  result = RMW_NAMESPACE_VALID;
  if (rmw_validate_namespace(namespace_, &result, nullptr) != RMW_RET_OK) {
    return nullptr;
  }
  if (result != RMW_NAMESPACE_VALID) {
    RMW_SET_ERROR_MSG_WITH_FORMAT_STRING(
      "namespace '%s' is not valid: %s", namespace_,
      rmw_namespace_validation_result_string(result));
    return nullptr;
  }

  auto data = new (std::nothrow) rmw_rustorb::Node();
  rmw_node_t * node = rmw_node_allocate();
  char * name_copy = rmw_rustorb::copy_string(name);
  char * namespace_copy = rmw_rustorb::copy_string(namespace_);
  if (data && node && name_copy && namespace_copy) {
    data->core = rrmw_node_new(context->impl->core, name, namespace_);
    if (!data->core) {
      RMW_SET_ERROR_MSG(rrmw_last_error());
    }
  } else {
    RMW_SET_ERROR_MSG("no memory for the node");
  }
  if (!data || !data->core) {
    delete data;
    rmw_free(name_copy);
    rmw_free(namespace_copy);
    if (node) {
      rmw_node_free(node);
    }
    return nullptr;
  }
  data->graph_guard.implementation_identifier = rrmw_identifier();
  data->graph_guard.data =
    const_cast<rrmw_guard *>(rrmw_context_graph_guard(context->impl->core));
  data->graph_guard.context = context;
  node->implementation_identifier = rrmw_identifier();
  node->data = data;
  node->name = name_copy;
  node->namespace_ = namespace_copy;
  node->context = context;
  return node;
}

rmw_ret_t
rmw_destroy_node(rmw_node_t * node)
{
  RRMW_CHECK_NULL(node, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(node, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  auto data = static_cast<rmw_rustorb::Node *>(node->data);
  rrmw_node_free(data->core);
  delete data;
  rmw_free(const_cast<char *>(node->name));
  rmw_free(const_cast<char *>(node->namespace_));
  rmw_node_free(node);
  return RMW_RET_OK;
}

const rmw_guard_condition_t *
rmw_node_get_graph_guard_condition(const rmw_node_t * node)
{
  RRMW_CHECK_NULL(node, nullptr);
  RRMW_CHECK_OURS(node, nullptr);
  return &static_cast<rmw_rustorb::Node *>(node->data)->graph_guard;
}
}  // extern "C"
