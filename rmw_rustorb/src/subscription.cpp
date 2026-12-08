// Subscriptions.

#include <new>
#include <string>

#include "rmw/allocators.h"
#include "rmw/message_sequence.h"
#include "rmw/serialized_message.h"

#include "common.hpp"
#include "typesupport.hpp"

namespace
{

rmw_rustorb::Subscription * data_of(const rmw_subscription_t * subscription)
{
  return static_cast<rmw_rustorb::Subscription *>(subscription->data);
}

void fill(rmw_message_info_t * to, const rrmw_message_info & from)
{
  *to = rmw_get_zero_initialized_message_info();
  to->source_timestamp = from.source_timestamp;
  to->received_timestamp = from.received_timestamp;
  to->publication_sequence_number = from.sequence_number;
  to->reception_sequence_number = RMW_MESSAGE_INFO_SEQUENCE_NUMBER_UNSUPPORTED;
  to->publisher_gid.implementation_identifier = rrmw_identifier();
  std::memcpy(to->publisher_gid.data, from.publisher_gid, sizeof(from.publisher_gid));
  to->from_intra_process = false;
}

rmw_ret_t take(
  const rmw_subscription_t * subscription, void * ros_message, bool * taken,
  rmw_message_info_t * message_info)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(ros_message, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(taken, RMW_RET_INVALID_ARGUMENT);
  *taken = false;
  rrmw_message_info info;
  switch (rrmw_take(data_of(subscription)->core, ros_message, &info)) {
    case 1:
      *taken = true;
      if (message_info) {
        fill(message_info, info);
      }
      return RMW_RET_OK;
    case 0:
      return RMW_RET_OK;
    default:
      RMW_SET_ERROR_MSG(rrmw_last_error());
      return RMW_RET_ERROR;
  }
}

rmw_ret_t take_serialized(
  const rmw_subscription_t * subscription, rmw_serialized_message_t * serialized_message,
  bool * taken, rmw_message_info_t * message_info)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(serialized_message, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(taken, RMW_RET_INVALID_ARGUMENT);
  *taken = false;
  rrmw_message_info info;
  switch (rrmw_take_serialized(
      data_of(subscription)->core, serialized_message, rmw_rustorb::reserve_serialized, &info))
  {
    case 1:
      *taken = true;
      if (message_info) {
        fill(message_info, info);
      }
      return RMW_RET_OK;
    case 0:
      return RMW_RET_OK;
    default:
      if (!rmw_error_is_set()) {
        RMW_SET_ERROR_MSG(rrmw_last_error());
      }
      return RMW_RET_ERROR;
  }
}

}  // namespace

