// Two programs with rclcpp that look at the graph, for the tests that
// run them with one rmw implementation or another (test/graph.sh):
//
//   graph host   a node /demo/host that publishes /demo/chatter and
//                subscribes to /numbers; once it has the viewer in its
//                graph it publishes /seen, and it stays until the viewer
//                is gone
//   graph view   a node /viewer that waits until the graph tells all of
//                the host (it says what is missing when it does not),
//                and then until /seen has a publisher
//
// The nodes have no services (parameters, type description): rmw_rustorb
// has none yet.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "rclcpp/rclcpp.hpp"
#include "rosidl_typesupport_cpp/message_type_support.hpp"
#include "std_msgs/msg/int32.hpp"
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

bool has_node(rclcpp::Node & node, const std::string & name, const std::string & namespace_)
{
  for (const auto & n : node.get_node_graph_interface()->get_node_names_and_namespaces()) {
    if (n.first == name && n.second == namespace_) {
      return true;
    }
  }
  return false;
}

// Waits until `done`, looking again each time the graph changes.
bool until(rclcpp::Node & node, std::chrono::seconds limit, const std::function<bool()> & done)
{
  auto end = std::chrono::steady_clock::now() + limit;
  auto event = node.get_graph_event();
  while (rclcpp::ok() && std::chrono::steady_clock::now() < end) {
    if (done()) {
      return true;
    }
    // The change of the graph wakes it; the time is for an rmw that
    // tells late.
    node.wait_for_graph_change(event, 200ms);
    event->check_and_clear();
  }
  return done();
}

int host()
{
  auto node = std::make_shared<rclcpp::Node>("host", "/demo", options());
  rclcpp::QoS qos(7);
  qos.transient_local().deadline(std::chrono::seconds(5));
  auto publisher = node->create_publisher<std_msgs::msg::String>("chatter", qos);
  auto subscription = node->create_subscription<std_msgs::msg::Int32>(
    "/numbers", rclcpp::SensorDataQoS(), [](const std_msgs::msg::Int32 &) {});
  if (!until(*node, 60s, [&] {return has_node(*node, "viewer", "/");})) {
    std::fprintf(stderr, "host: no viewer in 60 s\n");
    return 1;
  }
  // Tells the viewer that it was seen: it waits for this before it goes.
  auto seen = node->create_publisher<std_msgs::msg::Int32>("/seen", 1);
  if (!until(*node, 60s, [&] {return !has_node(*node, "viewer", "/");})) {
    std::fprintf(stderr, "host: the viewer is still in the graph after 60 s\n");
    return 1;
  }
  std::printf("host: the viewer came and went\n");
  return 0;
}

