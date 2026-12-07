// An offerer and a requester with rclcpp, for the tests of the events
// with one rmw implementation or another (test/events.sh).
//
//   events offer     a node /offerer with a best-effort publisher on
//                    /events (liveliness lease 2 s). It passes when a
//                    subscription that asks for more was found
//                    (incompatible QoS), one was matched, and that one
//                    went away again.
//   events request   a node /requester with a reliable subscription to
//                    /events, which does not fit, and a best-effort one.
//                    It passes when the first was told of the
//                    incompatible QoS, and the second was matched, saw
//                    its publisher alive and got a message; then it goes.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>

#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/string.hpp"

using namespace std::chrono_literals;

namespace
{

rclcpp::QoS best_effort()
{
  return rclcpp::QoS(10).best_effort().liveliness_lease_duration(2s);
}

// Spins until `done` or 40 s; whether it was done.
template<typename Done>
bool spin_until(rclcpp::Node::SharedPtr node, Done done)
{
  rclcpp::executors::SingleThreadedExecutor executor;
  executor.add_node(node);
  auto end = std::chrono::steady_clock::now() + 40s;
  while (rclcpp::ok() && !done() && std::chrono::steady_clock::now() < end) {
    executor.spin_once(50ms);
  }
  return done();
}

int offer()
{
  auto node = std::make_shared<rclcpp::Node>("offerer");
  std::atomic<int> incompatible{0};
  std::atomic<int> matched{0};
  std::atomic<int> left{0};
  rclcpp::PublisherOptions options;
  options.event_callbacks.incompatible_qos_callback =
    [&](rclcpp::QOSOfferedIncompatibleQoSInfo & info) {
      if (info.last_policy_kind == RMW_QOS_POLICY_RELIABILITY) {
        incompatible += info.total_count_change;
      }
    };
  options.event_callbacks.matched_callback =
    [&](rclcpp::MatchedInfo & info) {
      if (info.current_count_change > 0) {
        matched += info.current_count_change;
      } else {
        left -= info.current_count_change;
      }
    };
  auto publisher = node->create_publisher<std_msgs::msg::String>(
    "events", best_effort(), options);
  auto timer = node->create_wall_timer(
    100ms, [&]() {
      std_msgs::msg::String message;
      message.data = "event";
      publisher->publish(message);
    });
  bool done = spin_until(node, [&]() {return incompatible >= 1 && matched >= 1 && left >= 1;});
  std::printf(
    "offerer: incompatible %d, matched %d, left %d\n", incompatible.load(), matched.load(),
    left.load());
  return done ? 0 : 1;
}

int request()
{
  auto node = std::make_shared<rclcpp::Node>("requester");
  std::atomic<int> incompatible{0};
  std::atomic<int> matched{0};
  std::atomic<int> alive{0};
  std::atomic<int> messages{0};
  rclcpp::SubscriptionOptions strict_options;
  strict_options.event_callbacks.incompatible_qos_callback =
    [&](rclcpp::QOSRequestedIncompatibleQoSInfo & info) {
      if (info.last_policy_kind == RMW_QOS_POLICY_RELIABILITY) {
        incompatible += info.total_count_change;
      }
    };
  auto strict = node->create_subscription<std_msgs::msg::String>(
    "events", rclcpp::QoS(10).reliable(),
    [](const std_msgs::msg::String &) {
      std::fprintf(stderr, "requester: a message on the subscription that does not fit\n");
    }, strict_options);
  rclcpp::SubscriptionOptions options;
  options.event_callbacks.matched_callback =
    [&](rclcpp::MatchedInfo & info) {
      if (info.current_count_change > 0) {
        matched += info.current_count_change;
      }
    };
  options.event_callbacks.liveliness_callback =
    [&](rclcpp::QOSLivelinessChangedInfo & info) {
      if (info.alive_count > 0) {
        alive = info.alive_count;
      }
    };
  auto subscription = node->create_subscription<std_msgs::msg::String>(
    "events", best_effort(),
    [&](const std_msgs::msg::String &) {++messages;}, options);
  bool done = spin_until(
    node, [&]() {return incompatible >= 1 && matched >= 1 && alive >= 1 && messages >= 1;});
  std::printf(
    "requester: incompatible %d, matched %d, alive %d, messages %d\n", incompatible.load(),
    matched.load(), alive.load(), messages.load());
  return done ? 0 : 1;
}

}  // namespace

int main(int argc, char ** argv)
{
  rclcpp::init(argc, argv);
  int result = 2;
  std::string what = argc == 2 ? argv[1] : "";
  if (what == "offer") {
    result = offer();
  } else if (what == "request") {
    result = request();
  } else {
    std::fprintf(stderr, "usage: events offer | events request\n");
  }
  rclcpp::shutdown();
  return result;
}
