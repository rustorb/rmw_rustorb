// A server and a caller with rclcpp, for the tests that run them with
// one rmw implementation or another (test/service.sh). Both are nodes
// as rclcpp makes them by default, with their parameter services and
// their type description service.
//
//   service serve          a node /server with the service /double
//                          (test_msgs/srv/BasicTypes: the response is
//                          the request with its numbers doubled) and a
//                          parameter `scale`; it stays until the caller
//                          has come and gone
//   service call <count>   a node /caller that calls /double <count>
//                          times, then reads and sets `scale` of the
//                          server through its parameter services

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "rclcpp/rclcpp.hpp"
#include "test_msgs/srv/basic_types.hpp"

using namespace std::chrono_literals;
using test_msgs::srv::BasicTypes;

namespace
{

bool has_node(rclcpp::Node & node, const std::string & name)
{
  for (const auto & n : node.get_node_names()) {
    if (n == "/" + name) {
      return true;
    }
  }
  return false;
}

int serve()
{
  auto node = std::make_shared<rclcpp::Node>("server");
  node->declare_parameter("scale", 2);
  size_t served = 0;
  auto service = node->create_service<BasicTypes>(
    "double",
    [&](const BasicTypes::Request::SharedPtr request, BasicTypes::Response::SharedPtr response) {
      response->bool_value = !request->bool_value;
      response->int64_value = request->int64_value * 2;
      response->float64_value = request->float64_value * 2;
      response->string_value = request->string_value + request->string_value;
      ++served;
    });
  rclcpp::executors::SingleThreadedExecutor executor;
  executor.add_node(node);
  bool came = false;
  auto end = std::chrono::steady_clock::now() + 90s;
  while (rclcpp::ok() && std::chrono::steady_clock::now() < end) {
    executor.spin_once(50ms);
    if (!rclcpp::ok()) {
      break;
    }
    bool there = has_node(*node, "caller");
    if (came && !there) {
      int scale = static_cast<int>(node->get_parameter("scale").as_int());
      std::printf("server: served %zu, scale is %d\n", served, scale);
      // The caller set it.
      return served > 0 && scale == 3 ? 0 : 1;
    }
    came = came || there;
  }
  std::fprintf(
    stderr, "server: the caller %s in 90 s (served %zu)\n",
    came ? "did not go" : "did not come", served);
  return 1;
}

int call(size_t count)
{
  auto node = std::make_shared<rclcpp::Node>("caller");
  auto client = node->create_client<BasicTypes>("double");
  if (!client->wait_for_service(30s)) {
    std::fprintf(stderr, "caller: no service /double in 30 s\n");
    return 1;
  }
  rclcpp::executors::SingleThreadedExecutor executor;
  executor.add_node(node);

  // All the requests first, then the responses: each must answer its own
  // request.
  std::vector<rclcpp::Client<BasicTypes>::FutureAndRequestId> futures;
  for (size_t i = 0; i < count; ++i) {
    auto request = std::make_shared<BasicTypes::Request>();
    request->bool_value = i % 2 == 0;
    request->int64_value = static_cast<int64_t>(i) - 3;
    request->float64_value = 0.25 * static_cast<double>(i);
    request->string_value = "ask " + std::to_string(i);
    futures.push_back(client->async_send_request(request));
  }
  for (size_t i = 0; i < count; ++i) {
    if (executor.spin_until_future_complete(futures[i], 30s) !=
      rclcpp::FutureReturnCode::SUCCESS)
    {
      std::fprintf(stderr, "caller: no response to request %zu in 30 s\n", i);
      return 1;
    }
    auto response = futures[i].get();
    std::string twice = "ask " + std::to_string(i) + "ask " + std::to_string(i);
    if (response->bool_value != (i % 2 != 0) ||
      response->int64_value != (static_cast<int64_t>(i) - 3) * 2 ||
      response->float64_value != 0.5 * static_cast<double>(i) ||
      response->string_value != twice)
    {
      std::fprintf(
        stderr, "caller: the response to request %zu is of another: '%s'\n", i,
        response->string_value.c_str());
      return 1;
    }
  }

  // The parameter of the server, through its parameter services.
  auto parameters = std::make_shared<rclcpp::AsyncParametersClient>(node, "server");
  if (!parameters->wait_for_service(30s)) {
    std::fprintf(stderr, "caller: no parameter services of /server in 30 s\n");
    return 1;
  }
  auto got = parameters->get_parameters({"scale"});
  if (executor.spin_until_future_complete(got, 30s) != rclcpp::FutureReturnCode::SUCCESS) {
    std::fprintf(stderr, "caller: no answer to get_parameters in 30 s\n");
    return 1;
  }
  auto values = got.get();
  if (values.size() != 1 || values[0].as_int() != 2) {
    std::fprintf(stderr, "caller: scale of /server is not 2\n");
    return 1;
  }
  auto set = parameters->set_parameters({rclcpp::Parameter("scale", 3)});
  if (executor.spin_until_future_complete(set, 30s) != rclcpp::FutureReturnCode::SUCCESS) {
    std::fprintf(stderr, "caller: no answer to set_parameters in 30 s\n");
    return 1;
  }
  auto results = set.get();
  if (results.size() != 1 || !results[0].successful) {
    std::fprintf(stderr, "caller: scale of /server was not set\n");
    return 1;
  }
  std::printf("caller: %zu calls answered, scale read and set\n", count);
  return 0;
}

}  // namespace

int main(int argc, char ** argv)
{
  rclcpp::init(argc, argv);
  int result = 2;
  std::string what = argc > 1 ? argv[1] : "";
  if (what == "serve" && argc == 2) {
    result = serve();
  } else if (what == "call" && argc == 3) {
    result = call(std::strtoul(argv[2], nullptr, 10));
  }
  if (result == 2) {
    std::fprintf(stderr, "usage: service serve | service call <count>\n");
  }
  rclcpp::shutdown();
  return result;
}
