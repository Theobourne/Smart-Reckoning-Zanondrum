#!/usr/bin/env python3
"""Combine repeated measurement runs into mean ± standard deviation.

Usage:
    python3 analysis/aggregate_runs.py <runs-folder> [name-filter] [--csv out.csv]

Every *_stats.csv in the folder whose name contains name-filter is one run.
Runs are grouped by their sr_logtag with a trailing "_r<N>" removed, so tags
like batch1_nuts_r1 ... batch1_nuts_r5 form the group "batch1_nuts".

Only seconds with at least one connected client count. Per run, each metric
is the mean over those seconds; the table then shows mean ± sample standard
deviation across runs, and n = number of runs.

Only the Python standard library is needed.
"""

import csv
import glob
import os
import re
import statistics
import sys
from collections import defaultdict

CATS = ["monster", "missile", "player", "otheractor", "world"]

# name, description, function(per-second means dict) -> value
METRICS = [
    ("wire_kbs", "Traffic to clients on the wire (KB/s)", lambda m: m["wire_bytes"] / 1024),
    ("packets_s", "Packets per second", lambda m: m["packets"]),
    ("monster_share", "Monster share of command bytes (%)",
     lambda m: 100 * m["monster_bytes"] / sum(m[c + "_bytes"] for c in CATS) if sum(m[c + "_bytes"] for c in CATS) else 0),
    ("monster_kbs", "Monster command bytes (KB/s)", lambda m: m["monster_bytes"] / 1024),
    ("move_msgs_s", "Monster MoveThing messages per second", lambda m: m["monster_move_msgs"]),
    ("dirchange_share", "Direction changes among MoveThing (%)",
     lambda m: 100 * m["monster_dirchange_msgs"] / m["monster_move_msgs"] if m["monster_move_msgs"] else 0),
    ("stuck_share", "Direction changes of monsters that did not move (%)",
     lambda m: 100 * m["monster_stuck_dirchange_msgs"] / m["monster_dirchange_msgs"]
     if m.get("monster_stuck_dirchange_msgs") is not None and m["monster_dirchange_msgs"] else None),
    ("awake", "Awake monsters (mean)", lambda m: m["monsters_awake"]),
    ("dirchange_per_awake", "Direction changes per awake monster per second",
     lambda m: m["monster_dirchange_msgs"] / m["monsters_awake"] if m["monsters_awake"] else 0),
    # Shadow mode (sr_shadow 1); None when the run had no shadow columns
    ("shadow_client_timed", "Shadow: decisions the client sees coming (%)",
     lambda m: _pct(m, "shadow_client_timed", "shadow_decisions")),
    ("shadow_needed", "Shadow: decisions still needing a message (%)",
     lambda m: _pct(m, "shadow_needed", "shadow_decisions")),
    ("shadow_saved_moves", "Shadow: decision MoveThing bytes saved (%)",
     lambda m: _pct(m, "shadow_saved_bytes", "shadow_decision_move_bytes")),
    ("shadow_saved_monster", "Shadow: monster command bytes saved (%)",
     lambda m: _pct(m, "shadow_saved_bytes", "monster_bytes")),
    ("shadow_saved_all", "Shadow: all command bytes saved (%)",
     lambda m: 100 * m["shadow_saved_bytes"] / sum(m[c + "_bytes"] for c in CATS)
     if "shadow_saved_bytes" in m and sum(m[c + "_bytes"] for c in CATS) else None),
    ("shadow_infer_ms_per_s", "Shadow: model CPU time (ms per second)",
     lambda m: m["shadow_infer_us"] / 1000 if "shadow_infer_us" in m else None),
]


def _pct(m, num, den):
    if num not in m or den not in m or not m[den]:
        return None
    return 100 * m[num] / m[den]


def run_metrics(path):
    with open(path, newline="") as f:
        rows = [r for r in csv.DictReader(f) if int(r["clients"]) > 0]
    if not rows:
        return None
    keys = [k for k in rows[0] if k not in ("tic", "second")]
    means = {k: sum(float(r[k]) for r in rows) / len(rows) for k in keys}
    if "monster_stuck_dirchange_msgs" not in means:
        means["monster_stuck_dirchange_msgs"] = None
    return {name: fn(means) for name, _, fn in METRICS}, len(rows)


def group_name(path):
    base = os.path.basename(path)[: -len("_stats.csv")]
    # <stamp>_<tag>_<map>: drop the timestamp and the map name, then the run number
    parts = base.split("_")
    tag = "_".join(parts[1:-1]) if len(parts) > 2 else base
    return re.sub(r"_r\d+$", "", tag)


def fmt(values):
    vals = [v for v in values if v is not None]
    if not vals:
        return "n/a"
    if len(vals) == 1:
        return f"{vals[0]:.2f}"
    return f"{statistics.mean(vals):.2f} ± {statistics.stdev(vals):.2f}"


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    out_csv = None
    if "--csv" in sys.argv:
        out_csv = sys.argv[sys.argv.index("--csv") + 1]
        args = [a for a in args if a != out_csv]
    if not args:
        sys.exit(__doc__)
    folder, filt = args[0], (args[1] if len(args) > 1 else "")

    groups = defaultdict(list)
    for path in sorted(glob.glob(os.path.join(folder, "*_stats.csv"))):
        if filt and filt not in os.path.basename(path):
            continue
        res = run_metrics(path)
        if res is None:
            continue
        groups[group_name(path)].append((os.path.basename(path), *res))

    if not groups:
        sys.exit("No runs found.")

    names = sorted(groups)
    print(f"{'metric':<52}" + "".join(f"{g:>26}" for g in names))
    print(f"{'runs (n) / mean seconds with a client':<52}" + "".join(
        f"{len(groups[g]):>14} / {statistics.mean(s for _, _, s in groups[g]):>7.1f}s   " for g in names))
    for key, desc, _ in METRICS:
        print(f"{desc:<52}" + "".join(f"{fmt([m[key] for _, m, _ in groups[g]]):>26}" for g in names))

    if out_csv:
        with open(out_csv, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["group", "run", "seconds"] + [k for k, _, _ in METRICS])
            for g in names:
                for run, m, secs in groups[g]:
                    w.writerow([g, run, secs] + [m[k] for k, _, _ in METRICS])
        print(f"\nPer-run values written to {out_csv}")


if __name__ == "__main__":
    main()
