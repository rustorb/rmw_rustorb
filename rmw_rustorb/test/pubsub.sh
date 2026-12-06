#!/bin/bash
# pubsub.sh <pubsub binary> <rmw of the talker> <rmw of the listener> <domain>
#
# Runs a listener and a talker (test/pubsub.cpp), each with its rmw
# implementation, and passes when the listener took what the talker
# published. Skipped (passes) when one of the implementations is not
# installed.
set -u
binary=$1 talker=$2 listener=$3
export ROS_DOMAIN_ID=$4
count=20

installed() {
  [ "$1" = rmw_rustorb ] && return 0
  local IFS=:
  for prefix in ${AMENT_PREFIX_PATH:-}; do
    [ -e "$prefix/share/ament_index/resource_index/packages/$1" ] && return 0
  done
  return 1
}
for rmw in "$talker" "$listener"; do
  if ! installed "$rmw"; then
    echo "$rmw is not installed: skipped"
    exit 0
  fi
done

RMW_IMPLEMENTATION=$listener "$binary" listen $count &
listening=$!
RMW_IMPLEMENTATION=$talker "$binary" talk $count
talked=$?
wait $listening
listened=$?
echo "talker ($talker): $talked, listener ($listener): $listened"
[ $talked -eq 0 ] && [ $listened -eq 0 ]
