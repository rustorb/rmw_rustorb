// The rmw functions called as rcl calls them: a context, a node, a
// publisher and a subscription, a wait and a take.

#include <chrono>
#include <string>
#include <thread>

#include "gtest/gtest.h"

#include "rcutils/allocator.h"
#include "rcutils/strdup.h"
#include "rmw/error_handling.h"
#include "rmw/qos_profiles.h"
#include "rmw/rmw.h"
#include "rosidl_typesupport_cpp/message_type_support.hpp"

#include "test_msgs/msg/strings.hpp"

namespace
{

class Rmw : public ::testing::Test
{
protected:
  void SetUp() override
  {
    options = rmw_get_zero_initialized_init_options();
    ASSERT_EQ(rmw_init_options_init(&options, rcutils_get_default_allocator()), RMW_RET_OK);
    options.enclave = rcutils_strdup("/", rcutils_get_default_allocator());
    options.domain_id = 90;
    context = rmw_get_zero_initialized_context();
    ASSERT_EQ(rmw_init(&options, &context), RMW_RET_OK) << rmw_get_error_string().str;
    node = rmw_create_node(&context, "test_rmw", "/ns");
    ASSERT_NE(node, nullptr) << rmw_get_error_string().str;
  }

  void TearDown() override
  {
    EXPECT_EQ(rmw_destroy_node(node), RMW_RET_OK);
    EXPECT_EQ(rmw_shutdown(&context), RMW_RET_OK);
    EXPECT_EQ(rmw_context_fini(&context), RMW_RET_OK);
    EXPECT_EQ(rmw_init_options_fini(&options), RMW_RET_OK);
  }

  rmw_init_options_t options;
  rmw_context_t context;
  rmw_node_t * node = nullptr;
};

const rosidl_message_type_support_t * strings()
{
  return rosidl_typesupport_cpp::get_message_type_support_handle<test_msgs::msg::Strings>();
}

}  // namespace

