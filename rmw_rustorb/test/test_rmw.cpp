// The rmw functions called as rcl calls them: a context, a node, a
// publisher and a subscription, a wait and a take, and the graph.

#include <chrono>
#include <cstring>
#include <string>
#include <thread>

#include "gtest/gtest.h"

#include "rcutils/allocator.h"
#include "rcutils/strdup.h"
#include "rmw/error_handling.h"
#include "rmw/event.h"
#include "rmw/events_statuses/events_statuses.h"
#include "rmw/get_node_info_and_types.h"
#include "rmw/get_service_names_and_types.h"
#include "rmw/get_topic_endpoint_info.h"
#include "rmw/get_topic_names_and_types.h"
#include "rmw/qos_profiles.h"
#include "rmw/rmw.h"
#include "rosidl_typesupport_cpp/message_type_support.hpp"
#include "rosidl_typesupport_cpp/service_type_support.hpp"

#include "test_msgs/msg/basic_types.hpp"
#include "test_msgs/msg/strings.hpp"
#include "test_msgs/srv/basic_types.hpp"

#if __has_include("rmw/get_service_endpoint_info.h")
#include "rmw/get_service_endpoint_info.h"
#endif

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
  // The profiles of rmw leave liveliness to the system: said here, so
  // that nothing is left open.
  rmw_qos_profile_t reliable = rmw_qos_profile_default;
  reliable.liveliness = RMW_QOS_POLICY_LIVELINESS_AUTOMATIC;
  rmw_qos_profile_t best_effort = rmw_qos_profile_sensor_data;
  best_effort.liveliness = RMW_QOS_POLICY_LIVELINESS_AUTOMATIC;
  ASSERT_EQ(
    rmw_qos_profile_check_compatible(
      reliable, reliable, &compatibility, reason, sizeof(reason)), RMW_RET_OK);
  EXPECT_EQ(compatibility, RMW_QOS_COMPATIBILITY_OK);
  EXPECT_STREQ(reason, "");
  // A best effort publisher and a reliable subscription do not match.
  ASSERT_EQ(
    rmw_qos_profile_check_compatible(
      best_effort, reliable, &compatibility, reason, sizeof(reason)), RMW_RET_OK);
  EXPECT_EQ(compatibility, RMW_QOS_COMPATIBILITY_ERROR);
  EXPECT_NE(std::string(reason).find("reliable"), std::string::npos);
  // The reverse does.
  ASSERT_EQ(
    rmw_qos_profile_check_compatible(reliable, best_effort, &compatibility, nullptr, 0),
    RMW_RET_OK);
  EXPECT_EQ(compatibility, RMW_QOS_COMPATIBILITY_OK);
  // With a policy left to the system, it may come out either way.
  ASSERT_EQ(
    rmw_qos_profile_check_compatible(
      rmw_qos_profile_default, rmw_qos_profile_default, &compatibility, nullptr, 0),
    RMW_RET_OK);
  EXPECT_EQ(compatibility, RMW_QOS_COMPATIBILITY_WARNING);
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

