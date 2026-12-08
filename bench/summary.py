#!/usr/bin/env python3
"""Makes a table of the results of run.sh: one row per run."""
import glob
import json
import os
import sys


def load(path):
    try:
        with open(path) as f:
            return json.load(f)["analysis_results"]
    except (OSError, ValueError, KeyError):
        return []


def mean(values):
    values = list(values)
    return sum(values) / len(values) if values else float("nan")


def main(out):
    print("| msg | reliability | rate | rmw | loan | sent/s | received/s | lost/s "
          "| latency mean (us) | latency max (us) | sub CPU (%) | pub CPU (%) |")
    print("|---|---|---|---|---|---|---|---|---|---|---|---|")
    rows = []
    for sub in glob.glob(os.path.join(out, "*-sub.json")):
        name = os.path.basename(sub)[:-len("-sub.json")]
        rmw, msg, qos, rate, loan = name.split("-")
        s = load(sub)
        p = load(sub[:-len("-sub.json")] + "-pub.json")
        got = [x for x in s if x["num_samples_received"]]
        rows.append((
            msg, qos, int(rate), rmw, loan,
            mean(x["num_samples_sent"] for x in p),
            mean(x["num_samples_received"] for x in s),
            mean(x["num_samples_lost"] for x in s),
            1e6 * mean(x["latency_mean"] for x in got),
            1e6 * max((x["latency_max"] for x in got), default=float("nan")),
            mean(x["cpu_info_cpu_usage"] for x in s),
            mean(x["cpu_info_cpu_usage"] for x in p),
        ))
    for r in sorted(rows, key=lambda r: (r[0], r[1], -r[2], r[3], r[4])):
        rate = "max" if r[2] == 0 else str(r[2])
        print(f"| {r[0]} | {r[1]} | {rate} | {r[3]} | {r[4]} | {r[5]:.0f} | {r[6]:.0f} "
              f"| {r[7]:.1f} | {r[8]:.0f} | {r[9]:.0f} | {r[10]:.1f} | {r[11]:.1f} |")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "/out")