extern "C"
{
rmw_subscription_t *
rmw_create_subscription(
  const rmw_node_t * node,
  const rosidl_message_type_support_t * type_support,
  const char * topic_name,
  const rmw_qos_profile_t * qos_policies,
  const rmw_subscription_options_t * subscription_options)
{
  RRMW_CHECK_NULL(node, nullptr);
  RRMW_CHECK_OURS(node, nullptr);
  RRMW_CHECK_NULL(type_support, nullptr);
  RRMW_CHECK_NULL(topic_name, nullptr);
  RRMW_CHECK_NULL(qos_policies, nullptr);
  RRMW_CHECK_NULL(subscription_options, nullptr);
  if (!rmw_rustorb::valid_topic_name(
      topic_name, qos_policies->avoid_ros_namespace_conventions))
  {
    return nullptr;
  }
  if (subscription_options->require_unique_network_flow_endpoints ==
    RMW_UNIQUE_NETWORK_FLOW_ENDPOINTS_STRICTLY_REQUIRED)
  {
    RMW_SET_ERROR_MSG("unique network flow endpoints are not supported");
    return nullptr;
  }
  rrmw_qos qos;
  rmw_qos_profile_t actual;
  if (!rmw_rustorb::decide_qos(*qos_policies, false, qos, actual)) {
    return nullptr;
  }
  const rrmw_type * type = rmw_rustorb::message_type(type_support);
  if (!type) {
    return nullptr;
  }

  auto data = new (std::nothrow) rmw_rustorb::Subscription();
  rmw_subscription_t * subscription = rmw_subscription_allocate();
  char * name_copy = rmw_rustorb::copy_string(topic_name);
  if (data && subscription && name_copy) {
    std::string dds_topic =
      rmw_rustorb::dds_topic_name(topic_name, qos_policies->avoid_ros_namespace_conventions);
    data->core = rrmw_subscription_new(
      static_cast<rmw_rustorb::Node *>(node->data)->core, type, dds_topic.c_str(), &qos,
      subscription_options->ignore_local_publications);
    if (!data->core) {
      RMW_SET_ERROR_MSG(rrmw_last_error());
    }
  } else {
    RMW_SET_ERROR_MSG("no memory for the subscription");
  }
  if (!data || !data->core) {
    delete data;
    rmw_free(name_copy);
    if (subscription) {
      rmw_subscription_free(subscription);
    }
    return nullptr;
  }
  // The content filter asked for with the subscription, before anything
  // else is done with it.
  const rmw_subscription_content_filter_options_t * filter =
    subscription_options->content_filter_options;
  bool filtered = filter && filter->filter_expression && filter->filter_expression[0];
  if (filtered && !rrmw_subscription_set_filter(
      data->core, filter->filter_expression, filter->expression_parameters.data,
      filter->expression_parameters.size))
  {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    rrmw_subscription_free(data->core);
    delete data;
    rmw_free(name_copy);
    rmw_subscription_free(subscription);
    return nullptr;
  }
  data->qos = actual;
  subscription->implementation_identifier = rrmw_identifier();
  subscription->data = data;
  subscription->topic_name = name_copy;
  subscription->options = *subscription_options;
  // Not kept: it is the caller's, and the filter is asked of the
  // subscription (rmw_subscription_get_content_filter).
  subscription->options.content_filter_options = nullptr;
  subscription->can_loan_messages = rrmw_subscription_can_loan(data->core);
  subscription->is_cft_enabled = filtered;
  return subscription;
}

rmw_ret_t
rmw_destroy_subscription(rmw_node_t * node, rmw_subscription_t * subscription)
{
  RRMW_CHECK_NULL(node, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(node, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  auto data = data_of(subscription);
  rrmw_subscription_free(data->core);
  delete data;
  rmw_free(const_cast<char *>(subscription->topic_name));
  rmw_subscription_free(subscription);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_subscription_count_matched_publishers(
  const rmw_subscription_t * subscription,
  size_t * publisher_count)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(publisher_count, RMW_RET_INVALID_ARGUMENT);
  *publisher_count = rrmw_subscription_matched(data_of(subscription)->core);
  return RMW_RET_OK;
}

rmw_ret_t
rmw_subscription_get_actual_qos(
  const rmw_subscription_t * subscription, rmw_qos_profile_t * qos)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(qos, RMW_RET_INVALID_ARGUMENT);
  *qos = data_of(subscription)->qos;
  return RMW_RET_OK;
}

rmw_ret_t
rmw_take(
  const rmw_subscription_t * subscription,
  void * ros_message,
  bool * taken,
  rmw_subscription_allocation_t * /*allocation*/)
{
  return take(subscription, ros_message, taken, nullptr);
}

rmw_ret_t
rmw_take_with_info(
  const rmw_subscription_t * subscription,
  void * ros_message,
  bool * taken,
  rmw_message_info_t * message_info,
  rmw_subscription_allocation_t * /*allocation*/)
{
  RRMW_CHECK_NULL(message_info, RMW_RET_INVALID_ARGUMENT);
  return take(subscription, ros_message, taken, message_info);
}

rmw_ret_t
rmw_take_sequence(
  const rmw_subscription_t * subscription,
  size_t count,
  rmw_message_sequence_t * message_sequence,
  rmw_message_info_sequence_t * message_info_sequence,
  size_t * taken,
  rmw_subscription_allocation_t * /*allocation*/)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(message_sequence, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(message_info_sequence, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(taken, RMW_RET_INVALID_ARGUMENT);
  if (count == 0) {
    RMW_SET_ERROR_MSG("count is 0");
    return RMW_RET_INVALID_ARGUMENT;
  }
  if (count > message_sequence->capacity || count > message_info_sequence->capacity) {
    RMW_SET_ERROR_MSG("the sequences have not room for count messages");
    return RMW_RET_INVALID_ARGUMENT;
  }
  *taken = 0;
  rmw_ret_t ret = RMW_RET_OK;
  while (*taken < count) {
    bool one = false;
    ret = take(
      subscription, message_sequence->data[*taken], &one,
      &message_info_sequence->data[*taken]);
    if (ret != RMW_RET_OK || !one) {
      break;
    }
    ++*taken;
  }
  message_sequence->size = *taken;
  message_info_sequence->size = *taken;
  return ret;
}

rmw_ret_t
rmw_take_serialized_message(
  const rmw_subscription_t * subscription,
  rmw_serialized_message_t * serialized_message,
  bool * taken,
  rmw_subscription_allocation_t * /*allocation*/)
{
  return take_serialized(subscription, serialized_message, taken, nullptr);
}

rmw_ret_t
rmw_take_serialized_message_with_info(
  const rmw_subscription_t * subscription,
  rmw_serialized_message_t * serialized_message,
  bool * taken,
  rmw_message_info_t * message_info,
  rmw_subscription_allocation_t * /*allocation*/)
{
  RRMW_CHECK_NULL(message_info, RMW_RET_INVALID_ARGUMENT);
  return take_serialized(subscription, serialized_message, taken, message_info);
}

rmw_ret_t
rmw_subscription_set_on_new_message_callback(
  rmw_subscription_t * subscription,
  rmw_event_callback_t callback,
  const void * user_data)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  rrmw_subscription_set_callback(data_of(subscription)->core, callback, user_data);
  return RMW_RET_OK;
}

// The content filter: an expression as of a DDS content filtered topic
// on the fields of the message, which the subscription applies to what
// it receives. It can be set, changed and removed at any time.

rmw_ret_t
rmw_subscription_set_content_filter(
  rmw_subscription_t * subscription,
  const rmw_subscription_content_filter_options_t * options)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(options, RMW_RET_INVALID_ARGUMENT);
  bool filtered = options->filter_expression && options->filter_expression[0];
  if (!rrmw_subscription_set_filter(
      data_of(subscription)->core, options->filter_expression,
      options->expression_parameters.data, options->expression_parameters.size))
  {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  subscription->is_cft_enabled = filtered;
  return RMW_RET_OK;
}

namespace
{
struct FilterCopy
{
  rcutils_allocator_t * allocator;
  rmw_subscription_content_filter_options_t * options;
  rmw_ret_t ret;
};

void copy_filter(
  void * context, const char * expression, const char * const * parameters, size_t count)
{
  auto copy = static_cast<FilterCopy *>(context);
  *copy->options = rmw_get_zero_initialized_content_filter_options();
  copy->ret = rmw_subscription_content_filter_options_init(
    expression, count, const_cast<const char **>(parameters), copy->allocator, copy->options);
}
}  // namespace

rmw_ret_t
rmw_subscription_get_content_filter(
  const rmw_subscription_t * subscription,
  rcutils_allocator_t * allocator,
  rmw_subscription_content_filter_options_t * options)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  RRMW_CHECK_NULL(allocator, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_NULL(options, RMW_RET_INVALID_ARGUMENT);
  FilterCopy copy{allocator, options, RMW_RET_OK};
  switch (rrmw_subscription_filter(data_of(subscription)->core, copy_filter, &copy)) {
    case 1:
      return copy.ret;
    case 0:
      RMW_SET_ERROR_MSG("the subscription has no content filter");
      return RMW_RET_ERROR;
    default:
      RMW_SET_ERROR_MSG(rrmw_last_error());
      return RMW_RET_ERROR;
  }
}

// Messages are lent when the type is of a fixed size and a message in
// memory is its CDR (can_loan_messages): a message that is in the shared
// memory of its publisher is read there, any other is the
// subscription's own until it is returned.

namespace
{
rmw_ret_t take_loaned(
  const rmw_subscription_t * subscription, void ** loaned_message, bool * taken,
  rmw_message_info_t * message_info, bool with_info)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  if (!rrmw_subscription_can_loan(data_of(subscription)->core)) {
    RMW_SET_ERROR_MSG("messages of this type are not loaned");
    return RMW_RET_UNSUPPORTED;
  }
  RRMW_CHECK_NULL(loaned_message, RMW_RET_INVALID_ARGUMENT);
  if (*loaned_message) {
    RMW_SET_ERROR_MSG("*loaned_message is not null");
    return RMW_RET_INVALID_ARGUMENT;
  }
  RRMW_CHECK_NULL(taken, RMW_RET_INVALID_ARGUMENT);
  if (with_info) {
    RRMW_CHECK_NULL(message_info, RMW_RET_INVALID_ARGUMENT);
  }
  *taken = false;
  rrmw_message_info info;
  switch (rrmw_take_loaned(data_of(subscription)->core, loaned_message, &info)) {
    case 1:
      *taken = true;
      if (message_info) {
        fill(message_info, info);
      }
      return RMW_RET_OK;
    case 0:
      return RMW_RET_OK;
    default:
      RMW_SET_ERROR_MSG(rrmw_last_error());
      return RMW_RET_ERROR;
  }
}
}  // namespace

rmw_ret_t
rmw_take_loaned_message(
  const rmw_subscription_t * subscription,
  void ** loaned_message,
  bool * taken,
  rmw_subscription_allocation_t * /*allocation*/)
{
  return take_loaned(subscription, loaned_message, taken, nullptr, false);
}

rmw_ret_t
rmw_take_loaned_message_with_info(
  const rmw_subscription_t * subscription,
  void ** loaned_message,
  bool * taken,
  rmw_message_info_t * message_info,
  rmw_subscription_allocation_t * /*allocation*/)
{
  return take_loaned(subscription, loaned_message, taken, message_info, true);
}

rmw_ret_t
rmw_return_loaned_message_from_subscription(
  const rmw_subscription_t * subscription, void * loaned_message)
{
  RRMW_CHECK_NULL(subscription, RMW_RET_INVALID_ARGUMENT);
  RRMW_CHECK_OURS(subscription, RMW_RET_INCORRECT_RMW_IMPLEMENTATION);
  if (!rrmw_subscription_can_loan(data_of(subscription)->core)) {
    RMW_SET_ERROR_MSG("messages of this type are not loaned");
    return RMW_RET_UNSUPPORTED;
  }
  RRMW_CHECK_NULL(loaned_message, RMW_RET_INVALID_ARGUMENT);
  if (!rrmw_subscription_return_loan(data_of(subscription)->core, loaned_message)) {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

// Not done: allocations.

rmw_ret_t
rmw_init_subscription_allocation(
  const rosidl_message_type_support_t * /*type_support*/,
  const rosidl_runtime_c__Sequence__bound * /*message_bounds*/,
  rmw_subscription_allocation_t * /*allocation*/)
{
  RMW_SET_ERROR_MSG("rmw_init_subscription_allocation is not supported");
  return RMW_RET_UNSUPPORTED;
}

rmw_ret_t
rmw_fini_subscription_allocation(rmw_subscription_allocation_t * /*allocation*/)
{
  RMW_SET_ERROR_MSG("rmw_fini_subscription_allocation is not supported");
  return RMW_RET_UNSUPPORTED;
}
}  // extern "C"
