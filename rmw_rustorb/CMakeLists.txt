cmake_minimum_required(VERSION 3.16)
project(rmw_rustorb LANGUAGES C CXX)

if(NOT CMAKE_CXX_STANDARD)
  set(CMAKE_CXX_STANDARD 17)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()
if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

find_package(ament_cmake REQUIRED)
find_package(rcutils REQUIRED)
find_package(rmw REQUIRED)
find_package(rosidl_runtime_c REQUIRED)
find_package(rosidl_typesupport_introspection_c REQUIRED)
find_package(rosidl_typesupport_introspection_cpp REQUIRED)

# The core, in Rust (core/): a static library built by cargo, whose
# functions (rrmw_*) the rmw functions call.
# cargo is the rosdep key `cargo` (the cargo of the distribution, as the
# ROS build farm installs it) or a cargo of rustup; it must be Rust 1.89 or
# newer. The crates come from crates.io at build time, at the versions of
# core/Cargo.lock.
find_program(CARGO cargo REQUIRED)
execute_process(COMMAND "${CARGO}" --version
  OUTPUT_VARIABLE CARGO_VERSION_OUTPUT OUTPUT_STRIP_TRAILING_WHITESPACE)
if(CARGO_VERSION_OUTPUT MATCHES "^cargo ([0-9]+\\.[0-9]+\\.[0-9]+)")
  if(CMAKE_MATCH_1 VERSION_LESS "1.89")
    message(FATAL_ERROR "rmw_rustorb needs Rust 1.89 or newer: ${CARGO} is "
      "${CMAKE_MATCH_1} (${CARGO_VERSION_OUTPUT})")
  endif()
endif()
# Where cargo keeps the crates it fetched: CARGO_HOME, or ~/.cargo; in the
# build directory when there is no home that can be written to, as in a
# package build.
set(CORE_ENV)
if(NOT DEFINED ENV{CARGO_HOME})
  set(home "$ENV{HOME}")
  set(home_usable FALSE)
  if(NOT home STREQUAL "" AND IS_DIRECTORY "${home}")
    set(home_usable TRUE)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.29")
      if(NOT IS_WRITABLE "${home}")
        set(home_usable FALSE)
      endif()
    endif()
  endif()
  if(NOT home_usable)
    list(APPEND CORE_ENV "CARGO_HOME=${CMAKE_CURRENT_BINARY_DIR}/cargo-home")
  endif()
endif()
set(CORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/core")
set(CORE_TARGET_DIR "${CMAKE_CURRENT_BINARY_DIR}/cargo")
set(CORE_LIB "${CORE_TARGET_DIR}/release/librustorb_dds_rmw.a")
file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS "${CORE_DIR}/src/*.rs")
add_custom_command(
  OUTPUT "${CORE_LIB}"
  COMMAND "${CMAKE_COMMAND}" -E env ${CORE_ENV}
    "${CARGO}" build --release --locked
    --manifest-path "${CORE_DIR}/Cargo.toml"
    --target-dir "${CORE_TARGET_DIR}"
  DEPENDS ${CORE_SOURCES} "${CORE_DIR}/Cargo.toml" "${CORE_DIR}/Cargo.lock"
  COMMENT "cargo build: rustorb-dds-rmw"
  VERBATIM
)
add_custom_target(rustorb_dds_rmw_build DEPENDS "${CORE_LIB}")
add_library(rustorb_dds_rmw STATIC IMPORTED GLOBAL)
set_target_properties(rustorb_dds_rmw PROPERTIES IMPORTED_LOCATION "${CORE_LIB}")
add_dependencies(rustorb_dds_rmw rustorb_dds_rmw_build)

add_library(${PROJECT_NAME} SHARED
  src/event.cpp
  src/graph.cpp
  src/identifier.cpp
  src/init.cpp
  src/misc.cpp
  src/node.cpp
  src/not_yet.cpp
  src/publisher.cpp
  src/qos.cpp
  src/serialize.cpp
  src/service.cpp
  src/subscription.cpp
  src/typesupport.cpp
  src/wait.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE src)
