#!/usr/bin/env python3
"""Summarise a jumpdash telemetry CSV.

Reads the per-input-event timestamps written by the game on exit and reports the
distribution of each pipeline stage. Standard library only, on purpose: this runs
on any machine that can build the game, with no environment to set up.

  python tools/analyze_latency.py latency.csv
  python tools/analyze_latency.py latency.csv --group-by=vsync
  python tools/analyze_latency.py a.csv b.csv --applied-only
"""

import argparse
import csv
import sys
from collections import OrderedDict

# (label, from-column, to-column). Order matters: it is the pipeline order.
STAGES = [
    ("signal -> decision", "t_signal_origin_ns", "t_decision_ns"),
    ("decision -> sim", "t_decision_ns", "t_consumed_by_sim_ns"),
    ("sim -> present", "t_consumed_by_sim_ns", "t_present_returned_ns"),
    ("TOTAL signal -> present", "t_signal_origin_ns", "t_present_returned_ns"),
]

REQUIRED_COLUMNS = {
    "event_id", "source", "vsync", "applied",
    "t_signal_origin_ns", "t_decision_ns",
    "t_consumed_by_sim_ns", "t_present_returned_ns",
}


def read_events(path):
    with open(path, newline="", encoding="utf-8") as handle:
        reader = csv.DictReader(handle)
        if reader.fieldnames is None:
            raise SystemExit("%s: empty file" % path)
        missing = REQUIRED_COLUMNS - set(reader.fieldnames)
        if missing:
            raise SystemExit(
                "%s: missing column(s): %s" % (path, ", ".join(sorted(missing)))
            )
        return list(reader)


def stamp(row, column):
    """Returns an int timestamp, or None when the stage never happened."""
    value = row.get(column, "")
    if value is None or value == "":
        return None
    try:
        return int(value)
    except ValueError:
        return None


def percentile(values_sorted, fraction):
    """Nearest-rank percentile. Matches the game's own in-process summary."""
    if not values_sorted:
        return 0.0
    index = int(fraction * (len(values_sorted) - 1) + 0.5)
    return values_sorted[min(index, len(values_sorted) - 1)]


def durations_ms(rows, from_col, to_col):
    out = []
    for row in rows:
        a = stamp(row, from_col)
        b = stamp(row, to_col)
        if a is None or b is None:
            continue
        out.append((b - a) / 1e6)
    out.sort()
    return out


def mean(values):
    return sum(values) / len(values) if values else 0.0


def stddev(values):
    if len(values) < 2:
        return 0.0
    mu = mean(values)
    return (sum((v - mu) ** 2 for v in values) / (len(values) - 1)) ** 0.5


def print_table(title, rows):
    print()
    print(title)
    print("-" * len(title))

    dropped = sum(1 for r in rows if stamp(r, "t_consumed_by_sim_ns") is None)
    print(
        "%d event(s)%s"
        % (len(rows), ", %d never consumed by the sim" % dropped if dropped else "")
    )
    print()
    header = "%-26s %6s %8s %8s %8s %8s %8s" % (
        "stage", "n", "mean", "p50", "p95", "max", "stddev",
    )
    print(header)
    print("-" * len(header))
    for label, from_col, to_col in STAGES:
        values = durations_ms(rows, from_col, to_col)
        if not values:
            print("%-26s %6d %8s %8s %8s %8s %8s" % (label, 0, "-", "-", "-", "-", "-"))
            continue
        print(
            "%-26s %6d %8.3f %8.3f %8.3f %8.3f %8.3f"
            % (
                label,
                len(values),
                mean(values),
                percentile(values, 0.50),
                percentile(values, 0.95),
                values[-1],
                stddev(values),
            )
        )

    ages = []
    for row in rows:
        try:
            age = int(row.get("sdl_queue_age_us", "-1"))
        except ValueError:
            continue
        if age >= 0:
            ages.append(age / 1000.0)
    if ages:
        ages.sort()
        print()
        print(
            "SDL queue age (ms, 1 ms source resolution): p50 %.1f  p95 %.1f  max %.1f"
            % (percentile(ages, 0.50), percentile(ages, 0.95), ages[-1])
        )


def group_key(row, group_by):
    if group_by == "none":
        return None
    if group_by == "vsync":
        return "vsync ON" if row.get("vsync") == "1" else "vsync OFF"
    if group_by == "source":
        return "source=%s" % row.get("source", "?")
    if group_by == "applied":
        return "applied" if row.get("applied") == "1" else "not applied"
    raise SystemExit("unknown --group-by value: %s" % group_by)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("csv", nargs="+", help="telemetry CSV file(s) written by jumpdash")
    parser.add_argument("--group-by", default="none",
                        choices=["none", "vsync", "source", "applied"],
                        help="split the report into groups (default: none)")
    parser.add_argument("--applied-only", action="store_true",
                        help="only events where the sim actually applied an impulse")
    parser.add_argument("--source", default=None,
                        help="only events from this source (keyboard, synthetic, camera)")
    args = parser.parse_args(argv)

    total = 0
    for path in args.csv:
        rows = read_events(path)
        if args.applied_only:
            rows = [r for r in rows if r.get("applied") == "1"]
        if args.source:
            rows = [r for r in rows if r.get("source") == args.source]

        if not rows:
            print("\n%s: no events after filtering" % path)
            continue
        total += len(rows)

        if args.group_by == "none":
            print_table(path, rows)
            continue

        groups = OrderedDict()
        for row in rows:
            groups.setdefault(group_key(row, args.group_by), []).append(row)
        for key, group_rows in groups.items():
            print_table("%s  [%s]" % (path, key), group_rows)

    if total == 0:
        return 1
    print()
    print("Software stages only. The gap between 'TOTAL signal -> present' and the")
    print("end-to-end number measured with a 240fps camera is display latency, which")
    print("no software timestamp on this side of SDL_RenderPresent can see.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
