// rmw_serialize and rmw_deserialize, with the messages of test_msgs in
// C++ and in C. Where rmw_fastrtps_cpp is installed, its rmw_serialize
// and rmw_deserialize are called too (through dlopen, as a black box):
// each must read what the other wrote.

#include <dlfcn.h>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "gtest/gtest.h"

#include "rcutils/allocator.h"
#include "rmw/error_handling.h"
#include "rmw/rmw.h"
#include "rmw/serialized_message.h"
#include "rosidl_runtime_c/message_type_support_struct.h"
#include "rosidl_typesupport_cpp/message_type_support.hpp"

#include "test_msgs/message_fixtures.hpp"
#include "test_msgs/msg/arrays.h"
#include "test_msgs/msg/basic_types.h"
#include "test_msgs/msg/bounded_plain_sequences.h"
#include "test_msgs/msg/bounded_sequences.h"
#include "test_msgs/msg/builtins.h"
#include "test_msgs/msg/constants.h"
#include "test_msgs/msg/defaults.h"
#include "test_msgs/msg/empty.h"
#include "test_msgs/msg/multi_nested.h"
#include "test_msgs/msg/nested.h"
#include "test_msgs/msg/strings.h"
#include "test_msgs/msg/unbounded_sequences.h"
#include "test_msgs/msg/w_strings.h"

namespace
{

using Bytes = std::vector<uint8_t>;
using Serialize = rmw_ret_t (*)(
  const void *, const rosidl_message_type_support_t *, rmw_serialized_message_t *);
using Deserialize = rmw_ret_t (*)(
  const rmw_serialized_message_t *, const rosidl_message_type_support_t *, void *);

// Another rmw implementation to compare with, when there is one.
struct Reference
{
  Serialize serialize = nullptr;
  Deserialize deserialize = nullptr;

  Reference()
  {
    // RTLD_DEEPBIND: its calls of rmw functions are to its own.
    void * lib = dlopen("librmw_fastrtps_cpp.so", RTLD_NOW | RTLD_LOCAL | RTLD_DEEPBIND);
    if (lib) {
      serialize = reinterpret_cast<Serialize>(dlsym(lib, "rmw_serialize"));
      deserialize = reinterpret_cast<Deserialize>(dlsym(lib, "rmw_deserialize"));
    }
  }

