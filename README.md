# rmw_rustorb

The ROS 2 middleware interface (rmw) implemented with
[rustorb-dds](https://github.com/rustorb/rustorb-dds), a DDS written in Rust.

**Status: just started.** The package builds and is found by ROS 2, but only
`rmw_get_implementation_identifier` and `rmw_get_serialization_format` exist:
no node can run with it yet. The plan and the progress are in
[rustorb/rustorb-dds#157](https://github.com/rustorb/rustorb-dds/issues/157).

## Layout

| Path | What |
| --- | --- |
| `rmw_rustorb/` | The ament package: the `rmw_*` functions, in C++ |
| `rmw_rustorb/core/` | The core, the Rust crate `rustorb-dds-rmw`: a static library the package links |

The messages are converted with the introspection type supports
(`rosidl_typesupport_introspection_c` and `_cpp`).

## Build

ROS 2 Jazzy or Lyrical, and Rust 1.89 or later (`rustup`).

```sh
mkdir -p ws/src && cd ws
git clone https://github.com/rustorb/rmw_rustorb src/rmw_rustorb
source /opt/ros/jazzy/setup.bash
colcon build
source install/setup.bash
export RMW_IMPLEMENTATION=rmw_rustorb
```

## How it is written

From the public headers of rmw, the ROS 2 documents and what ROS 2 puts on
DDS, seen from outside. No code of another rmw implementation is used.

## License

MIT or Apache-2.0, at your option.