TEST(Init, options_and_context) {
  rmw_init_options_t options = rmw_get_zero_initialized_init_options();
  EXPECT_EQ(
    rmw_init_options_init(nullptr, rcutils_get_default_allocator()), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  ASSERT_EQ(rmw_init_options_init(&options, rcutils_get_default_allocator()), RMW_RET_OK);
  EXPECT_STREQ(options.implementation_identifier, rmw_get_implementation_identifier());
  // Twice is refused.
  EXPECT_EQ(
    rmw_init_options_init(&options, rcutils_get_default_allocator()), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();

  rmw_context_t context = rmw_get_zero_initialized_context();
  // Without an enclave.
  EXPECT_EQ(rmw_init(&options, &context), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  options.enclave = rcutils_strdup("/an/enclave", rcutils_get_default_allocator());
  options.instance_id = 7;

  rmw_init_options_t copy = rmw_get_zero_initialized_init_options();
  ASSERT_EQ(rmw_init_options_copy(&options, &copy), RMW_RET_OK);
  EXPECT_STREQ(copy.enclave, "/an/enclave");
  EXPECT_NE(copy.enclave, options.enclave);
  EXPECT_EQ(rmw_init_options_copy(&options, &copy), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(rmw_init_options_fini(&copy), RMW_RET_OK);

  ASSERT_EQ(rmw_init(&options, &context), RMW_RET_OK) << rmw_get_error_string().str;
  EXPECT_EQ(context.instance_id, 7u);
  EXPECT_EQ(context.actual_domain_id, 0u);
  EXPECT_STREQ(context.options.enclave, "/an/enclave");
  // Not before a shutdown.
  EXPECT_EQ(rmw_context_fini(&context), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(rmw_shutdown(&context), RMW_RET_OK);
  // No node after it.
  EXPECT_EQ(rmw_create_node(&context, "late", "/"), nullptr);
  rmw_reset_error();
  EXPECT_EQ(rmw_context_fini(&context), RMW_RET_OK);
  EXPECT_EQ(context.implementation_identifier, nullptr);
  EXPECT_EQ(rmw_init_options_fini(&options), RMW_RET_OK);
}

TEST_F(Rmw, node) {
  EXPECT_STREQ(node->name, "test_rmw");
  EXPECT_STREQ(node->namespace_, "/ns");
  EXPECT_EQ(node->context, &context);
  EXPECT_NE(rmw_node_get_graph_guard_condition(node), nullptr);
  EXPECT_EQ(rmw_create_node(&context, "not a name", "/"), nullptr);
  rmw_reset_error();
  EXPECT_EQ(rmw_create_node(&context, "name", "no_slash"), nullptr);
  rmw_reset_error();
}

TEST_F(Rmw, publish_wait_take) {
  rmw_publisher_options_t publisher_options = rmw_get_default_publisher_options();
  rmw_subscription_options_t subscription_options = rmw_get_default_subscription_options();
  EXPECT_EQ(
    rmw_create_publisher(
      node, strings(), "no_slash", &rmw_qos_profile_default, &publisher_options), nullptr);
  rmw_reset_error();
  rmw_publisher_t * publisher = rmw_create_publisher(
    node, strings(), "/ns/strings", &rmw_qos_profile_default, &publisher_options);
  ASSERT_NE(publisher, nullptr) << rmw_get_error_string().str;
  EXPECT_STREQ(publisher->topic_name, "/ns/strings");
  EXPECT_FALSE(publisher->can_loan_messages);
  rmw_subscription_t * subscription = rmw_create_subscription(
    node, strings(), "/ns/strings", &rmw_qos_profile_default, &subscription_options);
  ASSERT_NE(subscription, nullptr) << rmw_get_error_string().str;

  rmw_qos_profile_t qos;
  ASSERT_EQ(rmw_publisher_get_actual_qos(publisher, &qos), RMW_RET_OK);
  EXPECT_EQ(qos.reliability, RMW_QOS_POLICY_RELIABILITY_RELIABLE);
  EXPECT_EQ(qos.durability, RMW_QOS_POLICY_DURABILITY_VOLATILE);
  EXPECT_EQ(qos.history, RMW_QOS_POLICY_HISTORY_KEEP_LAST);
  EXPECT_EQ(qos.depth, 10u);
  EXPECT_EQ(qos.liveliness, RMW_QOS_POLICY_LIVELINESS_AUTOMATIC);
  ASSERT_EQ(rmw_subscription_get_actual_qos(subscription, &qos), RMW_RET_OK);
  EXPECT_EQ(qos.reliability, RMW_QOS_POLICY_RELIABILITY_RELIABLE);

  size_t matched = 0;
  for (int i = 0; i < 1000 && matched == 0; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ASSERT_EQ(rmw_publisher_count_matched_subscriptions(publisher, &matched), RMW_RET_OK);
  }
  ASSERT_EQ(matched, 1u);
  ASSERT_EQ(rmw_subscription_count_matched_publishers(subscription, &matched), RMW_RET_OK);
  EXPECT_EQ(matched, 1u);

  rmw_wait_set_t * wait_set = rmw_create_wait_set(&context, 2);
  ASSERT_NE(wait_set, nullptr);
  rmw_guard_condition_t * guard = rmw_create_guard_condition(&context);
  ASSERT_NE(guard, nullptr);
  void * subscribers[1] = {subscription->data};
  void * guards[1] = {guard->data};
  rmw_subscriptions_t subscriptions = {1, subscribers};
  rmw_guard_conditions_t guard_conditions = {1, guards};
  rmw_time_t timeout = {0, 10000000};

  // Nothing yet.
  EXPECT_EQ(
    rmw_wait(&subscriptions, &guard_conditions, nullptr, nullptr, nullptr, wait_set, &timeout),
    RMW_RET_TIMEOUT);
  EXPECT_EQ(subscribers[0], nullptr);
  EXPECT_EQ(guards[0], nullptr);

  // The guard condition alone.
  subscribers[0] = subscription->data;
  guards[0] = guard->data;
  EXPECT_EQ(rmw_trigger_guard_condition(guard), RMW_RET_OK);
  EXPECT_EQ(
    rmw_wait(&subscriptions, &guard_conditions, nullptr, nullptr, nullptr, wait_set, &timeout),
    RMW_RET_OK);
  EXPECT_EQ(subscribers[0], nullptr);
  EXPECT_EQ(guards[0], guard->data);

  // A message.
  test_msgs::msg::Strings message;
  message.string_value = "a string";
  message.bounded_string_value = "bounded";
  ASSERT_EQ(rmw_publish(publisher, &message, nullptr), RMW_RET_OK) <<
    rmw_get_error_string().str;
  subscribers[0] = subscription->data;
  guards[0] = guard->data;
  timeout = {20, 0};
  EXPECT_EQ(
    rmw_wait(&subscriptions, &guard_conditions, nullptr, nullptr, nullptr, wait_set, &timeout),
    RMW_RET_OK);
  EXPECT_EQ(subscribers[0], subscription->data);
  EXPECT_EQ(guards[0], nullptr);

  test_msgs::msg::Strings taken_message;
  bool taken = false;
  rmw_message_info_t info = rmw_get_zero_initialized_message_info();
  ASSERT_EQ(
    rmw_take_with_info(subscription, &taken_message, &taken, &info, nullptr), RMW_RET_OK) <<
    rmw_get_error_string().str;
  ASSERT_TRUE(taken);
  EXPECT_EQ(taken_message, message);
  rmw_gid_t gid;
  ASSERT_EQ(rmw_get_gid_for_publisher(publisher, &gid), RMW_RET_OK);
  bool same = false;
  ASSERT_EQ(rmw_compare_gids_equal(&gid, &info.publisher_gid, &same), RMW_RET_OK);
  EXPECT_TRUE(same);
  EXPECT_GT(info.source_timestamp, 0);
  EXPECT_EQ(info.publication_sequence_number, 1u);
  EXPECT_FALSE(info.from_intra_process);
  ASSERT_EQ(rmw_take(subscription, &taken_message, &taken, nullptr), RMW_RET_OK);
  EXPECT_FALSE(taken);
  EXPECT_EQ(rmw_publisher_wait_for_all_acked(publisher, {20, 0}), RMW_RET_OK);

  // The same as octets.
  ASSERT_EQ(rmw_publish(publisher, &message, nullptr), RMW_RET_OK);
  subscribers[0] = subscription->data;
  ASSERT_EQ(
    rmw_wait(&subscriptions, nullptr, nullptr, nullptr, nullptr, wait_set, &timeout),
    RMW_RET_OK);
  rmw_serialized_message_t serialized = rmw_get_zero_initialized_serialized_message();
  rcutils_allocator_t allocator = rcutils_get_default_allocator();
  ASSERT_EQ(rmw_serialized_message_init(&serialized, 0, &allocator), RMW_RET_OK);
  ASSERT_EQ(
    rmw_take_serialized_message(subscription, &serialized, &taken, nullptr), RMW_RET_OK);
  ASSERT_TRUE(taken);
  test_msgs::msg::Strings from_octets;
  ASSERT_EQ(rmw_deserialize(&serialized, strings(), &from_octets), RMW_RET_OK);
  EXPECT_EQ(from_octets, message);
  ASSERT_EQ(rmw_publish_serialized_message(publisher, &serialized, nullptr), RMW_RET_OK);
  subscribers[0] = subscription->data;
  ASSERT_EQ(
    rmw_wait(&subscriptions, nullptr, nullptr, nullptr, nullptr, wait_set, &timeout),
    RMW_RET_OK);
  ASSERT_EQ(rmw_take(subscription, &taken_message, &taken, nullptr), RMW_RET_OK);
  ASSERT_TRUE(taken);
  EXPECT_EQ(taken_message, message);
  EXPECT_EQ(rmw_serialized_message_fini(&serialized), RMW_RET_OK);

  EXPECT_EQ(rmw_destroy_guard_condition(guard), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_wait_set(wait_set), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_subscription(node, subscription), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_publisher(node, publisher), RMW_RET_OK);
}

TEST_F(Rmw, qos_left_to_the_system) {
  rmw_publisher_options_t publisher_options = rmw_get_default_publisher_options();
  rmw_subscription_options_t subscription_options = rmw_get_default_subscription_options();
  rmw_publisher_t * publisher = rmw_create_publisher(
    node, strings(), "/system", &rmw_qos_profile_system_default, &publisher_options);
  ASSERT_NE(publisher, nullptr) << rmw_get_error_string().str;
  rmw_subscription_t * subscription = rmw_create_subscription(
    node, strings(), "/system", &rmw_qos_profile_sensor_data, &subscription_options);
  ASSERT_NE(subscription, nullptr) << rmw_get_error_string().str;
  rmw_qos_profile_t qos;
  ASSERT_EQ(rmw_publisher_get_actual_qos(publisher, &qos), RMW_RET_OK);
  EXPECT_EQ(qos.reliability, RMW_QOS_POLICY_RELIABILITY_RELIABLE);
  EXPECT_EQ(qos.history, RMW_QOS_POLICY_HISTORY_KEEP_LAST);
  EXPECT_EQ(qos.depth, 1u);
  ASSERT_EQ(rmw_subscription_get_actual_qos(subscription, &qos), RMW_RET_OK);
  EXPECT_EQ(qos.reliability, RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT);
  EXPECT_EQ(qos.depth, 5u);
  rmw_qos_profile_t unknown = rmw_qos_profile_default;
  unknown.reliability = RMW_QOS_POLICY_RELIABILITY_UNKNOWN;
  EXPECT_EQ(
    rmw_create_publisher(node, strings(), "/unknown", &unknown, &publisher_options), nullptr);
  rmw_reset_error();
  EXPECT_EQ(rmw_destroy_subscription(node, subscription), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_publisher(node, publisher), RMW_RET_OK);
}

TEST(Qos, compatibility) {
  rmw_qos_compatibility_type_t compatibility;
  char reason[256];
  ASSERT_EQ(
    rmw_qos_profile_check_compatible(
      rmw_qos_profile_default, rmw_qos_profile_default, &compatibility, reason,
      sizeof(reason)), RMW_RET_OK);
  EXPECT_EQ(compatibility, RMW_QOS_COMPATIBILITY_OK);
  EXPECT_STREQ(reason, "");
  // A best effort publisher and a reliable subscription do not match.
  ASSERT_EQ(
    rmw_qos_profile_check_compatible(
      rmw_qos_profile_sensor_data, rmw_qos_profile_default, &compatibility, reason,
      sizeof(reason)), RMW_RET_OK);
  EXPECT_EQ(compatibility, RMW_QOS_COMPATIBILITY_ERROR);
  EXPECT_NE(std::string(reason).find("reliable"), std::string::npos);
  // The reverse does.
  ASSERT_EQ(
    rmw_qos_profile_check_compatible(
      rmw_qos_profile_default, rmw_qos_profile_sensor_data, &compatibility, nullptr, 0),
    RMW_RET_OK);
  EXPECT_EQ(compatibility, RMW_QOS_COMPATIBILITY_OK);
  ASSERT_EQ(
    rmw_qos_profile_check_compatible(
      rmw_qos_profile_system_default, rmw_qos_profile_default, &compatibility, nullptr, 0),
    RMW_RET_OK);
  EXPECT_EQ(compatibility, RMW_QOS_COMPATIBILITY_WARNING);
  EXPECT_EQ(
    rmw_qos_profile_check_compatible(
      rmw_qos_profile_default, rmw_qos_profile_default, nullptr, nullptr, 0),
    RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
}
