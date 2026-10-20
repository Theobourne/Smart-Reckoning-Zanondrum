#!/usr/bin/env python3
"""Summarise one SmartReckoning measurement run.

Usage:
    python3 analysis/summarize_run.py <runs-folder-or-file-prefix>

Given a folder, the newest run in it is used. A run is the set of files
<stamp>_<map>_{stats,commands,monsters,players}.csv written by the server.

Only the Python standard library is needed.

What it reports
---------------
1. Baseline traffic: packets/s and KB/s on the wire, and which share of the
   (pre-compression) command bytes is caused by monsters.
2. Monster movement messages: how many MoveThing messages per second, and how
   many of them announce a direction change (CM_MOVEDIR).
3. A first predictability check of direction changes, against two cheap
   predictors a client could run itself:
     - "same"   : the monster keeps its previous direction
     - "direct" : the direct-route rule at the start of P_NewChaseDir
                  (head diagonally towards the target if both axis offsets
                  exceed 10 map units, otherwise along the dominant axis)
   This is an upper-level sanity check for Step 3, not the final model.
"""

import csv
import glob
import os
import sys
from collections import Counter, defaultdict

CM_MOVEDIR = 1 << 8
TICRATE = 35

# Doom movement directions (p_enemy.cpp)
EAST, NE, NORTH, NW, WEST, SW, SOUTH, SE, NODIR = range(9)
DIAGS = [NW, NE, SW, SE]  # indexed by ((dy < 0) << 1) + (dx > 0)


def find_run(arg):
    if os.path.isdir(arg):
        stats = sorted(glob.glob(os.path.join(arg, "*_stats.csv")))
        if not stats:
            sys.exit(f"No *_stats.csv files in {arg}")
        return stats[-1][: -len("_stats.csv")]
    return arg[: -len("_stats.csv")] if arg.endswith("_stats.csv") else arg


def read_csv(path):
    if not os.path.exists(path):
        return None
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def direct_route(dx, dy):
    """Direction chosen by the direct-route rule of P_NewChaseDir."""
    d1 = EAST if dx > 10 else WEST if dx < -10 else NODIR
    d2 = SOUTH if dy < -10 else NORTH if dy > 10 else NODIR
    if d1 != NODIR and d2 != NODIR:
        return DIAGS[((dy < 0) << 1) + (dx > 0)]
    if d1 != NODIR:
        return d1
    return d2


def summarize_traffic(stats, commands):
    rows = [r for r in stats if int(r["clients"]) > 0]
    print(f"Seconds logged: {len(stats)} (with at least one client: {len(rows)})")
    if not rows:
        print("  No client was connected, so no traffic was sent.")
        return

    def mean(key):
        return sum(float(r[key]) for r in rows) / len(rows)

    cats = ["monster", "missile", "player", "otheractor", "world"]
    total_bytes = sum(mean(f"{c}_bytes") for c in cats)
    print(f"Average clients: {mean('clients'):.2f}")
    print(f"Monsters alive / awake (mean): {mean('monsters_alive'):.0f} / {mean('monsters_awake'):.0f}")
    print(f"Packets/s: {mean('packets'):.1f}   wire KB/s: {mean('wire_bytes') / 1024:.2f}"
          f"   raw KB/s: {mean('raw_bytes') / 1024:.2f}")
    print("Command bytes per second by cause (before Huffman, summed over clients):")
    for c in cats:
        b = mean(f"{c}_bytes")
        share = 100 * b / total_bytes if total_bytes else 0
        print(f"  {c:<11} {mean(c + '_msgs'):8.1f} msgs/s {b / 1024:8.2f} KB/s  {share:5.1f}%")
    mv = mean("monster_move_msgs")
    dc = mean("monster_dirchange_msgs")
    print(f"Monster MoveThing: {mv:.1f} msgs/s, of which direction changes {dc:.1f}/s"
          f" ({100 * dc / mv if mv else 0:.0f}%), {mean('monster_move_bytes') / 1024:.2f} KB/s")

    if commands:
        mon = sorted((r for r in commands if r["category"] == "monster"),
                     key=lambda r: -int(r["bytes"]))
        if mon:
            tot = sum(int(r["bytes"]) for r in mon)
            print("Top monster command types (whole run):")
            for r in mon[:8]:
                print(f"  {r['command']:<28} {int(r['msgs']):9d} msgs  {100 * int(r['bytes']) / tot:5.1f}% of monster bytes")


def summarize_predictability(monsters, players):
    if not monsters:
        print("No monsters file.")
        return

    # Positions of every logged actor by (tic, netid): monsters and players.
    pos = {}
    for r in monsters:
        pos[(int(r["tic"]), int(r["netid"]))] = (float(r["x"]), float(r["y"]))
    for r in players or []:
        pos[(int(r["tic"]), int(r["netid"]))] = (float(r["x"]), float(r["y"]))

    prev_dir = {}
    hits = Counter()
    n = 0
    per_type = defaultdict(lambda: Counter())
    for r in monsters:  # rows are in tic order
        tic, nid = int(r["tic"]), int(r["netid"])
        md = int(r["movedir"])
        if int(r["move_bits"]) & CM_MOVEDIR and nid in prev_dir:
            n += 1
            t = per_type[r["type"]]
            t["n"] += 1
            if md == prev_dir[nid]:
                hits["same"] += 1
                t["same"] += 1
            tgt = pos.get((tic, int(r["target"])))
            if tgt is not None:
                hits["with_target"] += 1
                guess = direct_route(tgt[0] - float(r["x"]), tgt[1] - float(r["y"]))
                if guess == md:
                    hits["direct"] += 1
                    t["direct"] += 1
        prev_dir[nid] = md

    print(f"Direction-change messages analysed: {n}")
    if n == 0:
        return
    print(f"  predictor 'same direction'  correct: {100 * hits['same'] / n:5.1f}%")
    if hits["with_target"]:
        print(f"  predictor 'direct route'    correct: {100 * hits['direct'] / hits['with_target']:5.1f}%"
              f"  (of {hits['with_target']} with a known target position)")
    print("  by monster type (n, same%, direct%):")
    for typ, t in sorted(per_type.items(), key=lambda kv: -kv[1]["n"])[:10]:
        print(f"    {typ:<18} {t['n']:6d} {100 * t['same'] / t['n']:6.1f} {100 * t['direct'] / t['n']:6.1f}")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    prefix = find_run(sys.argv[1])
    print(f"Run: {os.path.basename(prefix)}\n")
    stats = read_csv(prefix + "_stats.csv") or []
    commands = read_csv(prefix + "_commands.csv")
    print("== Traffic baseline ==")
    summarize_traffic(stats, commands)
    print("\n== Direction-change predictability (first look) ==")
    summarize_predictability(read_csv(prefix + "_monsters.csv"), read_csv(prefix + "_players.csv"))


if __name__ == "__main__":
    main()