// What the graph does not tell yet of the host; empty when all is there.
std::string missing(rclcpp::Node & node)
{
  auto graph = node.get_node_graph_interface();
  bool found = false;
  for (const auto & n : graph->get_node_names_with_enclaves()) {
    if (std::get<0>(n) == "host" && std::get<1>(n) == "/demo") {
      if (std::get<2>(n) != "/") {
        return "the enclave of /demo/host is '" + std::get<2>(n) + "'";
      }
      found = true;
    }
  }
  if (!found) {
    return "no node /demo/host";
  }
  if (!has_node(node, "viewer", "/")) {
    return "no node /viewer (itself)";
  }

  auto topics = graph->get_topic_names_and_types();
  if (topics["/demo/chatter"] != std::vector<std::string>{"std_msgs/msg/String"}) {
    return "no topic /demo/chatter of std_msgs/msg/String";
  }
  if (topics["/numbers"] != std::vector<std::string>{"std_msgs/msg/Int32"}) {
    return "no topic /numbers of std_msgs/msg/Int32";
  }
  if (graph->count_publishers("/demo/chatter") != 1) {
    return "not one publisher of /demo/chatter";
  }
  if (graph->count_subscribers("/numbers") != 1) {
    return "not one subscription to /numbers";
  }
  if (graph->count_subscribers("/demo/chatter") != 0) {
    return "a subscription to /demo/chatter";
  }

  try {
    auto published = graph->get_publisher_names_and_types_by_node("host", "/demo");
    // It publishes /rosout too, as every node of rclcpp.
    if (published["/demo/chatter"] != std::vector<std::string>{"std_msgs/msg/String"} ||
      published.count("/numbers") != 0)
    {
      return "/demo/host does not publish /demo/chatter, or publishes /numbers";
    }
    auto subscribed = graph->get_subscriber_names_and_types_by_node("host", "/demo");
    if (subscribed["/numbers"] != std::vector<std::string>{"std_msgs/msg/Int32"} ||
      subscribed.count("/demo/chatter") != 0)
    {
      return "/demo/host does not subscribe to /numbers, or subscribes to /demo/chatter";
    }
  } catch (const std::exception & e) {
    return std::string("the topics of /demo/host: ") + e.what();
  }

  auto publishers = graph->get_publishers_info_by_topic("/demo/chatter");
  if (publishers.size() != 1) {
    return "not one publisher info of /demo/chatter";
  }
  const auto & p = publishers[0];
  if (p.node_name() != "host" || p.node_namespace() != "/demo") {
    return "the publisher of /demo/chatter is of " + p.node_namespace() + " " + p.node_name();
  }
  if (p.topic_type() != "std_msgs/msg/String") {
    return "the publisher of /demo/chatter has type " + p.topic_type();
  }
  if (p.endpoint_type() != rclcpp::EndpointType::Publisher) {
    return "the publisher of /demo/chatter is not a publisher";
  }
  auto support = rosidl_typesupport_cpp::get_message_type_support_handle<std_msgs::msg::String>();
  const rosidl_type_hash_t * hash = support->get_type_hash_func(support);
  if (p.topic_type_hash().version != hash->version ||
    std::memcmp(p.topic_type_hash().value, hash->value, sizeof(hash->value)) != 0)
  {
    return "the publisher of /demo/chatter has another type hash";
  }
  const auto & pq = p.qos_profile().get_rmw_qos_profile();
  if (pq.reliability != RMW_QOS_POLICY_RELIABILITY_RELIABLE ||
    pq.durability != RMW_QOS_POLICY_DURABILITY_TRANSIENT_LOCAL)
  {
    return "the publisher of /demo/chatter is not reliable and transient local";
  }
  if (pq.deadline.sec != 5 || pq.deadline.nsec != 0) {
    return "the publisher of /demo/chatter has a deadline of " +
           std::to_string(pq.deadline.sec) + " s";
  }
  if (pq.liveliness != RMW_QOS_POLICY_LIVELINESS_AUTOMATIC) {
    return "the publisher of /demo/chatter has not automatic liveliness";
  }

  auto subscriptions = graph->get_subscriptions_info_by_topic("/numbers");
  if (subscriptions.size() != 1) {
    return "not one subscription info of /numbers";
  }
  const auto & s = subscriptions[0];
  if (s.node_name() != "host" || s.node_namespace() != "/demo" ||
    s.topic_type() != "std_msgs/msg/Int32" ||
    s.endpoint_type() != rclcpp::EndpointType::Subscription)
  {
    return "the subscription to /numbers is not that of /demo/host";
  }
  const auto & sq = s.qos_profile().get_rmw_qos_profile();
  if (sq.reliability != RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT ||
    sq.durability != RMW_QOS_POLICY_DURABILITY_VOLATILE)
  {
    return "the subscription to /numbers is not best effort and volatile";
  }
  return "";
}

int view()
{
  auto node = std::make_shared<rclcpp::Node>("viewer", options());
  std::string last;
  if (!until(*node, 30s, [&] {last = missing(*node); return last.empty();})) {
    std::fprintf(stderr, "viewer: after 30 s: %s\n", last.c_str());
    return 1;
  }
  // The host makes /seen once it has this node in its graph: a change of
  // the graph after the first look.
  auto graph = node->get_node_graph_interface();
  if (!until(*node, 30s, [&] {return graph->count_publishers("/seen") == 1;})) {
    std::fprintf(stderr, "viewer: the host did not say in 30 s that it saw this node\n");
    return 1;
  }
  // A node the graph does not have.
  try {
    node->get_node_graph_interface()->get_publisher_names_and_types_by_node("nobody", "/");
    std::fprintf(stderr, "viewer: the topics of a node that is not there were given\n");
    return 1;
  } catch (const std::exception &) {
  }
  std::printf("viewer: the graph tells all of the host\n");
  return 0;
}

}  // namespace

int main(int argc, char ** argv)
{
  rclcpp::init(argc, argv);
  int result = 2;
  if (argc == 2) {
    std::string what = argv[1];
    if (what == "host") {
      result = host();
    } else if (what == "view") {
      result = view();
    }
  }
  if (result == 2) {
    std::fprintf(stderr, "usage: graph host|view\n");
  }
  rclcpp::shutdown();
  return result;
}
