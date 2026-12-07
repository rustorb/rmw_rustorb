// The message types of type support handles.
#ifndef RMW_RUSTORB__TYPESUPPORT_HPP_
#define RMW_RUSTORB__TYPESUPPORT_HPP_

#include "rosidl_runtime_c/message_type_support_struct.h"

#include "core.h"

namespace rmw_rustorb
{

/// The type of the messages of `type_support`, which must offer the
/// introspection of C or of C++. Made on the first call and kept as long
/// as the library. NULL, with the rmw error set, when it cannot be.
const rrmw_type * message_type(const rosidl_message_type_support_t * type_support);

}  // namespace rmw_rustorb

#endif  // RMW_RUSTORB__TYPESUPPORT_HPP_
