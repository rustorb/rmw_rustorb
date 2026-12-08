# Comparing rmw_rustorb with the other rmw implementations

[performance_test](https://gitlab.com/ApexAI/performance_test) (Apex.AI)
run with rmw_rustorb, rmw_fastrtps_cpp and rmw_cyclonedds_cpp in one
Docker image, so that the three are measured with the same rclcpp, the
same messages and the same settings.

```sh
docker build -f bench/Dockerfile -t rmw_rustorb-bench .
docker run --rm --network host --ipc host -v "$PWD/bench/out:/out" rmw_rustorb-bench
```

Each run is a publisher process and a subscriber process of
`perf_test` on the host, with a single threaded executor, KEEP_LAST 16,
for 15 s of which the first 3 are left out. Every combination of message
(`Array1k`, `Array64k`, `Array1m`), reliability and rate is run: 1000
messages a second, which shows the latency, and as fast as the publisher
can, which shows the throughput. Where the rmw lends messages, the run
is repeated with loaned messages (`loan`): `--loaned-samples` for
rmw_rustorb, which uses shared memory by itself, and `--zero-copy` for
rmw_fastrtps_cpp. rmw_cyclonedds_cpp lends only with iceoryx, which the
image does not run.

The results are `bench/out/*.json`, as performance_test writes them, and
`bench/out/summary.md`, a table with a row per run. The environment
variables at the top of `run.sh` choose a part of the runs, for example
`-e RMWS=rmw_rustorb -e MSGS=Array1m`.

At the unlimited rate a RELIABLE publisher with KEEP_LAST does not wait
for the subscriber, so messages are lost by design: read `received/s`,
not `sent/s`.

[results.md](results.md) holds a run of all of it on one machine.
