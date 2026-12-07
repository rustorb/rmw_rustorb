# rmw_rustorb

The ROS 2 middleware interface (rmw) implemented with
[rustorb-dds](https://github.com/rustorb/rustorb-dds), a DDS written in Rust.

**Status: publishers and subscriptions work; the rest is to come.** A
talker and a listener written with rclcpp exchange messages with
rmw_rustorb on both sides, and with rmw_fastrtps_cpp on either side. There
are no services or clients yet, so a node must be made without them (no
parameter services, no type description service), and the `ros2` command
line tools, which make nodes with services, do not run with it yet. The
plan and the progress are in
[rustorb/rustorb-dds#157](https://github.com/rustorb/rustorb-dds/issues/157).

| | |
| --- | --- |
| Init, contexts, nodes | yes (security options, discovery range and static peers are not applied yet) |
| Publishers, subscriptions | yes: messages and serialized messages, QoS (reliability, durability, history, deadline, lifespan, liveliness) |
| Wait sets, guard conditions | yes; the callback for new messages too |
| Serialization (`rmw_serialize`, `rmw_deserialize`) | yes |
| Graph | yes: the nodes with their enclaves, the names and types of topics and services (of one node too), how many publishers, subscriptions, servers and clients, who publishes and subscribes to a topic with the QoS (the history only of this context's own endpoints: DDS discovery does not tell it), the graph guard condition. Not yet: the servers and clients of a service (`rmw_get_servers_info_by_service`, Lyrical) |
| Services, clients | not yet |
| Events (QoS events, matched) | not yet |
| Content filters | no: every message is given, and rcl is told |
| Loaned messages, network flow endpoints, dynamic messages | no |

## Layout

| Path | What |
| --- | --- |
| `rmw_rustorb/` | The ament package: the `rmw_*` functions, in C++ |
| `rmw_rustorb/core/` | The core, the Rust crate `rustorb-dds-rmw`: a static library the package links |

The messages are converted with the introspection type supports
(`rosidl_typesupport_introspection_c` and `_cpp`): the package reads the
description of a type once, and the core converts its messages, C structs
and C++ objects alike. The serialized form is plain CDR (XCDR1), as the
other rmw implementations on DDS send it; the tests check that
rmw_fastrtps_cpp, when it is installed, reads what rmw_rustorb writes and
the reverse (`test/test_serialize.cpp`).

Seen from that comparison and worth knowing: a `wstring` of ROS 2 is not
the `wstring` of DDS-XTypes on the wire. It is the number of UTF-16 code
units followed by each unit as a 4-octet integer.

## Build

ROS 2 Jazzy or Lyrical, and Rust 1.89 or later (`rustup`).

```sh
mkdir -p ws/src && cd ws
git clone https://github.com/rustorb/rmw_rustorb src/rmw_rustorb
source /opt/ros/jazzy/setup.bash
colcon build
colcon test   # needs test_msgs (ros-jazzy-test-msgs)
```

A node without services, with rclcpp:

```cpp
auto node = std::make_shared<rclcpp::Node>(
  "talker",
  rclcpp::NodeOptions()
  .start_parameter_services(false)
  .start_parameter_event_publisher(false)
  .parameter_overrides({{"start_type_description_service", false}}));
source install/setup.bash
export RMW_IMPLEMENTATION=rmw_rustorb
```

## How it is written

From the public headers of rmw, the ROS 2 documents and what ROS 2 puts on
DDS, seen from outside. No code of another rmw implementation is used.

## License

MIT or Apache-2.0, at your option.
