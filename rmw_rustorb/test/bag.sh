#!/bin/bash
# bag.sh <pubsub binary> <domain>
#
# rosbag2 with rmw_rustorb: `ros2 bag record` records what a talker
# (test/pubsub.cpp) publishes, and `ros2 bag play` plays it to a listener,
# which checks every message. Skipped (passes) where rosbag2 is not
# installed.
set -u
binary=$1
export ROS_DOMAIN_ID=$2
export RMW_IMPLEMENTATION=rmw_rustorb
count=20

if ! ros2 bag --help > /dev/null 2>&1; then
  echo "rosbag2 is not installed: skipped"
  exit 0
fi

dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT

# The talker starts once the recorder subscribed, and ends when all is
# acknowledged.
# The topics by --topics: Rolling has no other way, Jazzy has both.
ros2 bag record -o "$dir/bag" --topics /chatter &
recording=$!
"$binary" talk $count
talked=$?
sleep 1
# Not SIGINT: a shell without job control starts background commands
# with it ignored.
kill -TERM $recording
wait $recording
echo "talker: $talked"
[ $talked -eq 0 ] || exit 1

info=$(ros2 bag info "$dir/bag")
echo "$info"
if ! echo "$info" | grep -q "Count: $count "; then
  echo "the bag does not hold $count messages of /chatter"
  exit 1
fi

# Played after a delay, in which the listener is found.
"$binary" listen $count &
listening=$!
ros2 bag play --delay 3 --wait-for-all-acked 10000 "$dir/bag"
played=$?
wait $listening
listened=$?
echo "play: $played, listener: $listened"
[ $played -eq 0 ] && [ $listened -eq 0 ]
