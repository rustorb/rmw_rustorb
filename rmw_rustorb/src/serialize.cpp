// rmw_serialize, rmw_deserialize and rmw_get_serialized_message_size.

#include "rmw/error_handling.h"
#include "rmw/rmw.h"
#include "rmw/serialized_message.h"

#include "common.hpp"
#include "typesupport.hpp"

namespace rmw_rustorb
{

uint8_t * reserve_serialized(void * context, size_t len)
{
  auto message = static_cast<rmw_serialized_message_t *>(context);
  if (message->buffer_capacity < len) {
    if (rmw_serialized_message_resize(message, len) != RMW_RET_OK) {
      return nullptr;
    }
  }
  message->buffer_length = len;
  return message->buffer;
}

}  // namespace rmw_rustorb

extern "C"
{
rmw_ret_t
rmw_serialize(
  const void * ros_message,
  const rosidl_message_type_support_t * type_support,
  rmw_serialized_message_t * serialized_message)
{
  if (!ros_message || !serialized_message) {
    RMW_SET_ERROR_MSG("argument is null");
    return RMW_RET_INVALID_ARGUMENT;
  }
  const rrmw_type * type = rmw_rustorb::message_type(type_support);
  if (!type) {
    return RMW_RET_ERROR;
  }
  if (!rrmw_serialize(
      type, ros_message, serialized_message, rmw_rustorb::reserve_serialized)) {
    // A failed resize has set its own error.
    if (!rmw_error_is_set()) {
      RMW_SET_ERROR_MSG(rrmw_last_error());
    }
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

rmw_ret_t
rmw_deserialize(
  const rmw_serialized_message_t * serialized_message,
  const rosidl_message_type_support_t * type_support,
  void * ros_message)
{
  if (!ros_message || !serialized_message) {
    RMW_SET_ERROR_MSG("argument is null");
    return RMW_RET_INVALID_ARGUMENT;
  }
  const rrmw_type * type = rmw_rustorb::message_type(type_support);
  if (!type) {
    return RMW_RET_ERROR;
  }
  if (!rrmw_deserialize(
      type, serialized_message->buffer, serialized_message->buffer_length, ros_message))
  {
    RMW_SET_ERROR_MSG(rrmw_last_error());
    return RMW_RET_ERROR;
  }
  return RMW_RET_OK;
}

rmw_ret_t
rmw_get_serialized_message_size(
  const rosidl_message_type_support_t * /*type_support*/,
  const rosidl_runtime_c__Sequence__bound * /*message_bounds*/,
  size_t * /*size*/)
{
  RMW_SET_ERROR_MSG("rmw_get_serialized_message_size is not supported");
  return RMW_RET_UNSUPPORTED;
}
}  // extern "C"