// The graph of one participant: its own node, publisher and
// subscription, as the graph functions tell them.
TEST_F(Rmw, graph) {
  rcutils_allocator_t allocator = rcutils_get_default_allocator();
  rmw_publisher_options_t publisher_options = rmw_get_default_publisher_options();
  rmw_subscription_options_t subscription_options = rmw_get_default_subscription_options();
  rmw_qos_profile_t publisher_qos = rmw_qos_profile_default;
  publisher_qos.durability = RMW_QOS_POLICY_DURABILITY_TRANSIENT_LOCAL;
  publisher_qos.depth = 7;
  publisher_qos.deadline = {5, 0};
  rmw_publisher_t * publisher = rmw_create_publisher(
    node, strings(), "/ns/graph", &publisher_qos, &publisher_options);
  ASSERT_NE(publisher, nullptr) << rmw_get_error_string().str;
  rmw_subscription_t * subscription = rmw_create_subscription(
    node, strings(), "/ns/graph", &rmw_qos_profile_sensor_data, &subscription_options);
  ASSERT_NE(subscription, nullptr) << rmw_get_error_string().str;

  // The nodes.
  rcutils_string_array_t names = rcutils_get_zero_initialized_string_array();
  rcutils_string_array_t namespaces = rcutils_get_zero_initialized_string_array();
  rcutils_string_array_t enclaves = rcutils_get_zero_initialized_string_array();
  ASSERT_EQ(rmw_get_node_names(node, &names, &namespaces), RMW_RET_OK);
  ASSERT_EQ(names.size, 1u);
  EXPECT_STREQ(names.data[0], "test_rmw");
  EXPECT_STREQ(namespaces.data[0], "/ns");
  // Not into arrays that hold something.
  EXPECT_EQ(rmw_get_node_names(node, &names, &namespaces), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(rcutils_string_array_fini(&names), RCUTILS_RET_OK);
  EXPECT_EQ(rcutils_string_array_fini(&namespaces), RCUTILS_RET_OK);
  ASSERT_EQ(
    rmw_get_node_names_with_enclaves(node, &names, &namespaces, &enclaves), RMW_RET_OK);
  ASSERT_EQ(enclaves.size, 1u);
  EXPECT_STREQ(names.data[0], "test_rmw");
  EXPECT_STREQ(enclaves.data[0], "/");
  EXPECT_EQ(rcutils_string_array_fini(&names), RCUTILS_RET_OK);
  EXPECT_EQ(rcutils_string_array_fini(&namespaces), RCUTILS_RET_OK);
  EXPECT_EQ(rcutils_string_array_fini(&enclaves), RCUTILS_RET_OK);
  EXPECT_EQ(rmw_get_node_names(nullptr, &names, &namespaces), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();

  // How many.
  size_t count = 99;
  ASSERT_EQ(rmw_count_publishers(node, "/ns/graph", &count), RMW_RET_OK);
  EXPECT_EQ(count, 1u);
  ASSERT_EQ(rmw_count_subscribers(node, "/ns/graph", &count), RMW_RET_OK);
  EXPECT_EQ(count, 1u);
  ASSERT_EQ(rmw_count_publishers(node, "/ns/nothing", &count), RMW_RET_OK);
  EXPECT_EQ(count, 0u);
  ASSERT_EQ(rmw_count_clients(node, "/ns/graph", &count), RMW_RET_OK);
  EXPECT_EQ(count, 0u);
  ASSERT_EQ(rmw_count_services(node, "/ns/graph", &count), RMW_RET_OK);
  EXPECT_EQ(count, 0u);
  EXPECT_EQ(rmw_count_publishers(node, "not/qualified", &count), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(rmw_count_publishers(node, "/ns/graph", nullptr), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();

  // The topics and their types.
  auto find = [](const rmw_names_and_types_t & all, const char * name) -> const char * {
      for (size_t i = 0; i < all.names.size; ++i) {
        if (std::string(all.names.data[i]) == name && all.types[i].size == 1) {
          return all.types[i].data[0];
        }
      }
      return nullptr;
    };
  rmw_names_and_types_t topics = rmw_get_zero_initialized_names_and_types();
  ASSERT_EQ(rmw_get_topic_names_and_types(node, &allocator, false, &topics), RMW_RET_OK);
  EXPECT_STREQ(find(topics, "/ns/graph"), "test_msgs/msg/Strings");
  EXPECT_EQ(
    rmw_get_topic_names_and_types(node, &allocator, false, &topics),
    RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(rmw_names_and_types_fini(&topics), RMW_RET_OK);
  // As DDS names them.
  ASSERT_EQ(rmw_get_topic_names_and_types(node, &allocator, true, &topics), RMW_RET_OK);
  EXPECT_STREQ(find(topics, "rt/ns/graph"), "test_msgs::msg::dds_::Strings_");
  EXPECT_EQ(rmw_names_and_types_fini(&topics), RMW_RET_OK);
  // No services yet: an empty answer.
  ASSERT_EQ(rmw_get_service_names_and_types(node, &allocator, &topics), RMW_RET_OK);
  EXPECT_EQ(topics.names.size, 0u);
  EXPECT_EQ(rmw_names_and_types_fini(&topics), RMW_RET_OK);

  // Of one node.
  ASSERT_EQ(
    rmw_get_publisher_names_and_types_by_node(
      node, &allocator, "test_rmw", "/ns", false, &topics), RMW_RET_OK);
  EXPECT_EQ(topics.names.size, 1u);
  EXPECT_STREQ(find(topics, "/ns/graph"), "test_msgs/msg/Strings");
  EXPECT_EQ(rmw_names_and_types_fini(&topics), RMW_RET_OK);
  ASSERT_EQ(
    rmw_get_subscriber_names_and_types_by_node(
      node, &allocator, "test_rmw", "/ns", true, &topics), RMW_RET_OK);
  EXPECT_STREQ(find(topics, "rt/ns/graph"), "test_msgs::msg::dds_::Strings_");
  EXPECT_EQ(rmw_names_and_types_fini(&topics), RMW_RET_OK);
  ASSERT_EQ(
    rmw_get_service_names_and_types_by_node(node, &allocator, "test_rmw", "/ns", &topics),
    RMW_RET_OK);
  EXPECT_EQ(topics.names.size, 0u);
  ASSERT_EQ(
    rmw_get_client_names_and_types_by_node(node, &allocator, "test_rmw", "/ns", &topics),
    RMW_RET_OK);
  EXPECT_EQ(topics.names.size, 0u);
  EXPECT_EQ(
    rmw_get_publisher_names_and_types_by_node(
      node, &allocator, "nobody", "/ns", false, &topics), RMW_RET_NODE_NAME_NON_EXISTENT);
  rmw_reset_error();
  EXPECT_EQ(
    rmw_get_publisher_names_and_types_by_node(
      node, &allocator, "not a name", "/ns", false, &topics), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(
    rmw_get_publisher_names_and_types_by_node(
      node, &allocator, "test_rmw", "no_slash", false, &topics), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();

  // Who publishes and who subscribes.
  rmw_gid_t gid;
  ASSERT_EQ(rmw_get_gid_for_publisher(publisher, &gid), RMW_RET_OK);
  rmw_topic_endpoint_info_array_t info = rmw_get_zero_initialized_topic_endpoint_info_array();
  ASSERT_EQ(
    rmw_get_publishers_info_by_topic(node, &allocator, "/ns/graph", false, &info), RMW_RET_OK);
  ASSERT_EQ(info.size, 1u);
  const rmw_topic_endpoint_info_t & p = info.info_array[0];
  EXPECT_STREQ(p.node_name, "test_rmw");
  EXPECT_STREQ(p.node_namespace, "/ns");
  EXPECT_STREQ(p.topic_type, "test_msgs/msg/Strings");
  EXPECT_EQ(p.endpoint_type, RMW_ENDPOINT_PUBLISHER);
  EXPECT_EQ(std::memcmp(p.endpoint_gid, gid.data, 16), 0);
  const rosidl_type_hash_t * hash = strings()->get_type_hash_func(strings());
  EXPECT_EQ(p.topic_type_hash.version, hash->version);
  EXPECT_EQ(std::memcmp(p.topic_type_hash.value, hash->value, sizeof(hash->value)), 0);
  EXPECT_EQ(p.qos_profile.reliability, RMW_QOS_POLICY_RELIABILITY_RELIABLE);
  EXPECT_EQ(p.qos_profile.durability, RMW_QOS_POLICY_DURABILITY_TRANSIENT_LOCAL);
  EXPECT_EQ(p.qos_profile.history, RMW_QOS_POLICY_HISTORY_KEEP_LAST);
  EXPECT_EQ(p.qos_profile.depth, 7u);
  EXPECT_EQ(p.qos_profile.deadline.sec, 5u);
  EXPECT_EQ(p.qos_profile.liveliness, RMW_QOS_POLICY_LIVELINESS_AUTOMATIC);
  EXPECT_EQ(
    rmw_get_publishers_info_by_topic(node, &allocator, "/ns/graph", false, &info),
    RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(rmw_topic_endpoint_info_array_fini(&info, &allocator), RMW_RET_OK);
  // By the name on DDS: the type as DDS names it.
  ASSERT_EQ(
    rmw_get_subscriptions_info_by_topic(node, &allocator, "rt/ns/graph", true, &info),
    RMW_RET_OK);
  ASSERT_EQ(info.size, 1u);
  EXPECT_STREQ(info.info_array[0].topic_type, "test_msgs::msg::dds_::Strings_");
  EXPECT_EQ(info.info_array[0].endpoint_type, RMW_ENDPOINT_SUBSCRIPTION);
  EXPECT_EQ(
    info.info_array[0].qos_profile.reliability, RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT);
  EXPECT_EQ(rmw_topic_endpoint_info_array_fini(&info, &allocator), RMW_RET_OK);
  // A topic nobody has: an empty answer.
  ASSERT_EQ(
    rmw_get_subscriptions_info_by_topic(node, &allocator, "/ns/nothing", false, &info),
    RMW_RET_OK);
  EXPECT_EQ(info.size, 0u);

  // The graph changed when the endpoints were made: its guard condition
  // wakes a wait.
  const rmw_guard_condition_t * graph_guard = rmw_node_get_graph_guard_condition(node);
  rmw_wait_set_t * wait_set = rmw_create_wait_set(&context, 1);
  ASSERT_NE(wait_set, nullptr);
  void * guards[] = {graph_guard->data};
  rmw_guard_conditions_t guard_conditions{1, guards};
  rmw_time_t timeout{10, 0};
  EXPECT_EQ(
    rmw_wait(nullptr, &guard_conditions, nullptr, nullptr, nullptr, wait_set, &timeout),
    RMW_RET_OK);
  EXPECT_NE(guards[0], nullptr);
  EXPECT_EQ(rmw_destroy_wait_set(wait_set), RMW_RET_OK);

  EXPECT_EQ(rmw_destroy_subscription(node, subscription), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_publisher(node, publisher), RMW_RET_OK);
  ASSERT_EQ(rmw_count_publishers(node, "/ns/graph", &count), RMW_RET_OK);
  EXPECT_EQ(count, 0u);
}

TEST_F(Rmw, service) {
  const rosidl_service_type_support_t * type =
    rosidl_typesupport_cpp::get_service_type_support_handle<test_msgs::srv::BasicTypes>();
  rmw_service_t * service = rmw_create_service(
    node, type, "/ns/ask", &rmw_qos_profile_services_default);
  ASSERT_NE(service, nullptr) << rmw_get_error_string().str;
  rmw_client_t * client = rmw_create_client(
    node, type, "/ns/ask", &rmw_qos_profile_services_default);
  ASSERT_NE(client, nullptr) << rmw_get_error_string().str;
  EXPECT_STREQ(service->service_name, "/ns/ask");
  EXPECT_STREQ(client->service_name, "/ns/ask");

  rmw_qos_profile_t qos = rmw_qos_profile_unknown;
  ASSERT_EQ(rmw_client_request_publisher_get_actual_qos(client, &qos), RMW_RET_OK);
  EXPECT_EQ(qos.reliability, RMW_QOS_POLICY_RELIABILITY_RELIABLE);
  ASSERT_EQ(rmw_service_request_subscription_get_actual_qos(service, &qos), RMW_RET_OK);
  EXPECT_EQ(qos.reliability, RMW_QOS_POLICY_RELIABILITY_RELIABLE);

  bool available = false;
  for (int i = 0; i < 500 && !available; ++i) {
    ASSERT_EQ(rmw_service_server_is_available(node, client, &available), RMW_RET_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(available);
  size_t count = 0;
  ASSERT_EQ(rmw_count_services(node, "/ns/ask", &count), RMW_RET_OK);
  EXPECT_EQ(count, 1u);
  ASSERT_EQ(rmw_count_clients(node, "/ns/ask", &count), RMW_RET_OK);
  EXPECT_EQ(count, 1u);

  // Nothing to take yet.
  test_msgs::srv::BasicTypes::Request asked;
  test_msgs::srv::BasicTypes::Response answered;
  rmw_service_info_t info{};
  bool taken = true;
  ASSERT_EQ(rmw_take_request(service, &info, &asked, &taken), RMW_RET_OK);
  EXPECT_FALSE(taken);
  taken = true;
  ASSERT_EQ(rmw_take_response(client, &info, &answered, &taken), RMW_RET_OK);
  EXPECT_FALSE(taken);

  // Two requests; the second is answered first, and each response says
  // which request it answers.
  test_msgs::srv::BasicTypes::Request request;
  int64_t sequence[2] = {};
  for (int i = 0; i < 2; ++i) {
    request.int32_value = 10 + i;
    request.string_value = "ask";
    ASSERT_EQ(rmw_send_request(client, &request, &sequence[i]), RMW_RET_OK) <<
      rmw_get_error_string().str;
  }
  EXPECT_NE(sequence[0], sequence[1]);

  rmw_wait_set_t * wait_set = rmw_create_wait_set(&context, 2);
  ASSERT_NE(wait_set, nullptr);
  rmw_request_id_t ids[2] = {};
  for (int i = 0; i < 2; ++i) {
    taken = false;
    for (int tries = 0; tries < 10 && !taken; ++tries) {
      void * services[] = {service->data};
      rmw_services_t waited{1, services};
      rmw_time_t timeout{10, 0};
      ASSERT_NE(
        rmw_wait(nullptr, nullptr, &waited, nullptr, nullptr, wait_set, &timeout),
        RMW_RET_ERROR) << rmw_get_error_string().str;
      ASSERT_EQ(rmw_take_request(service, &info, &asked, &taken), RMW_RET_OK) <<
        rmw_get_error_string().str;
    }
    ASSERT_TRUE(taken);
    EXPECT_EQ(asked.int32_value, 10 + i);
    EXPECT_EQ(asked.string_value, "ask");
    EXPECT_EQ(info.request_id.sequence_number, sequence[i]);
    EXPECT_GT(info.received_timestamp, 0);
    ids[i] = info.request_id;
  }
  for (int i = 1; i >= 0; --i) {
    test_msgs::srv::BasicTypes::Response response;
    response.int32_value = 20 + i;
    ASSERT_EQ(rmw_send_response(service, &ids[i], &response), RMW_RET_OK) <<
      rmw_get_error_string().str;
  }
  int answers[2] = {};
  for (int i = 0; i < 2; ++i) {
    taken = false;
    for (int tries = 0; tries < 10 && !taken; ++tries) {
      void * clients[] = {client->data};
      rmw_clients_t waited{1, clients};
      rmw_time_t timeout{10, 0};
      ASSERT_NE(
        rmw_wait(nullptr, nullptr, nullptr, &waited, nullptr, wait_set, &timeout),
        RMW_RET_ERROR) << rmw_get_error_string().str;
      ASSERT_EQ(rmw_take_response(client, &info, &answered, &taken), RMW_RET_OK) <<
        rmw_get_error_string().str;
    }
    ASSERT_TRUE(taken);
    // In whatever order they are taken, each with its request.
    const int which = info.request_id.sequence_number == sequence[0] ? 0 : 1;
    EXPECT_EQ(info.request_id.sequence_number, sequence[which]);
    EXPECT_EQ(answered.int32_value, 20 + which);
    answers[which]++;
  }
  EXPECT_EQ(answers[0], 1);
  EXPECT_EQ(answers[1], 1);
  // With nothing left, a wait times out and empties the sets.
  {
    void * services[] = {service->data};
    void * clients[] = {client->data};
    rmw_services_t waited_services{1, services};
    rmw_clients_t waited_clients{1, clients};
    rmw_time_t timeout{0, 50000000};
    EXPECT_EQ(
      rmw_wait(
        nullptr, nullptr, &waited_services, &waited_clients, nullptr, wait_set, &timeout),
      RMW_RET_TIMEOUT);
    EXPECT_EQ(services[0], nullptr);
    EXPECT_EQ(clients[0], nullptr);
  }
  EXPECT_EQ(rmw_destroy_wait_set(wait_set), RMW_RET_OK);

#if __has_include("rmw/get_service_endpoint_info.h")
  // Who serves and who calls (since Lyrical): each with its reader and
  // its writer.
  rcutils_allocator_t allocator = rcutils_get_default_allocator();
  rmw_gid_t client_gid{};
  ASSERT_EQ(rmw_get_gid_for_client(client, &client_gid), RMW_RET_OK);
  for (bool clients : {false, true}) {
    rmw_service_endpoint_info_array_t endpoints =
      rmw_get_zero_initialized_service_endpoint_info_array();
    ASSERT_EQ(
      (clients ? rmw_get_clients_info_by_service : rmw_get_servers_info_by_service)(
        node, &allocator, "/ns/ask", false, &endpoints),
      RMW_RET_OK) << rmw_get_error_string().str;
    ASSERT_EQ(endpoints.size, 1u);
    const rmw_service_endpoint_info_t & e = endpoints.info_array[0];
    EXPECT_STREQ(e.node_name, "test_rmw");
    EXPECT_STREQ(e.node_namespace, "/ns");
    EXPECT_STREQ(e.service_type, "test_msgs/srv/BasicTypes");
    const rosidl_type_hash_t * hash = type->get_type_hash_func(type);
    EXPECT_EQ(e.service_type_hash.version, hash->version);
    EXPECT_EQ(std::memcmp(e.service_type_hash.value, hash->value, sizeof(hash->value)), 0);
    EXPECT_EQ(e.endpoint_type, clients ? RMW_ENDPOINT_CLIENT : RMW_ENDPOINT_SERVER);
    ASSERT_EQ(e.endpoint_count, 2u);
    EXPECT_NE(std::memcmp(e.endpoint_gids[0], e.endpoint_gids[1], RMW_GID_STORAGE_SIZE), 0);
    if (clients) {
      // The GID of a client is that of its writer, the second.
      EXPECT_EQ(std::memcmp(e.endpoint_gids[1], client_gid.data, RMW_GID_STORAGE_SIZE), 0);
    }
    EXPECT_EQ(e.qos_profiles[0].reliability, RMW_QOS_POLICY_RELIABILITY_RELIABLE);
    EXPECT_EQ(e.qos_profiles[1].history, RMW_QOS_POLICY_HISTORY_KEEP_LAST);
    EXPECT_EQ(e.qos_profiles[1].depth, 10u);
    EXPECT_EQ(rmw_service_endpoint_info_array_fini(&endpoints, &allocator), RMW_RET_OK);
    // The names of DDS are not those of a service.
    EXPECT_EQ(
      (clients ? rmw_get_clients_info_by_service : rmw_get_servers_info_by_service)(
        node, &allocator, "/ns/ask", true, &endpoints),
      RMW_RET_INVALID_ARGUMENT);
    rmw_reset_error();
  }
#endif

  EXPECT_EQ(rmw_destroy_client(node, client), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_service(node, service), RMW_RET_OK);
  ASSERT_EQ(rmw_count_services(node, "/ns/ask", &count), RMW_RET_OK);
  EXPECT_EQ(count, 0u);
}

TEST_F(Rmw, events) {
  EXPECT_TRUE(rmw_event_type_is_supported(RMW_EVENT_PUBLICATION_MATCHED));
  EXPECT_TRUE(rmw_event_type_is_supported(RMW_EVENT_REQUESTED_QOS_INCOMPATIBLE));
  EXPECT_TRUE(rmw_event_type_is_supported(RMW_EVENT_MESSAGE_LOST));
  EXPECT_TRUE(rmw_event_type_is_supported(RMW_EVENT_PUBLISHER_INCOMPATIBLE_TYPE));
  EXPECT_FALSE(rmw_event_type_is_supported(RMW_EVENT_INVALID));

  rmw_publisher_options_t publisher_options = rmw_get_default_publisher_options();
  rmw_subscription_options_t subscription_options = rmw_get_default_subscription_options();
  // A best-effort publisher with a deadline of 100 ms.
  rmw_qos_profile_t offered = rmw_qos_profile_default;
  offered.reliability = RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT;
  offered.deadline = {0, 100000000};
  rmw_publisher_t * publisher = rmw_create_publisher(
    node, strings(), "/ns/events", &offered, &publisher_options);
  ASSERT_NE(publisher, nullptr) << rmw_get_error_string().str;

  rmw_event_t matched = rmw_get_zero_initialized_event();
  ASSERT_EQ(
    rmw_publisher_event_init(&matched, publisher, RMW_EVENT_PUBLICATION_MATCHED),
    RMW_RET_OK) << rmw_get_error_string().str;
  EXPECT_EQ(matched.event_type, RMW_EVENT_PUBLICATION_MATCHED);
  rmw_event_t incompatible = rmw_get_zero_initialized_event();
  ASSERT_EQ(
    rmw_publisher_event_init(&incompatible, publisher, RMW_EVENT_OFFERED_QOS_INCOMPATIBLE),
    RMW_RET_OK);
  rmw_event_t missed = rmw_get_zero_initialized_event();
  ASSERT_EQ(
    rmw_publisher_event_init(&missed, publisher, RMW_EVENT_OFFERED_DEADLINE_MISSED),
    RMW_RET_OK);
  // An event of subscriptions is not one of a publisher.
  rmw_event_t wrong = rmw_get_zero_initialized_event();
  EXPECT_EQ(
    rmw_publisher_event_init(&wrong, publisher, RMW_EVENT_SUBSCRIPTION_MATCHED),
    RMW_RET_UNSUPPORTED);
  rmw_reset_error();
  EXPECT_EQ(
    rmw_publisher_event_init(&wrong, publisher, RMW_EVENT_SUBSCRIPTION_INCOMPATIBLE_TYPE),
    RMW_RET_UNSUPPORTED);
  rmw_reset_error();

  rmw_wait_set_t * wait_set = rmw_create_wait_set(&context, 3);
  ASSERT_NE(wait_set, nullptr);
  // Waits until `event` is ready; false when it is not within 10 s.
  auto happened = [&](rmw_event_t * event) {
      void * waited[] = {event};
      rmw_events_t events{1, waited};
      rmw_time_t timeout{10, 0};
      rmw_ret_t ret = rmw_wait(nullptr, nullptr, nullptr, nullptr, &events, wait_set, &timeout);
      return ret == RMW_RET_OK && waited[0] == event;
    };
  // Nothing happened yet: a wait times out and empties the set.
  {
    void * waited[] = {&matched, &incompatible};
    rmw_events_t events{2, waited};
    rmw_time_t timeout{0, 20000000};
    EXPECT_EQ(
      rmw_wait(nullptr, nullptr, nullptr, nullptr, &events, wait_set, &timeout),
      RMW_RET_TIMEOUT);
    EXPECT_EQ(waited[0], nullptr);
    EXPECT_EQ(waited[1], nullptr);
  }

  // A reliable subscription does not fit the publisher.
  rmw_subscription_t * strict = rmw_create_subscription(
    node, strings(), "/ns/events", &rmw_qos_profile_default, &subscription_options);
  ASSERT_NE(strict, nullptr) << rmw_get_error_string().str;
  rmw_event_t requested = rmw_get_zero_initialized_event();
  ASSERT_EQ(
    rmw_subscription_event_init(&requested, strict, RMW_EVENT_REQUESTED_QOS_INCOMPATIBLE),
    RMW_RET_OK);
  bool taken = false;
  for (rmw_event_t * event : {&incompatible, &requested}) {
    ASSERT_TRUE(happened(event));
    rmw_qos_incompatible_event_status_t status{};
    ASSERT_EQ(rmw_take_event(event, &status, &taken), RMW_RET_OK);
    EXPECT_TRUE(taken);
    EXPECT_EQ(status.total_count, 1);
    EXPECT_EQ(status.total_count_change, 1);
    EXPECT_EQ(status.last_policy_kind, RMW_QOS_POLICY_RELIABILITY);
  }

  // One that fits is matched; the callback set afterwards is told of it.
  rmw_qos_profile_t fits = rmw_qos_profile_sensor_data;
  rmw_subscription_t * subscription = rmw_create_subscription(
    node, strings(), "/ns/events", &fits, &subscription_options);
  ASSERT_NE(subscription, nullptr) << rmw_get_error_string().str;
  rmw_event_t found = rmw_get_zero_initialized_event();
  ASSERT_EQ(
    rmw_subscription_event_init(&found, subscription, RMW_EVENT_SUBSCRIPTION_MATCHED),
    RMW_RET_OK);
  ASSERT_TRUE(happened(&matched));
  ASSERT_TRUE(happened(&found));
  static size_t calls = 0;
  calls = 0;
  ASSERT_EQ(
    rmw_event_set_callback(
      &matched, [](const void *, size_t count) {calls += count;}, nullptr),
    RMW_RET_OK);
  EXPECT_EQ(calls, 1u);
  ASSERT_EQ(rmw_event_set_callback(&matched, nullptr, nullptr), RMW_RET_OK);
  for (rmw_event_t * event : {&matched, &found}) {
    rmw_matched_status_t status{};
    ASSERT_EQ(rmw_take_event(event, &status, &taken), RMW_RET_OK);
    EXPECT_EQ(status.total_count, 1u);
    EXPECT_EQ(status.total_count_change, 1u);
    EXPECT_EQ(status.current_count, 1u);
    EXPECT_EQ(status.current_count_change, 1);
  }

  // The publisher writes once and then misses its deadline.
  test_msgs::msg::Strings message;
  ASSERT_EQ(rmw_publish(publisher, &message, nullptr), RMW_RET_OK);
  ASSERT_TRUE(happened(&missed));
  rmw_offered_deadline_missed_status_t late{};
  ASSERT_EQ(rmw_take_event(&missed, &late, &taken), RMW_RET_OK);
  EXPECT_GE(late.total_count, 1);
  EXPECT_GE(late.total_count_change, 1);

  // The subscription goes.
  EXPECT_EQ(rmw_destroy_subscription(node, subscription), RMW_RET_OK);
  ASSERT_TRUE(happened(&matched));
  rmw_matched_status_t status{};
  ASSERT_EQ(rmw_take_event(&matched, &status, &taken), RMW_RET_OK);
  EXPECT_EQ(status.total_count, 1u);
  EXPECT_EQ(status.total_count_change, 0u);
  EXPECT_EQ(status.current_count, 0u);
  EXPECT_EQ(status.current_count_change, -1);

  EXPECT_EQ(rmw_destroy_wait_set(wait_set), RMW_RET_OK);
  // An event may be finished after what it is of.
  EXPECT_EQ(rmw_destroy_subscription(node, strict), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_publisher(node, publisher), RMW_RET_OK);
  for (rmw_event_t * event : {&matched, &incompatible, &missed, &requested, &found}) {
    EXPECT_EQ(rmw_event_fini(event), RMW_RET_OK);
    EXPECT_EQ(event->data, nullptr);
  }
}

// A content filter given with the subscription, changed, and removed:
// only the messages that pass are taken.
TEST_F(Rmw, content_filter) {
  rcutils_allocator_t allocator = rcutils_get_default_allocator();
  rmw_publisher_options_t publisher_options = rmw_get_default_publisher_options();
  rmw_publisher_t * publisher = rmw_create_publisher(
    node, strings(), "/ns/filtered", &rmw_qos_profile_default, &publisher_options);
  ASSERT_NE(publisher, nullptr) << rmw_get_error_string().str;

  rmw_subscription_content_filter_options_t filter =
    rmw_get_zero_initialized_content_filter_options();
  const char * yes[] = {"'yes'"};
  ASSERT_EQ(
    rmw_subscription_content_filter_options_init(
      "string_value = %0", 1, yes, &allocator, &filter), RMW_RET_OK);
  rmw_subscription_options_t subscription_options = rmw_get_default_subscription_options();
  subscription_options.content_filter_options = &filter;
  rmw_subscription_t * subscription = rmw_create_subscription(
    node, strings(), "/ns/filtered", &rmw_qos_profile_default, &subscription_options);
  ASSERT_NE(subscription, nullptr) << rmw_get_error_string().str;
  EXPECT_TRUE(subscription->is_cft_enabled);

  size_t matched = 0;
  for (int i = 0; i < 1000 && matched == 0; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ASSERT_EQ(rmw_publisher_count_matched_subscriptions(publisher, &matched), RMW_RET_OK);
  }
  ASSERT_EQ(matched, 1u);

  auto publish = [&](const char * text) {
      test_msgs::msg::Strings message;
      message.string_value = text;
      ASSERT_EQ(rmw_publish(publisher, &message, nullptr), RMW_RET_OK) <<
        rmw_get_error_string().str;
    };
  // The next message taken, or "" when none comes in 10 s.
  auto take = [&]() {
      test_msgs::msg::Strings message;
      bool taken = false;
      for (int i = 0; i < 1000 && !taken; ++i) {
        EXPECT_EQ(rmw_take(subscription, &message, &taken, nullptr), RMW_RET_OK);
        if (!taken) {
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
      }
      return taken ? std::string(message.string_value) : std::string();
    };

  publish("no");
  publish("yes");
  EXPECT_EQ(take(), "yes");

  rmw_subscription_content_filter_options_t got;
  ASSERT_EQ(rmw_subscription_get_content_filter(subscription, &allocator, &got), RMW_RET_OK) <<
    rmw_get_error_string().str;
  EXPECT_STREQ(got.filter_expression, "string_value = %0");
  ASSERT_EQ(got.expression_parameters.size, 1u);
  EXPECT_STREQ(got.expression_parameters.data[0], "'yes'");
  EXPECT_EQ(rmw_subscription_content_filter_options_fini(&got, &allocator), RMW_RET_OK);

  // An expression that is not one of the type: refused, nothing changes.
  ASSERT_EQ(
    rmw_subscription_content_filter_options_set(
      "no_such_field > 1", 0, nullptr, &allocator, &filter), RMW_RET_OK);
  EXPECT_EQ(rmw_subscription_set_content_filter(subscription, &filter), RMW_RET_ERROR);
  rmw_reset_error();
  EXPECT_TRUE(subscription->is_cft_enabled);

  // Another one.
  ASSERT_EQ(
    rmw_subscription_content_filter_options_set(
      "string_value LIKE 'n%'", 0, nullptr, &allocator, &filter), RMW_RET_OK);
  ASSERT_EQ(rmw_subscription_set_content_filter(subscription, &filter), RMW_RET_OK) <<
    rmw_get_error_string().str;
  publish("yes");
  publish("no");
  EXPECT_EQ(take(), "no");

  // None.
  ASSERT_EQ(
    rmw_subscription_content_filter_options_set("", 0, nullptr, &allocator, &filter),
    RMW_RET_OK);
  ASSERT_EQ(rmw_subscription_set_content_filter(subscription, &filter), RMW_RET_OK) <<
    rmw_get_error_string().str;
  EXPECT_FALSE(subscription->is_cft_enabled);
  EXPECT_NE(rmw_subscription_get_content_filter(subscription, &allocator, &got), RMW_RET_OK);
  rmw_reset_error();
  publish("anything");
  EXPECT_EQ(take(), "anything");

  EXPECT_EQ(rmw_subscription_content_filter_options_fini(&filter, &allocator), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_subscription(node, subscription), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_publisher(node, publisher), RMW_RET_OK);
}

// A publisher of another context with another type on the topic of a
// subscription: both are told by their incompatible type events.
TEST_F(Rmw, incompatible_type_events) {
  ASSERT_TRUE(rmw_event_type_is_supported(RMW_EVENT_SUBSCRIPTION_INCOMPATIBLE_TYPE));
  ASSERT_TRUE(rmw_event_type_is_supported(RMW_EVENT_PUBLISHER_INCOMPATIBLE_TYPE));
  rmw_subscription_options_t subscription_options = rmw_get_default_subscription_options();
  rmw_subscription_t * subscription = rmw_create_subscription(
    node, strings(), "/ns/two_types", &rmw_qos_profile_default, &subscription_options);
  ASSERT_NE(subscription, nullptr) << rmw_get_error_string().str;
  rmw_event_t subscription_event = rmw_get_zero_initialized_event();
  ASSERT_EQ(
    rmw_subscription_event_init(
      &subscription_event, subscription, RMW_EVENT_SUBSCRIPTION_INCOMPATIBLE_TYPE),
    RMW_RET_OK) << rmw_get_error_string().str;
  // Not an event of publishers.
  rmw_event_t wrong = rmw_get_zero_initialized_event();
  EXPECT_EQ(
    rmw_subscription_event_init(&wrong, subscription, RMW_EVENT_PUBLISHER_INCOMPATIBLE_TYPE),
    RMW_RET_UNSUPPORTED);
  rmw_reset_error();

  rmw_init_options_t other_options = rmw_get_zero_initialized_init_options();
  ASSERT_EQ(rmw_init_options_copy(&options, &other_options), RMW_RET_OK);
  rmw_context_t other_context = rmw_get_zero_initialized_context();
  ASSERT_EQ(rmw_init(&other_options, &other_context), RMW_RET_OK) << rmw_get_error_string().str;
  rmw_node_t * other_node = rmw_create_node(&other_context, "other", "/ns");
  ASSERT_NE(other_node, nullptr) << rmw_get_error_string().str;
  rmw_publisher_options_t publisher_options = rmw_get_default_publisher_options();
  rmw_publisher_t * publisher = rmw_create_publisher(
    other_node,
    rosidl_typesupport_cpp::get_message_type_support_handle<test_msgs::msg::BasicTypes>(),
    "/ns/two_types", &rmw_qos_profile_default, &publisher_options);
  ASSERT_NE(publisher, nullptr) << rmw_get_error_string().str;
  rmw_event_t publisher_event = rmw_get_zero_initialized_event();
  ASSERT_EQ(
    rmw_publisher_event_init(
      &publisher_event, publisher, RMW_EVENT_PUBLISHER_INCOMPATIBLE_TYPE),
    RMW_RET_OK) << rmw_get_error_string().str;

  for (rmw_event_t * event : {&subscription_event, &publisher_event}) {
    rmw_incompatible_type_status_t status{};
    bool taken = false;
    for (int i = 0; i < 1000 && status.total_count == 0; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      ASSERT_EQ(rmw_take_event(event, &status, &taken), RMW_RET_OK);
    }
    EXPECT_TRUE(taken);
    EXPECT_EQ(status.total_count, 1);
    EXPECT_EQ(status.total_count_change, 1);
    ASSERT_EQ(rmw_take_event(event, &status, &taken), RMW_RET_OK);
    EXPECT_EQ(status.total_count_change, 0);
  }
  // They never match.
  size_t matched = 1;
  ASSERT_EQ(rmw_subscription_count_matched_publishers(subscription, &matched), RMW_RET_OK);
  EXPECT_EQ(matched, 0u);

  EXPECT_EQ(rmw_event_fini(&publisher_event), RMW_RET_OK);
  EXPECT_EQ(rmw_event_fini(&subscription_event), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_publisher(other_node, publisher), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_node(other_node), RMW_RET_OK);
  EXPECT_EQ(rmw_shutdown(&other_context), RMW_RET_OK);
  EXPECT_EQ(rmw_context_fini(&other_context), RMW_RET_OK);
  EXPECT_EQ(rmw_init_options_fini(&other_options), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_subscription(node, subscription), RMW_RET_OK);
}

// Loaned messages: a type of a fixed size is built in the memory that is
// sent, and read there.
TEST_F(Rmw, loans) {
  using test_msgs::msg::BasicTypes;
  const rosidl_message_type_support_t * basic =
    rosidl_typesupport_cpp::get_message_type_support_handle<BasicTypes>();
  rmw_publisher_options_t publisher_options = rmw_get_default_publisher_options();
  rmw_subscription_options_t subscription_options = rmw_get_default_subscription_options();

  // Not a type with strings.
  rmw_publisher_t * of_strings = rmw_create_publisher(
    node, strings(), "/ns/not_loaned", &rmw_qos_profile_default, &publisher_options);
  ASSERT_NE(of_strings, nullptr) << rmw_get_error_string().str;
  EXPECT_FALSE(of_strings->can_loan_messages);
  void * message = nullptr;
  EXPECT_EQ(rmw_borrow_loaned_message(of_strings, strings(), &message), RMW_RET_UNSUPPORTED);
  rmw_reset_error();
  EXPECT_EQ(message, nullptr);
  EXPECT_EQ(rmw_destroy_publisher(node, of_strings), RMW_RET_OK);

  // A subscription of this context and one of another.
  rmw_init_options_t other_options = rmw_get_zero_initialized_init_options();
  ASSERT_EQ(rmw_init_options_copy(&options, &other_options), RMW_RET_OK);
  rmw_context_t other_context = rmw_get_zero_initialized_context();
  ASSERT_EQ(rmw_init(&other_options, &other_context), RMW_RET_OK) << rmw_get_error_string().str;
  rmw_node_t * other_node = rmw_create_node(&other_context, "other", "/ns");
  ASSERT_NE(other_node, nullptr) << rmw_get_error_string().str;
  rmw_publisher_t * publisher = rmw_create_publisher(
    node, basic, "/ns/loans", &rmw_qos_profile_default, &publisher_options);
  ASSERT_NE(publisher, nullptr) << rmw_get_error_string().str;
  EXPECT_TRUE(publisher->can_loan_messages);
  rmw_subscription_t * here = rmw_create_subscription(
    node, basic, "/ns/loans", &rmw_qos_profile_default, &subscription_options);
  ASSERT_NE(here, nullptr) << rmw_get_error_string().str;
  rmw_subscription_t * there = rmw_create_subscription(
    other_node, basic, "/ns/loans", &rmw_qos_profile_default, &subscription_options);
  ASSERT_NE(there, nullptr) << rmw_get_error_string().str;
  EXPECT_TRUE(here->can_loan_messages);
  EXPECT_TRUE(there->can_loan_messages);
  size_t matched = 0;
  for (int i = 0; i < 1000 && matched < 2; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ASSERT_EQ(rmw_publisher_count_matched_subscriptions(publisher, &matched), RMW_RET_OK);
  }
  ASSERT_EQ(matched, 2u);

  // A loan given back.
  ASSERT_EQ(rmw_borrow_loaned_message(publisher, basic, &message), RMW_RET_OK) <<
    rmw_get_error_string().str;
  ASSERT_NE(message, nullptr);
  EXPECT_EQ(rmw_borrow_loaned_message(publisher, basic, &message), RMW_RET_INVALID_ARGUMENT);
  rmw_reset_error();
  EXPECT_EQ(rmw_return_loaned_message_from_publisher(publisher, message), RMW_RET_OK);
  EXPECT_EQ(rmw_return_loaned_message_from_publisher(publisher, message), RMW_RET_ERROR);
  rmw_reset_error();

  auto fill = [](BasicTypes & m, int32_t n) {
      m.bool_value = true;
      m.byte_value = 2;
      m.char_value = 3;
      m.float32_value = 4.5f;
      m.float64_value = -6.25;
      m.int8_value = -7;
      m.uint8_value = 8;
      m.int16_value = -9;
      m.uint16_value = 10;
      m.int32_value = n;
      m.uint32_value = 12;
      m.int64_value = -13;
      m.uint64_value = 0x0102030405060708u;
    };
  BasicTypes expected;
  // A loan published, and after it a message that was not lent.
  message = nullptr;
  ASSERT_EQ(rmw_borrow_loaned_message(publisher, basic, &message), RMW_RET_OK);
  fill(*static_cast<BasicTypes *>(message), 1);
  ASSERT_EQ(rmw_publish_loaned_message(publisher, message, nullptr), RMW_RET_OK) <<
    rmw_get_error_string().str;
  // The loan is over.
  EXPECT_EQ(rmw_publish_loaned_message(publisher, message, nullptr), RMW_RET_ERROR);
  rmw_reset_error();
  fill(expected, 2);
  ASSERT_EQ(rmw_publish(publisher, &expected, nullptr), RMW_RET_OK);
  message = nullptr;
  ASSERT_EQ(rmw_borrow_loaned_message(publisher, basic, &message), RMW_RET_OK);
  fill(*static_cast<BasicTypes *>(message), 3);
  ASSERT_EQ(rmw_publish_loaned_message(publisher, message, nullptr), RMW_RET_OK);

  for (rmw_subscription_t * subscription : {here, there}) {
    // The first two are lent, the third is taken as a copy.
    void * held[2] = {nullptr, nullptr};
    for (int32_t n = 1; n <= 2; ++n) {
      void * & taken_message = held[n - 1];
      bool taken = false;
      rmw_message_info_t info = rmw_get_zero_initialized_message_info();
      for (int i = 0; i < 1000 && !taken; ++i) {
        ASSERT_EQ(
          rmw_take_loaned_message_with_info(subscription, &taken_message, &taken, &info, nullptr),
          RMW_RET_OK) << rmw_get_error_string().str;
        if (!taken) {
          EXPECT_EQ(taken_message, nullptr);
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
      }
      ASSERT_TRUE(taken);
      ASSERT_NE(taken_message, nullptr);
      fill(expected, n);
      EXPECT_EQ(*static_cast<BasicTypes *>(taken_message), expected);
      EXPECT_GT(info.source_timestamp, 0);
      // Not into a message already lent.
      EXPECT_EQ(
        rmw_take_loaned_message(subscription, &taken_message, &taken, nullptr),
        RMW_RET_INVALID_ARGUMENT);
      rmw_reset_error();
    }
    BasicTypes copy;
    bool taken = false;
    for (int i = 0; i < 1000 && !taken; ++i) {
      ASSERT_EQ(rmw_take(subscription, &copy, &taken, nullptr), RMW_RET_OK);
      if (!taken) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
    }
    ASSERT_TRUE(taken);
    fill(expected, 3);
    EXPECT_EQ(copy, expected);
    // Both loans are held until given back, once.
    fill(expected, 1);
    EXPECT_EQ(*static_cast<BasicTypes *>(held[0]), expected);
    for (void * one : held) {
      EXPECT_EQ(rmw_return_loaned_message_from_subscription(subscription, one), RMW_RET_OK);
      EXPECT_EQ(rmw_return_loaned_message_from_subscription(subscription, one), RMW_RET_ERROR);
      rmw_reset_error();
    }
    // Nothing more.
    void * none = nullptr;
    EXPECT_EQ(rmw_take_loaned_message(subscription, &none, &taken, nullptr), RMW_RET_OK);
    EXPECT_FALSE(taken);
    EXPECT_EQ(none, nullptr);
  }

  EXPECT_EQ(rmw_destroy_subscription(other_node, there), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_subscription(node, here), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_publisher(node, publisher), RMW_RET_OK);
  EXPECT_EQ(rmw_destroy_node(other_node), RMW_RET_OK);
  EXPECT_EQ(rmw_shutdown(&other_context), RMW_RET_OK);
  EXPECT_EQ(rmw_context_fini(&other_context), RMW_RET_OK);
  EXPECT_EQ(rmw_init_options_fini(&other_options), RMW_RET_OK);
}