  explicit operator bool() const {return serialize && deserialize;}
};

const Reference & reference()
{
  static Reference r;
  return r;
}

::testing::AssertionResult to_bytes(
  Serialize serialize, const void * message, const rosidl_message_type_support_t * ts,
  Bytes & out)
{
  rmw_serialized_message_t sm = rmw_get_zero_initialized_serialized_message();
  rcutils_allocator_t allocator = rcutils_get_default_allocator();
  if (rmw_serialized_message_init(&sm, 0, &allocator) != RMW_RET_OK) {
    return ::testing::AssertionFailure() << "init";
  }
  rmw_ret_t ret = serialize(message, ts, &sm);
  if (ret != RMW_RET_OK) {
    std::string why = rmw_get_error_string().str;
    rmw_reset_error();
    (void)rmw_serialized_message_fini(&sm);
    return ::testing::AssertionFailure() << "serialize: " << why;
  }
  out.assign(sm.buffer, sm.buffer + sm.buffer_length);
  (void)rmw_serialized_message_fini(&sm);
  return ::testing::AssertionSuccess();
}

::testing::AssertionResult from_bytes(
  Deserialize deserialize, const Bytes & bytes, const rosidl_message_type_support_t * ts,
  void * message)
{
  rmw_serialized_message_t sm = rmw_get_zero_initialized_serialized_message();
  sm.buffer = const_cast<uint8_t *>(bytes.data());
  sm.buffer_length = bytes.size();
  sm.buffer_capacity = bytes.size();
  rmw_ret_t ret = deserialize(&sm, ts, message);
  if (ret != RMW_RET_OK) {
    std::string why = rmw_get_error_string().str;
    rmw_reset_error();
    return ::testing::AssertionFailure() << "deserialize: " << why;
  }
  return ::testing::AssertionSuccess();
}

std::string hex(const Bytes & bytes)
{
  static const char digits[] = "0123456789abcdef";
  std::string out;
  for (size_t i = 0; i < bytes.size(); ++i) {
    if (i != 0 && i % 4 == 0) {
      out += ' ';
    }
    out += digits[bytes[i] >> 4];
    out += digits[bytes[i] & 15];
  }
  return out;
}

::testing::AssertionResult same(const Bytes & bytes, const Bytes & expected)
{
  if (bytes == expected) {
    return ::testing::AssertionSuccess();
  }
  size_t at = 0;
  while (at < bytes.size() && at < expected.size() && bytes[at] == expected[at]) {
    ++at;
  }
  return ::testing::AssertionFailure() << "differ at octet " << at << "\n     got: " <<
         hex(bytes) << "\nexpected: " << hex(expected);
}

// Each message in C++: written, compared with the reference, read back;
// then read into the C message and written from it, which must give the
// same octets.
template<typename T, typename C>
void check(
  const std::vector<std::shared_ptr<T>> & messages,
  const rosidl_message_type_support_t * c_ts, C * (*c_create)(), void (* c_destroy)(C *))
{
  const rosidl_message_type_support_t * ts =
    rosidl_typesupport_cpp::get_message_type_support_handle<T>();
  ASSERT_FALSE(messages.empty());
  size_t index = 0;
  for (const auto & message : messages) {
    SCOPED_TRACE("message " + std::to_string(index++));
    Bytes bytes;
    ASSERT_TRUE(to_bytes(rmw_serialize, message.get(), ts, bytes));
    ASSERT_GE(bytes.size(), 4u);
    EXPECT_EQ(bytes.size() % 4, 0u);

    T back;
    ASSERT_TRUE(from_bytes(rmw_deserialize, bytes, ts, &back));
    EXPECT_EQ(back, *message);

    if (reference()) {
      // Their octets are not compared with ours: what they leave in the
      // padding, and after the end, is not set.
      Bytes expected;
      ASSERT_TRUE(to_bytes(reference().serialize, message.get(), ts, expected));
      T theirs;
      ASSERT_TRUE(from_bytes(reference().deserialize, bytes, ts, &theirs));
      EXPECT_EQ(theirs, *message);
      T ours;
      ASSERT_TRUE(from_bytes(rmw_deserialize, expected, ts, &ours));
      EXPECT_EQ(ours, *message);
    }

    C * c_message = c_create();
    ASSERT_NE(c_message, nullptr);
    EXPECT_TRUE(from_bytes(rmw_deserialize, bytes, c_ts, c_message));
    Bytes c_bytes;
    EXPECT_TRUE(to_bytes(rmw_serialize, c_message, c_ts, c_bytes));
    EXPECT_TRUE(same(c_bytes, bytes));
    // Read again over what is there: sequences and strings are replaced.
    EXPECT_TRUE(from_bytes(rmw_deserialize, bytes, c_ts, c_message));
    c_bytes.clear();
    EXPECT_TRUE(to_bytes(rmw_serialize, c_message, c_ts, c_bytes));
    EXPECT_TRUE(same(c_bytes, bytes));
    c_destroy(c_message);
  }
}

#define CHECK_MESSAGES(Type, fixtures) \
  check<test_msgs::msg::Type, test_msgs__msg__ ## Type>( \
    fixtures(), ROSIDL_GET_MSG_TYPE_SUPPORT(test_msgs, msg, Type), \
    test_msgs__msg__ ## Type ## __create, test_msgs__msg__ ## Type ## __destroy)

}  // namespace

TEST(Serialize, reference) {
  if (!reference()) {
    GTEST_SKIP() << "rmw_fastrtps_cpp is not installed: nothing to compare with";
  }
}

