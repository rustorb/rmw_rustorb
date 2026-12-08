#!/bin/bash
# Runs performance_test for each rmw implementation, message and
# reliability: a publisher process and a subscriber process on this
# host, first at a fixed rate (for the latency), then as fast as the
# publisher can (for the throughput). Results: $OUT/*.json and
# $OUT/summary.md.
#
# Environment (all optional):
#   RMWS      the rmw implementations   (rmw_rustorb rmw_fastrtps_cpp rmw_cyclonedds_cpp)
#   MSGS      the messages              (Array1k Array64k Array1m)
#   QOS       the reliabilities         (RELIABLE BEST_EFFORT)
#   RATES     the rates, 0: unlimited   (1000 0)
#   LOANS     also with loaned messages, where the rmw lends (1)
#   SECONDS_  the length of a run       (15)
#   OUT       where the results go      (/out)
#   WS        the workspace with rmw_rustorb   (/ws/install)
#   PT        the workspace with performance_test (/pt/install)
set -u
RMWS=${RMWS:-"rmw_rustorb rmw_fastrtps_cpp rmw_cyclonedds_cpp"}
MSGS=${MSGS:-"Array1k Array64k Array1m"}
QOS=${QOS:-"RELIABLE BEST_EFFORT"}
RATES=${RATES:-"1000 0"}
LOANS=${LOANS:-1}
SECONDS_=${SECONDS_:-15}
OUT=${OUT:-/out}
WS=${WS:-/ws/install}
PT=${PT:-/pt/install}

set +u
source "$WS/setup.bash"
source "$PT/setup.bash"
set -u
PERF=$(ros2 pkg prefix performance_test)/lib/performance_test/perf_test
mkdir -p "$OUT"
domain=${ROS_DOMAIN_ID:-77}

one() {  # rmw msg qos rate loan
  local name="$1-$2-$3-$4-$5"
  local args=(-c rclcpp-single-threaded-executor -m "$2" -r "$4" --reliability "$3"
    --history KEEP_LAST --history-depth 16 --max-runtime "$SECONDS_" --ignore 3
    --dds-domain-id "$domain")
  # rmw_rustorb uses shared memory by itself; performance_test turns it
  # on for the others, and refuses --zero-copy for an rmw it does not know.
  if [ "$5" = loan ]; then
    if [ "$1" = rmw_rustorb ]; then args+=(--loaned-samples); else args+=(--zero-copy); fi
  fi
  echo "[bench] $name"
  RMW_IMPLEMENTATION=$1 "$PERF" "${args[@]}" -p 0 -s 1 -l "$OUT/$name-sub.json" \
    >"$OUT/$name-sub.log" 2>&1 &
  local sub=$!
  RMW_IMPLEMENTATION=$1 "$PERF" "${args[@]}" -p 1 -s 0 -l "$OUT/$name-pub.json" \
    >"$OUT/$name-pub.log" 2>&1
  wait $sub
  sleep 1
}

for msg in $MSGS; do
  for qos in $QOS; do
    for rate in $RATES; do
      for rmw in $RMWS; do
        one "$rmw" "$msg" "$qos" "$rate" copy
        if [ "$LOANS" = 1 ] && [ "$rmw" != rmw_cyclonedds_cpp ]; then
          one "$rmw" "$msg" "$qos" "$rate" loan
        fi
      done
    done
  done
done
python3 "$(dirname "$0")/summary.py" "$OUT" | tee "$OUT/summary.md"
