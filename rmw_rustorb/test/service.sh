#!/bin/bash
# service.sh <service binary> <rmw of the server> <rmw of the caller> <domain>
#
# Runs a server and a caller (test/service.cpp), each with its rmw
# implementation, and passes when every call was answered with its own
# response and the caller read and set a parameter of the server.
# Skipped (passes) when one of the implementations is not installed.
set -u
binary=$1 server=$2 caller=$3
export ROS_DOMAIN_ID=$4
# Sent at once: no more than the depth of the services QoS (10), beyond
# which a middleware may drop the oldest (rmw_fastrtps_cpp does).
count=8

installed() {
  [ "$1" = rmw_rustorb ] && return 0
  local IFS=:
  for prefix in ${AMENT_PREFIX_PATH:-}; do
    [ -e "$prefix/share/ament_index/resource_index/packages/$1" ] && return 0
  done
  return 1
}
for rmw in "$server" "$caller"; do
  if ! installed "$rmw"; then
    echo "$rmw is not installed: skipped"
    exit 0
  fi
done

RMW_IMPLEMENTATION=$server "$binary" serve &
serving=$!
RMW_IMPLEMENTATION=$caller "$binary" call $count
called=$?
wait $serving
served=$?
echo "server ($server): $served, caller ($caller): $called"
[ $served -eq 0 ] && [ $called -eq 0 ]