target_link_libraries(${PROJECT_NAME} PUBLIC
  rmw::rmw
)
find_package(Threads REQUIRED)
target_link_libraries(${PROJECT_NAME} PRIVATE
  rcutils::rcutils
  rosidl_runtime_c::rosidl_runtime_c
  rosidl_typesupport_introspection_c::rosidl_typesupport_introspection_c
  rosidl_typesupport_introspection_cpp::rosidl_typesupport_introspection_cpp
  rustorb_dds_rmw
  Threads::Threads
  ${CMAKE_DL_LIBS}
  m
)

configure_rmw_library(${PROJECT_NAME})
# Only the rmw functions are exported: not the functions of the core.
if(UNIX AND NOT APPLE)
  target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--exclude-libs,ALL")
endif()

register_rmw_implementation(
  "c:rosidl_typesupport_introspection_c"
  "cpp:rosidl_typesupport_introspection_cpp"
)

install(
  TARGETS ${PROJECT_NAME}
  EXPORT ${PROJECT_NAME}
  ARCHIVE DESTINATION lib
  LIBRARY DESTINATION lib
  RUNTIME DESTINATION bin
)
ament_export_targets(${PROJECT_NAME})
ament_export_dependencies(rmw)

if(BUILD_TESTING)
  find_package(ament_cmake_gtest REQUIRED)
  ament_add_gtest(test_identifier test/test_identifier.cpp)
  target_link_libraries(test_identifier ${PROJECT_NAME})

  find_package(rosidl_typesupport_cpp REQUIRED)
  find_package(test_msgs REQUIRED)
  ament_add_gtest(test_serialize test/test_serialize.cpp)
  target_link_libraries(test_serialize
    ${PROJECT_NAME}
    rcutils::rcutils
    rosidl_typesupport_cpp::rosidl_typesupport_cpp
    ${test_msgs_TARGETS}
    ${CMAKE_DL_LIBS}
  )

  ament_add_gtest(test_rmw test/test_rmw.cpp)
  target_link_libraries(test_rmw
    ${PROJECT_NAME}
    rcutils::rcutils
    rosidl_typesupport_cpp::rosidl_typesupport_cpp
    ${test_msgs_TARGETS}
  )

  # A talker and a listener with rclcpp, run with rmw_rustorb on both
  # sides, and with rmw_fastrtps_cpp on one when it is installed.
  find_package(rclcpp REQUIRED)
  find_package(std_msgs REQUIRED)
  add_executable(pubsub test/pubsub.cpp)
  target_link_libraries(pubsub rclcpp::rclcpp ${std_msgs_TARGETS})
  set(domain 80)
  foreach(pair "rmw_rustorb;rmw_rustorb" "rmw_rustorb;rmw_fastrtps_cpp"
    "rmw_fastrtps_cpp;rmw_rustorb")
    list(GET pair 0 talker)
    list(GET pair 1 listener)
    math(EXPR domain "${domain} + 1")
    ament_add_test(pubsub_${talker}_to_${listener}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/test/pubsub.sh"
        "$<TARGET_FILE:pubsub>" ${talker} ${listener} ${domain}
      GENERATE_RESULT_FOR_RETURN_CODE_ZERO
      APPEND_LIBRARY_DIRS "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
      TIMEOUT 120
    )
  endforeach()

  # SROS 2: the talker and the listener each with an enclave of a
  # keystore, security enforced, in the same pairings; where sros2 is
  # installed.
  foreach(pair "rmw_rustorb;rmw_rustorb" "rmw_rustorb;rmw_fastrtps_cpp"
    "rmw_fastrtps_cpp;rmw_rustorb")
    list(GET pair 0 talker)
    list(GET pair 1 listener)
    math(EXPR domain "${domain} + 1")
    ament_add_test(security_${talker}_to_${listener}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/test/security.sh"
        "$<TARGET_FILE:pubsub>" ${talker} ${listener} ${domain}
      GENERATE_RESULT_FOR_RETURN_CODE_ZERO
      APPEND_LIBRARY_DIRS "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
      TIMEOUT 180
    )
  endforeach()

  # rosbag2 records the talker and plays to the listener, with
  # rmw_rustorb, where it is installed.
  math(EXPR domain "${domain} + 1")
  ament_add_test(bag_records_and_plays
    COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/test/bag.sh" "$<TARGET_FILE:pubsub>" ${domain}
    GENERATE_RESULT_FOR_RETURN_CODE_ZERO
    APPEND_LIBRARY_DIRS "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
    TIMEOUT 180
  )

  # A host and a viewer of the graph with rclcpp, in the same pairings.
  add_executable(graph test/graph.cpp)
  target_link_libraries(graph rclcpp::rclcpp ${std_msgs_TARGETS})
  foreach(pair "rmw_rustorb;rmw_rustorb" "rmw_rustorb;rmw_fastrtps_cpp"
    "rmw_fastrtps_cpp;rmw_rustorb")
    list(GET pair 0 host)
    list(GET pair 1 viewer)
    math(EXPR domain "${domain} + 1")
    ament_add_test(graph_${host}_seen_by_${viewer}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/test/graph.sh"
        "$<TARGET_FILE:graph>" ${host} ${viewer} ${domain}
      GENERATE_RESULT_FOR_RETURN_CODE_ZERO
      APPEND_LIBRARY_DIRS "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
      TIMEOUT 180
    )
  endforeach()

  # A server and a caller with rclcpp, nodes with their default services
  # (parameters, type description), in the same pairings.
  add_executable(service test/service.cpp)
  target_link_libraries(service rclcpp::rclcpp ${test_msgs_TARGETS})
  foreach(pair "rmw_rustorb;rmw_rustorb" "rmw_rustorb;rmw_fastrtps_cpp"
    "rmw_fastrtps_cpp;rmw_rustorb")
    list(GET pair 0 server)
    list(GET pair 1 caller)
    math(EXPR domain "${domain} + 1")
    ament_add_test(service_${server}_called_by_${caller}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/test/service.sh"
        "$<TARGET_FILE:service>" ${server} ${caller} ${domain}
      GENERATE_RESULT_FOR_RETURN_CODE_ZERO
      APPEND_LIBRARY_DIRS "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
      TIMEOUT 240
    )
  endforeach()

  # An offerer and a requester with rclcpp: the events (incompatible QoS,
  # matched, liveliness), in the same pairings.
  add_executable(events test/events.cpp)
  target_link_libraries(events rclcpp::rclcpp ${std_msgs_TARGETS})
  foreach(pair "rmw_rustorb;rmw_rustorb" "rmw_rustorb;rmw_fastrtps_cpp"
    "rmw_fastrtps_cpp;rmw_rustorb")
    list(GET pair 0 offerer)
    list(GET pair 1 requester)
    math(EXPR domain "${domain} + 1")
    ament_add_test(events_${offerer}_offers_to_${requester}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/test/events.sh"
        "$<TARGET_FILE:events>" ${offerer} ${requester} ${domain}
      GENERATE_RESULT_FOR_RETURN_CODE_ZERO
      APPEND_LIBRARY_DIRS "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
      TIMEOUT 240
    )
  endforeach()

  # An action server with rclpy and `ros2 action send_goal`, in the same
  # pairings: the three services and the two topics of an action.
  foreach(pair "rmw_rustorb;rmw_rustorb" "rmw_rustorb;rmw_fastrtps_cpp"
    "rmw_fastrtps_cpp;rmw_rustorb")
    list(GET pair 0 server)
    list(GET pair 1 client)
    math(EXPR domain "${domain} + 1")
    ament_add_test(action_${server}_sent_a_goal_by_${client}
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/test/action.sh"
        "${CMAKE_CURRENT_SOURCE_DIR}/test/fibonacci.py" ${server} ${client} ${domain}
      GENERATE_RESULT_FOR_RETURN_CODE_ZERO
      APPEND_LIBRARY_DIRS "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
      TIMEOUT 240
    )
  endforeach()
endif()

ament_package()
