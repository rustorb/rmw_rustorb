^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
Changelog for package rmw_rustorb
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

0.1.0 (2026-12-08)
------------------
* The first release, for ROS 2 Jazzy and Lyrical, with rustorb-dds 0.5.0.
* Contexts, nodes, publishers and subscriptions of any message type
  (C and C++, by the introspection type supports), serialized messages,
  the QoS policies of ROS 2, wait sets and guard conditions.
* The graph, services and clients (and so parameters and actions),
  QoS events, content filters, security (SROS 2), loaned messages for
  the types of a fixed size.
* Tested with rmw_fastrtps_cpp in both directions, with
  test_rmw_implementation and with the tests of rcl and rclcpp;
  measured against rmw_fastrtps_cpp and rmw_cyclonedds_cpp (``bench/``).
* Not yet: network flow endpoints, dynamic messages, publisher and
  subscription allocations, the discovery range and static peers.
