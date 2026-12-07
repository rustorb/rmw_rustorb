#!/bin/bash
# security.sh <pubsub binary> <rmw of the talker> <rmw of the listener> <domain>
#
# SROS 2: a keystore with an enclave for the talker and one for the
# listener (`ros2 security`), security enforced, and the listener takes
# what the talker publishes. Then a listener without security takes
# nothing. Skipped (passes) where sros2 or one of the implementations is
# not installed.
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
if ! ros2 security --help > /dev/null 2>&1; then
  echo "sros2 is not installed: skipped"
  exit 0
fi

keystore=$(mktemp -d)
trap 'rm -rf "$keystore"' EXIT
ros2 security create_keystore "$keystore/keys" > /dev/null &&
  ros2 security create_enclave "$keystore/keys" /talker > /dev/null &&
  ros2 security create_enclave "$keystore/keys" /listener > /dev/null || {
  echo "the keystore could not be made"
  exit 1
}

secure() {
  local enclave=$1
  shift
  ROS_SECURITY_KEYSTORE="$keystore/keys" ROS_SECURITY_ENABLE=true \
    ROS_SECURITY_STRATEGY=Enforce ROS_SECURITY_ENCLAVE_OVERRIDE=$enclave "$@"
}

RMW_IMPLEMENTATION=$listener secure /listener "$binary" listen $count &
listening=$!
RMW_IMPLEMENTATION=$talker secure /talker "$binary" talk $count
talked=$?
wait $listening
listened=$?
echo "secure talker ($talker): $talked, secure listener ($listener): $listened"
[ $talked -eq 0 ] && [ $listened -eq 0 ] || exit 1

# Without security the listener is not let in: the talker, which waits
# 5 s for a listener, finds none.
RMW_IMPLEMENTATION=$listener "$binary" listen $count 8 > /dev/null 2>&1 &
listening=$!
RMW_IMPLEMENTATION=$talker secure /talker "$binary" talk $count 5
talked=$?
wait $listening
listened=$?
echo "secure talker ($talker): $talked, listener without security ($listener): $listened"
[ $talked -ne 0 ] && [ $listened -ne 0 ]
