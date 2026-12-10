# rmw_rustorb

The ROS 2 middleware interface (rmw) implemented with
[rustorb-dds](https://github.com/rustorb/rustorb-dds), a DDS written in Rust.

**Status: topics, services, actions and QoS events work.** Nodes written
with rclcpp and rclpy, as they are made by default (with their parameter
services and their type description service), talk to each other with
rmw_rustorb on both sides and with rmw_fastrtps_cpp on either side:
topics, services, parameters and actions. The `ros2` command line tools
run with it (`ros2 topic`, `service`, `param`, `node`, `action`). The plan
and the progress are in
[rustorb/rustorb-dds#157](https://github.com/rustorb/rustorb-dds/issues/157).

| | |
| --- | --- |
| Init, contexts, nodes | yes (discovery range and static peers are not applied yet) |
| Security (SROS 2) | yes: DDS Security with the files of the enclave of an SROS 2 keystore, with `ROS_SECURITY_ENABLE`, `ROS_SECURITY_KEYSTORE` and `ROS_SECURITY_STRATEGY` as with the other rmw implementations, and with them (tested with rmw_fastrtps_cpp) |
| Publishers, subscriptions | yes: messages and serialized messages, QoS (reliability, durability, history, deadline, lifespan, liveliness) |
| Wait sets, guard conditions | yes; the callback for new messages too |
| Serialization (`rmw_serialize`, `rmw_deserialize`) | yes |
| Graph | yes: the nodes with their enclaves, the names and types of topics and services (of one node too), how many publishers, subscriptions, servers and clients, who publishes and subscribes to a topic and who serves and calls a service (Lyrical) with the QoS (the history only of this context's own endpoints: DDS discovery does not tell it), the graph guard condition |
| Services, clients | yes: requests and responses with their sequence numbers and timestamps, `rmw_service_server_is_available`, the callbacks for new requests and responses; and so parameters and actions |
| Events | yes: deadline missed, liveliness lost and changed, incompatible QoS, matched, message lost, incompatible type (told to every publisher and subscription of the topic in the context, when another context has the topic with another type), with their callbacks |
| Content filters | yes: given with the subscription, or set, changed and removed later; an expression as of a DDS content filtered topic, which the subscription applies to what it receives |
| Loaned messages | yes, for the types of a fixed size whose message in memory is its CDR (numbers, arrays of them, messages of such; `can_loan_messages` tells): a publisher lends a message in shared memory, where the subscriptions of rmw_rustorb on the host read it in place, with no serialization and no copy; to others, and without shared memory or with security, it is sent as any message |
| Network flow endpoints, dynamic messages, allocations | no |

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
git clone -b 0.1.0 https://github.com/rustorb/rmw_rustorb src/rmw_rustorb
source /opt/ros/jazzy/setup.bash
colcon build
colcon test   # needs test_msgs (ros-jazzy-test-msgs)
```

Then, with any ROS 2 program:

```sh
source install/setup.bash
export RMW_IMPLEMENTATION=rmw_rustorb
ros2 node list
```

Requests sent faster than they are served are kept up to the depth of the
QoS of the service (10 by default), as with the other rmw implementations
on DDS: beyond it the oldest may be dropped.

The tests ROS 2 has for every rmw implementation
([test_rmw_implementation](https://github.com/ros2/rmw_implementation/tree/rolling/test_rmw_implementation))
pass with rmw_rustorb on Jazzy and Lyrical; CI runs them. rosbag2 records and plays
with it (`test/bag.sh`). To run them, build
that package of the branch of the distribution in a shell where
`install/setup.bash` of the workspace above is sourced, and run
`ctest -R __rmw_rustorb` in its build directory.

## How it is written

From the public headers of rmw, the ROS 2 documents and what ROS 2 puts on
DDS, seen from outside. No code of another rmw implementation is used.

## License

MIT or Apache-2.0, at your option.
