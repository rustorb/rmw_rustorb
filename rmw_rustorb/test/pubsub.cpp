// A talker and a listener with rclcpp, for the tests that run them with
// one rmw implementation or another (test/pubsub.sh):
//
//   pubsub talk <count> [seconds]    publishes <count> strings on
//                                    /chatter, once a listener is there
//                                    (waited for 30 s, or <seconds>)
//   pubsub listen <count> [seconds]  takes <count> strings, and checks
//                                    them (waited for 60 s, or <seconds>)
//
// The nodes have no services (parameters, type description): rmw_rustorb
// has none yet.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "rclcpp/rclcpp.hpp"
#include "std_msgs/msg/string.hpp"

using namespace std::chrono_literals;

namespace
{

rclcpp::NodeOptions options()
{
  return rclcpp::NodeOptions()
         .start_parameter_services(false)
         .start_parameter_event_publisher(false)
         .parameter_overrides({{"start_type_description_service", false}});
}

std::string text(size_t i)
{
  return "Hello World: " + std::to_string(i);
}

int talk(size_t count, std::chrono::seconds wait)
{
  auto node = std::make_shared<rclcpp::Node>("talker", options());
  auto publisher = node->create_publisher<std_msgs::msg::String>("chatter", 10);
  auto end = std::chrono::steady_clock::now() + wait;
  while (publisher->get_subscription_count() == 0) {
    if (std::chrono::steady_clock::now() > end) {
      std::fprintf(stderr, "talker: no listener in %ld s\n", static_cast<long>(wait.count()));
      return 1;
    }
    std::this_thread::sleep_for(20ms);
  }
  for (size_t i = 0; i < count; ++i) {
    std_msgs::msg::String message;
    message.data = text(i);
    publisher->publish(message);
    std::this_thread::sleep_for(10ms);
  }
  if (!publisher->wait_for_all_acked(20s)) {
    std::fprintf(stderr, "talker: not all acknowledged in 20 s\n");
    return 1;
  }
  std::printf("talker: published %zu\n", count);
  return 0;
}

int listen(size_t count, std::chrono::seconds wait)
{
  auto node = std::make_shared<rclcpp::Node>("listener", options());
  size_t taken = 0;
  bool wrong = false;
  auto subscription = node->create_subscription<std_msgs::msg::String>(
    "chatter", 10,
    [&](const std_msgs::msg::String & message) {
      if (message.data != text(taken)) {
        std::fprintf(
          stderr, "listener: message %zu is '%s'\n", taken, message.data.c_str());
        wrong = true;
      }
      ++taken;
    });
  rclcpp::executors::SingleThreadedExecutor executor;
  executor.add_node(node);
  auto end = std::chrono::steady_clock::now() + wait;
  while (rclcpp::ok() && taken < count && std::chrono::steady_clock::now() < end) {
    executor.spin_once(100ms);
  }
  if (taken < count || wrong) {
    std::fprintf(stderr, "listener: %zu of %zu taken\n", taken, count);
    return 1;
  }
  std::printf("listener: took %zu\n", taken);
  return 0;
}

}  // namespace

int main(int argc, char ** argv)
{
  rclcpp::init(argc, argv);
  int result = 2;
  if (argc == 3 || argc == 4) {
    size_t count = std::strtoul(argv[2], nullptr, 10);
    std::string what = argv[1];
    std::chrono::seconds wait(argc == 4 ? std::strtol(argv[3], nullptr, 10) : 0);
    if (what == "talk") {
      result = talk(count, argc == 4 ? wait : 30s);
    } else if (what == "listen") {
      result = listen(count, argc == 4 ? wait : 60s);
    }
  }
  if (result == 2) {
    std::fprintf(stderr, "usage: pubsub talk|listen <count> [seconds]\n");
  }
  rclcpp::shutdown();
  return result;
}
