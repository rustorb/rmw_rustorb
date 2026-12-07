#!/bin/bash
# action.sh <fibonacci.py> <rmw of the server> <rmw of the client> <domain>
#
# Runs an action server with rclpy (test/fibonacci.py) and sends it a
# goal with `ros2 action send_goal`, each with its rmw implementation.
# Passes when the goal succeeded with feedback on the way and the right
# result, and the action is listed with its type. An action is three
# services and two topics: this is the test that they work together.
# Skipped (passes) when one of the implementations is not installed.
set -u
script=$1 server=$2 client=$3
export ROS_DOMAIN_ID=$4

installed() {
  [ "$1" = rmw_rustorb ] && return 0
  local IFS=:
  for prefix in ${AMENT_PREFIX_PATH:-}; do
    [ -e "$prefix/share/ament_index/resource_index/packages/$1" ] && return 0
  done
  return 1
}
for rmw in "$server" "$client"; do
  if ! installed "$rmw"; then
    echo "$rmw is not installed: skipped"
    exit 0
  fi
done

RMW_IMPLEMENTATION=$server python3 "$script" &
serving=$!
trap 'kill -INT $serving 2>/dev/null; wait $serving 2>/dev/null' EXIT

export RMW_IMPLEMENTATION=$client
# send_goal waits for the server itself.
sent=$(timeout 60 ros2 action send_goal --feedback /fibonacci test_msgs/action/Fibonacci \
  "{order: 6}" 2>&1)
echo "$sent"
listed=$(timeout 30 ros2 action list -t --no-daemon 2>&1 ||
  timeout 30 ros2 action list -t 2>&1)
echo "$listed"

failed=0
check() {
  if ! grep -q -- "$2" <<<"$1"; then
    echo "MISSING: $2"
    failed=1
  fi
}
check "$sent" "Goal finished with status: SUCCEEDED"
check "$sent" "Feedback:"
# The result: 0 1 1 2 3 5 8.
check "$(tr -d '\n ' <<<"$sent")" "Result:sequence:-0-1-1-2-3-5-8"
check "$listed" "/fibonacci \[test_msgs/action/Fibonacci\]"
exit $failed