TEST(Serialize, empty) {CHECK_MESSAGES(Empty, get_messages_empty);}
TEST(Serialize, basic_types) {CHECK_MESSAGES(BasicTypes, get_messages_basic_types);}
TEST(Serialize, constants) {CHECK_MESSAGES(Constants, get_messages_constants);}
TEST(Serialize, defaults) {CHECK_MESSAGES(Defaults, get_messages_defaults);}
TEST(Serialize, strings) {CHECK_MESSAGES(Strings, get_messages_strings);}
TEST(Serialize, wstrings) {CHECK_MESSAGES(WStrings, get_messages_wstrings);}
TEST(Serialize, arrays) {CHECK_MESSAGES(Arrays, get_messages_arrays);}
TEST(Serialize, unbounded_sequences) {
  CHECK_MESSAGES(UnboundedSequences, get_messages_unbounded_sequences);
}
TEST(Serialize, bounded_plain_sequences) {
  CHECK_MESSAGES(BoundedPlainSequences, get_messages_bounded_plain_sequences);
}
TEST(Serialize, bounded_sequences) {
  CHECK_MESSAGES(BoundedSequences, get_messages_bounded_sequences);
}
TEST(Serialize, nested) {CHECK_MESSAGES(Nested, get_messages_nested);}
TEST(Serialize, multi_nested) {CHECK_MESSAGES(MultiNested, get_messages_multi_nested);}
TEST(Serialize, builtins) {CHECK_MESSAGES(Builtins, get_messages_builtins);}

TEST(Serialize, payload) {
  test_msgs::msg::BasicTypes message;
  message.bool_value = true;
  message.uint8_value = 2;
  message.int32_value = 0x01020304;
  const rosidl_message_type_support_t * ts =
    rosidl_typesupport_cpp::get_message_type_support_handle<test_msgs::msg::BasicTypes>();
  Bytes bytes;
  ASSERT_TRUE(to_bytes(rmw_serialize, &message, ts, bytes));
  // The encapsulation header: plain CDR, in the byte order of the host.
  EXPECT_EQ(bytes[0], 0);
  EXPECT_LE(bytes[1], 1);
  EXPECT_EQ(bytes[4], 1);
}

TEST(Serialize, bad_payloads) {
  const rosidl_message_type_support_t * ts =
    rosidl_typesupport_cpp::get_message_type_support_handle<test_msgs::msg::Strings>();
  auto message = get_messages_strings().back();
  Bytes bytes;
  ASSERT_TRUE(to_bytes(rmw_serialize, message.get(), ts, bytes));
  // Cut anywhere, it is an error and not a crash.
  for (size_t len = 0; len + 4 < bytes.size(); ++len) {
    Bytes cut(bytes.begin(), bytes.begin() + len);
    test_msgs::msg::Strings out;
    EXPECT_FALSE(from_bytes(rmw_deserialize, cut, ts, &out)) << len;
  }
  // An encapsulation that is not plain CDR.
  Bytes other = bytes;
  other[1] = 0x07;
  test_msgs::msg::Strings out;
  EXPECT_FALSE(from_bytes(rmw_deserialize, other, ts, &out));
}

TEST(Serialize, arguments) {
  const rosidl_message_type_support_t * ts =
    rosidl_typesupport_cpp::get_message_type_support_handle<test_msgs::msg::Empty>();
  test_msgs::msg::Empty message;
  rmw_serialized_message_t sm = rmw_get_zero_initialized_serialized_message();
  EXPECT_EQ(rmw_serialize(nullptr, ts, &sm), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(rmw_serialize(&message, ts, nullptr), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_NE(rmw_serialize(&message, nullptr, &sm), RMW_RET_OK);
  rmw_reset_error();
  EXPECT_EQ(rmw_deserialize(nullptr, ts, &message), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(rmw_deserialize(&sm, ts, nullptr), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  size_t size = 0;
  EXPECT_EQ(rmw_get_serialized_message_size(ts, nullptr, &size), RMW_RET_UNSUPPORTED);
  rmw_reset_error();
}
