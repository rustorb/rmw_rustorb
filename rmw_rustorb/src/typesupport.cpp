// From the introspection type supports to the type descriptions of the
// core. The two (C and C++) say the same things in structs of the same
// shape; what differs is how strings are held, and what resizing a
// sequence returns.

#include "typesupport.hpp"

#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "rcutils/error_handling.h"
#include "rmw/error_handling.h"
#include "rosidl_runtime_c/string.h"
#include "rosidl_runtime_c/type_hash.h"
#include "rosidl_runtime_c/string_functions.h"
#include "rosidl_runtime_c/u16string.h"
#include "rosidl_runtime_c/u16string_functions.h"
#include "rosidl_typesupport_introspection_c/field_types.h"
#include "rosidl_typesupport_introspection_c/identifier.h"
#include "rosidl_typesupport_introspection_c/message_introspection.h"
#include "rosidl_typesupport_introspection_cpp/identifier.hpp"
#include "rosidl_typesupport_introspection_cpp/message_introspection.hpp"

namespace rmw_rustorb
{
namespace
{

// ---- Strings ----

void c_str_get(const void * s, const uint8_t ** data, size_t * len)
{
  auto str = static_cast<const rosidl_runtime_c__String *>(s);
  *data = reinterpret_cast<const uint8_t *>(str->data);
  *len = str->data ? str->size : 0;
}

bool c_str_set(void * s, const uint8_t * data, size_t len)
{
  return rosidl_runtime_c__String__assignn(
    static_cast<rosidl_runtime_c__String *>(s), reinterpret_cast<const char *>(data), len);
}

void c_wstr_get(const void * s, const uint16_t ** data, size_t * len)
{
  auto str = static_cast<const rosidl_runtime_c__U16String *>(s);
  *data = str->data;
  *len = str->data ? str->size : 0;
}

bool c_wstr_set(void * s, const uint16_t * data, size_t len)
{
  return rosidl_runtime_c__U16String__assignn(
    static_cast<rosidl_runtime_c__U16String *>(s), data, len);
}

void cpp_str_get(const void * s, const uint8_t ** data, size_t * len)
{
  auto str = static_cast<const std::string *>(s);
  *data = reinterpret_cast<const uint8_t *>(str->data());
  *len = str->size();
}

bool cpp_str_set(void * s, const uint8_t * data, size_t len)
{
  try {
    static_cast<std::string *>(s)->assign(reinterpret_cast<const char *>(data), len);
    return true;
  } catch (...) {
    return false;
  }
}

void cpp_wstr_get(const void * s, const uint16_t ** data, size_t * len)
{
  auto str = static_cast<const std::u16string *>(s);
  *data = reinterpret_cast<const uint16_t *>(str->data());
  *len = str->size();
}

bool cpp_wstr_set(void * s, const uint16_t * data, size_t len)
{
  try {
    static_cast<std::u16string *>(s)->assign(reinterpret_cast<const char16_t *>(data), len);
    return true;
  } catch (...) {
    return false;
  }
}

const rrmw_string_ops c_strings = {
  sizeof(rosidl_runtime_c__String), sizeof(rosidl_runtime_c__U16String),
  c_str_get, c_str_set, c_wstr_get, c_wstr_set,
};

const rrmw_string_ops cpp_strings = {
  sizeof(std::string), sizeof(std::u16string),
  cpp_str_get, cpp_str_set, cpp_wstr_get, cpp_wstr_set,
};

// ---- Descriptions ----

// What a description points to while the core reads it.
struct Storage
{
  std::deque<rrmw_type_desc> types;
  std::deque<std::vector<rrmw_member_desc>> members;
};

// Members is the MessageMembers of C or of C++.
template<typename Members>
const rrmw_type_desc * describe(
  const Members * from, const char * identifier, bool cpp, Storage & storage, int depth = 0)
{
  if (!from || depth > 64) {
    return nullptr;
  }
  auto & members = storage.members.emplace_back();
  members.reserve(from->member_count_);
  for (uint32_t i = 0; i < from->member_count_; ++i) {
    const auto & m = from->members_[i];
    rrmw_member_desc d{};
    d.name = m.name_;
    d.kind = m.type_id_;
    d.container = !m.is_array_ ? RRMW_SINGLE :
      !m.is_upper_bound_ && m.array_size_ != 0 ? RRMW_ARRAY :
      m.is_upper_bound_ ? RRMW_BOUNDED_SEQUENCE : RRMW_SEQUENCE;
    d.array_size = m.array_size_;
    d.string_bound = m.string_upper_bound_;
    d.offset = m.offset_;
    if (m.type_id_ == rosidl_typesupport_introspection_c__ROS_TYPE_MESSAGE) {
      // The type support of a member is the introspection one of the
      // same language; asked for by name all the same.
      const rosidl_message_type_support_t * ts = m.members_;
      if (ts && ts->func) {
        ts = ts->func(ts, identifier);
      }
      if (!ts) {
        rcutils_reset_error();
        return nullptr;
      }
      d.nested = describe(
        static_cast<const Members *>(ts->data), identifier, cpp, storage, depth + 1);
      if (!d.nested) {
        return nullptr;
      }
    }
    d.size = m.size_function;
    d.get_const = m.get_const_function;
    d.get = m.get_function;
    d.fetch = m.fetch_function;
    d.assign = m.assign_function;
    d.resize = reinterpret_cast<const void *>(m.resize_function);
    members.push_back(d);
  }
  auto & type = storage.types.emplace_back();
  type.message_namespace = from->message_namespace_;
  type.name = from->message_name_;
  type.cpp = cpp;
  type.size_of = from->size_of_;
  type.member_count = from->member_count_;
  type.members = members.data();
  type.ops = cpp ? &cpp_strings : &c_strings;
  return &type;
}

// The introspection handle of `type_support` for `identifier`, or NULL
// (without an error left set).
const rosidl_message_type_support_t * introspection(
  const rosidl_message_type_support_t * type_support, const char * identifier)
{
  const rosidl_message_type_support_t * ts =
    get_message_typesupport_handle(type_support, identifier);
  if (!ts) {
    rcutils_reset_error();
  }
  return ts;
}

std::mutex types_mutex;
// By the members the introspection handle points to: one per type and
// language, for the life of the process.
std::unordered_map<const void *, const rrmw_type *> types;

}  // namespace

const rrmw_type * message_type(const rosidl_message_type_support_t * type_support)
{
  if (!type_support) {
    RMW_SET_ERROR_MSG("type support is null");
    return nullptr;
  }
  bool cpp = false;
  const rosidl_message_type_support_t * ts =
    introspection(type_support, rosidl_typesupport_introspection_c__identifier);
  if (!ts) {
    cpp = true;
    ts = introspection(
      type_support, rosidl_typesupport_introspection_cpp::typesupport_identifier);
  }
  if (!ts || !ts->data) {
    RMW_SET_ERROR_MSG(
      "type support offers neither rosidl_typesupport_introspection_c "
      "nor rosidl_typesupport_introspection_cpp");
    return nullptr;
  }

  std::lock_guard<std::mutex> lock(types_mutex);
  auto found = types.find(ts->data);
  if (found != types.end()) {
    return found->second;
  }
  try {
    Storage storage;
    const rrmw_type_desc * desc = cpp ?
      describe(
      static_cast<const rosidl_typesupport_introspection_cpp::MessageMembers *>(ts->data),
      rosidl_typesupport_introspection_cpp::typesupport_identifier, true, storage) :
      describe(
      static_cast<const rosidl_typesupport_introspection_c__MessageMembers *>(ts->data),
      rosidl_typesupport_introspection_c__identifier, false, storage);
    if (!desc) {
      RMW_SET_ERROR_MSG("a member of the type has no introspection type support");
      return nullptr;
    }
    // The hash of the type, which goes with its publishers and
    // subscriptions on the network.
    rrmw_type_desc top = *desc;
    const rosidl_type_hash_t * hash =
      type_support->get_type_hash_func ? type_support->get_type_hash_func(type_support) :
      nullptr;
    if (hash && hash->version != 0) {
      top.hash_version = hash->version;
      std::memcpy(top.hash, hash->value, sizeof(top.hash));
    }
    desc = &top;
    const rrmw_type * type = rrmw_type_new(desc);
    if (!type) {
      RMW_SET_ERROR_MSG(rrmw_last_error());
      return nullptr;
    }
    types.emplace(ts->data, type);
    return type;
  } catch (const std::exception & e) {
    RMW_SET_ERROR_MSG(e.what());
    return nullptr;
  }
}

}  // namespace rmw_rustorb
