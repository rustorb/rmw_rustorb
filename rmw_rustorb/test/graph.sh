#!/bin/bash
# graph.sh <graph binary> <rmw of the host> <rmw of the viewer> <domain>
#
# Runs a host and a viewer (test/graph.cpp), each with its rmw
# implementation, and passes when the viewer found all of the host in the
# graph and the host saw the viewer come and go. Skipped (passes) when
# one of the implementations is not installed.
set -u
binary=$1 host=$2 viewer=$3
export ROS_DOMAIN_ID=$4

installed() {
  [ "$1" = rmw_rustorb ] && return 0
  local IFS=:
  for prefix in ${AMENT_PREFIX_PATH:-}; do
    [ -e "$prefix/share/ament_index/resource_index/packages/$1" ] && return 0
  done
  return 1
}
for rmw in "$host" "$viewer"; do
  if ! installed "$rmw"; then
    echo "$rmw is not installed: skipped"
    exit 0
  fi
done

RMW_IMPLEMENTATION=$host "$binary" host &
hosting=$!
RMW_IMPLEMENTATION=$viewer "$binary" view
viewed=$?
wait $hosting
hosted=$?
echo "host ($host): $hosted, viewer ($viewer): $viewed"
[ $hosted -eq 0 ] && [ $viewed -eq 0 ]
