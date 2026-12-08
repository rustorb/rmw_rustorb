// Publishers.

#include <new>
#include <string>

#include "rmw/allocators.h"
#include "rmw/serialized_message.h"

#include "common.hpp"
#include "typesupport.hpp"

namespace
{

rmw_rustorb::Publisher * data_of(const rmw_publisher_t * publisher)
{
  return static_cast<rmw_rustorb::Publisher *>(publisher->data);
}

}  // namespace

extern "C"
{
rmw_publisher_t *
rmw_create_publisher(
  const rmw_node_t * node,
  const rosidl_message_type_support_t * type_support,
  const char * topic_name,
  const rmw_qos_profile_t * qos_profile,
  const rmw_publisher_options_t * publisher_options)
{
  RRMW_CHECK_NULL(node, nullptr);
  RRMW_CHECK_OURS(node, nullptr);
  RRMW_CHECK_NULL(type_support, nullptr);
  RRMW_CHECK_NULL(topic_name, nullptr);
  RRMW_CHECK_NULL(qos_profile, nullptr);
  RRMW_CHECK_NULL(publisher_options, nullptr);
  if (!rmw_rustorb::valid_topic_name(topic_name, qos_profile->avoid_ros_namespace_conventions)) {
    return nullptr;
  }
  if (publisher_options->require_unique_network_flow_endpoints ==
    RMW_UNIQUE_NETWORK_FLOW_ENDPOINTS_STRICTLY_REQUIRED)
  {
    RMW_SET_ERROR_MSG("unique network flow endpoints are not supported");
    return nullptr;
  }
  rrmw_qos qos;
  rmw_qos_profile_t actual;
  if (!rmw_rustorb::decide_qos(*qos_profile, true, qos, actual)) {
    return nullptr;
  }
  const rrmw_type * type = rmw_rustorb::message_type(type_support);
  if (!type) {
    return nullptr;
  }

  auto data = new (std::nothrow) rmw_rustorb::Publisher();
  rmw_publisher_t * publisher = rmw_publisher_allocate();
  char * name_copy = rmw_rustorb::copy_string(topic_name);
  if (data && publisher && name_copy) {
    std::string dds_topic =
      rmw_rustorb::dds_topic_name(topic_name, qos_profile->avoid_ros_namespace_conventions);
    data->core = rrmw_publisher_new(
      static_cast<rmw_rustorb::Node *>(node->data)->core, type, dds_topic.c_str(), &qos);
    if (!data->core) {
      RMW_SET_ERROR_MSG(rrmw_last_error());
    }
  } else {
    RMW_SET_ERROR_MSG("no memory for the publisher");
  }
  if (!data || !data->core) {
    delete data;
    rmw_free(name_copy);
    if (publisher) {
      rmw_publisher_free(publisher);
    }
    return nullptr;
  }
  data->qos = actual;
  publisher->implementation_identifier = rrmw_identifier();
  publisher->data = data;
  publisher->topic_name = name_copy;
  publisher->options = *publisher_options;
  publisher->can_loan_messages = rrmw_publisher_can_loan(data->core);
  return publisher;
}

rmw_ret_t
rmw_destroy_publisher(rmw_node_t * node, rmw_publisher_t * publisher)
{
  RRMW_CHECK_NULL(node, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(node, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  auto data = data_of(publisher);
  rrmw_publisher_free(data->core);
  delete data;
  rmw_free(const_cast<char *>(publisher->topic_name));
  rmw_publisher_free(publisher);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_publish(
  const rmw_publisher_t * publisher,
  const void * ros_message,
  rmw_publisher_allocation_t * /*allocation*/)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(ros_message, RMW_RET_INVALID_ARGUMENT);
  if (!rrmw_publish(data_of(publisher)->core, ros_message)) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

rmw_ret_t
rmw_publish_serialized_message(
  const rmw_publisher_t * publisher,
  const rmw_serialized_message_t * serialized_message,
  rmw_publisher_allocation_t * /*allocation*/)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(serialized_message, RMW_RET_INVALID_ARGUMENT);
  if (!rrmw_publish_serialized(
      data_of(publisher)->core, serialized_message->buffer, serialized_message->buffer_length))
  {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

rmw_ret_t
rmw_publisher_count_matched_subscriptions(
  const rmw_publisher_t * publisher,
  size_t * subscription_count)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(subscription_count, RMW_RET_INVALID_ARGUMENT);
  *subscription_count = rrmw_publisher_matched(data_of(publisher)->core);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_publisher_get_actual_qos(const rmw_publisher_t * publisher, rmw_qos_profile_t * qos)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(qos, RMW_RET_INVALID_ARGUMENT);
  *qos = data_of(publisher)->qos;
  return RMW_RET_OK;
}

rmw_ret_t
rmw_publisher_assert_liveliness(const rmw_publisher_t * publisher)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  if (!rrmw_publisher_assert_liveliness(data_of(publisher)->core)) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

rmw_ret_t
rmw_publisher_wait_for_all_acked(const rmw_publisher_t * publisher, rmw_time_t wait_timeout)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  // RMW_DURATION_INFINITE and anything as long: without end.
  uint64_t timeout = wait_timeout.sec >= 9223372036u ?
    RRMW_INFINITE : wait_timeout.sec * 1000000000u + wait_timeout.nsec;
  switch (rrmw_publisher_wait_for_all_acked(data_of(publisher)->core, timeout)) {
    case 1:
      return RMW_RET_OK;
    case 0:
      return RMW_RET_TIMEOUT;
    default:
      RMW_SET_ERROR_MSG(rrmw_last_error());
      return RMW_RET_ERROR;
  }
}

rmw_ret_t
rmw_get_gid_for_publisher(const rmw_publisher_t * publisher, rmw_gid_t * gid)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(gid, RMW_RET_INVALID_ARGUMENT);
  gid->implementation_identifier = rrmw_identifier();
  std::memset(gid->data, 0, sizeof(gid->data));
  rrmw_publisher_gid(data_of(publisher)->core, gid->data);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_compare_gids_equal(const rmw_gid_t * gid1, const rmw_gid_t * gid2, bool * result)
{
  RRMW_CHECK_NULL(gid1, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(gid2, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(gid1, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_OURS(gid2, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(result, RMW_RET_INVALID_ARGUMENT);
  *result = std::memcmp(gid1->data, gid2->data, sizeof(gid1->data)) == 0;
  return RMW_RET_OK;
}

// Messages are lent when the type is of a fixed size and a message in
// memory is its CDR (can_loan_messages): in shared memory where the
// subscriptions of this host read them in place, else on the heap.

#define RRMW_CHECK_LOANS(entity, can) \
  if (!can(data_of(entity)->core)) { \
    RMW_SET_ERROR_MSG("messages of this type are not loaned"); \
    return RMW_RET_UNSUPPORTED; \
  }

rmw_ret_t
rmw_borrow_loaned_message(
  const rmw_publisher_t * publisher,
  const rosidl_message_type_support_t * type_support,
  void ** ros_message)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_LOANS(publisher, rrmw_publisher_can_loan);
  RRMW_CHECK_NULL(type_support, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(ros_message, RMW_RET_INVALID_ARGUMENT);
  if (*ros_message) {
    RMW_SET_ERROR_MSG("*ros_message is not null");
    return RMW_RET_INVALID_ARGUMENT;
  }
  *ros_message = rrmw_publisher_borrow(data_of(publisher)->core);
  if (!*ros_message) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

rmw_ret_t
rmw_return_loaned_message_from_publisher(
  const rmw_publisher_t * publisher, void * loaned_message)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_LOANS(publisher, rrmw_publisher_can_loan);
  RRMW_CHECK_NULL(loaned_message, RMW_RET_INVALID_ARGUMENT);
  if (!rrmw_publisher_return_loan(data_of(publisher)->core, loaned_message)) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

rmw_ret_t
rmw_publish_loaned_message(
  const rmw_publisher_t * publisher,
  void * ros_message,
  rmw_publisher_allocation_t * /*allocation*/)
{
  RRMW_CHECK_NULL(publisher, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(publisher, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_LOANS(publisher, rrmw_publisher_can_loan);
  RRMW_CHECK_NULL(ros_message, RMW_RET_INVALID_ARGUMENT);
  if (!rrmw_publish_loaned(data_of(publisher)->core, ros_message)) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

// Not done: allocations.

rmw_ret_t
rmw_init_publisher_allocation(
  const rosidl_message_type_support_t * /*type_support*/,
  const rosidl_runtime_c__Sequence__bound * /*message_bounds*/,
  rmw_publisher_allocation_t * /*allocation*/)
{
  RMW_SET_ERROR_MSG("rmw_init_publisher_allocation is not supported");
  return RMW_RET_UNSUPPORTED;
}

rmw_ret_t
rmw_fini_publisher_allocation(rmw_publisher_allocation_t * /*allocation*/)
{
  RMW_SET_ERROR_MSG("rmw_fini_publisher_allocation is not supported");
  return RMW_RET_UNSUPPORTED;
}
}  // extern "C"
