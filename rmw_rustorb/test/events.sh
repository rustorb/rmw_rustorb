#!/bin/bash
# events.sh <events binary> <rmw of the offerer> <rmw of the requester> <domain>
#
# Runs an offerer and a requester (test/events.cpp), each with its rmw
# implementation, and passes when both saw their events: the QoS that
# does not fit, the match, the liveliness of the publisher, and the
# requester going away.
# Skipped (passes) when one of the implementations is not installed.
set -u
binary=$1 offerer=$2 requester=$3
export ROS_DOMAIN_ID=$4

installed() {
  [ "$1" = rmw_rustorb ] && return 0
  local IFS=:
  for prefix in ${AMENT_PREFIX_PATH:-}; do
    [ -e "$prefix/share/ament_index/resource_index/packages/$1" ] && return 0
  done
  return 1
}
for rmw in "$offerer" "$requester"; do
  if ! installed "$rmw"; then
    echo "$rmw is not installed: skipped"
    exit 0
  fi
done

RMW_IMPLEMENTATION=$offerer "$binary" offer &
offering=$!
RMW_IMPLEMENTATION=$requester "$binary" request
requested=$?
wait $offering
offered=$?
echo "offerer ($offerer): $offered, requester ($requester): $requested"
[ $offered -eq 0 ] && [ $requested -eq 0 ]
