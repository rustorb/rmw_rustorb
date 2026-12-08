# An image to compare rmw_rustorb with the other rmw implementations by
# performance_test (Apex.AI). Build from the top of the repository:
#   docker build -f bench/Dockerfile -t rmw_rustorb-bench .
ARG ROS_DISTRO=jazzy
FROM osrf/ros:${ROS_DISTRO}-desktop

RUN apt-get update && apt-get install -y --no-install-recommends \
      curl git ca-certificates \
      ros-${ROS_DISTRO}-rmw-cyclonedds-cpp ros-${ROS_DISTRO}-rmw-fastrtps-cpp \
    && rm -rf /var/lib/apt/lists/*
RUN curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --profile minimal
ENV PATH=/root/.cargo/bin:${PATH}

# performance_test, at a fixed commit.
ARG PERFORMANCE_TEST_COMMIT=a437085a3b822ce94df73f1ff0c2efbe8b08f0c4
RUN git clone https://gitlab.com/ApexAI/performance_test.git /performance_test \
    && git -C /performance_test checkout ${PERFORMANCE_TEST_COMMIT}
RUN . /opt/ros/${ROS_DISTRO}/setup.sh && mkdir /pt && cd /pt \
    && colcon build --base-paths /performance_test/performance_test \
       --cmake-args -DCMAKE_BUILD_TYPE=Release -DPERFORMANCE_TEST_PLUGIN=ROS2

COPY rmw_rustorb /ws/src/rmw_rustorb
RUN . /opt/ros/${ROS_DISTRO}/setup.sh && cd /ws \
    && colcon build --packages-select rmw_rustorb \
       --cmake-args -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF

COPY bench/run.sh bench/summary.py /bench/
WORKDIR /bench
ENTRYPOINT ["/bench/run.sh"]
