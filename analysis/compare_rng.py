#!/usr/bin/env python3
"""Does shared randomness (sr_shared_rng 1) change how the game plays?

Usage:
    python3 analysis/compare_rng.py <runs-folder> [tag-prefix]

Expects runs tagged <prefix>_<map>_<stock|shared>_r<N> (see scripts in the
repo history, rng_batch). For every map it compares stock and shared runs on
measures of monster behaviour and of how hard the game is for the players:

  turns/awake/s     direction decisions per awake monster per second
  stuck%            direction changes of monsters that did not move
  timer%            decisions caused by the step counter running out
  attacks/awake/s   projectile launches by monsters per awake monster per second
  kills/min         monsters killed per minute
  player dmg/min    damage taken by players per minute (from players.csv)
  player deaths/min player deaths per minute
  dir spread        how evenly new directions are spread (entropy, bits; 3.17 = uniform)

and runs a Welch t-test (two-sided) between stock and shared per measure.
Needs: numpy, pandas, scipy (optional; without it no p-values).
"""

import glob
import os
import re
import sys

import numpy as np
import pandas as pd

try:
    from scipy import stats as sstats
except ImportError:  # pragma: no cover
    sstats = None


def run_measures(prefix_path):
    st = pd.read_csv(prefix_path + "_stats.csv")
    st = st[st["clients"] > 0]
    seconds = len(st)
    if seconds == 0:
        return None
    m = {}
    awake = st["monsters_awake"].mean()
    dec_path = prefix_path + "_decisions.csv"
    if os.path.exists(dec_path):
        d = pd.read_csv(dec_path, usecols=["tic", "new_dir", "timer_expired", "moved"]).dropna()
        m["turns/awake/s"] = len(d) / seconds / awake if awake else np.nan
        m["timer%"] = 100 * d["timer_expired"].mean()
        p = d["new_dir"].value_counts(normalize=True)
        m["dir spread"] = float(-(p * np.log2(p)).sum())
    m["stuck%"] = 100 * st["monster_stuck_dirchange_msgs"].sum() / max(1, st["monster_dirchange_msgs"].sum())
    cmd_path = prefix_path + "_commands.csv"
    if os.path.exists(cmd_path):
        c = pd.read_csv(cmd_path)
        miss = c[(c["category"] == "monster") & (c["command"] == "SVC_SPAWNMISSILE")]["msgs"].sum()
        clients = max(1.0, st["clients"].mean())
        m["attacks/awake/s"] = miss / clients / seconds / awake if awake else np.nan
    alive = st["monsters_alive"]
    m["kills/min"] = (alive.iloc[0] - alive.iloc[-1]) / seconds * 60
    pl_path = prefix_path + "_players.csv"
    if os.path.exists(pl_path):
        pl = pd.read_csv(pl_path, usecols=["tic", "player", "health"])
        dmg = deaths = 0
        for _, g in pl.groupby("player"):
            # clip at 0: telefrags and gibbing push health far below zero
            h = np.clip(g.sort_values("tic")["health"].to_numpy(), 0, None)
            dh = np.diff(h)
            dmg += -dh[dh < 0].sum()
            deaths += int(((h[:-1] > 0) & (h[1:] <= 0)).sum())
        m["player dmg/min"] = dmg / seconds * 60
        m["player deaths/min"] = deaths / seconds * 60
    return m


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    folder = sys.argv[1]
    prefix = sys.argv[2] if len(sys.argv) > 2 else ""
    rows = []
    for path in sorted(glob.glob(os.path.join(folder, "*_stats.csv"))):
        name = os.path.basename(path)[: -len("_stats.csv")]
        mm = re.search(r"_([a-z0-9]+)_(stock|shared)_r(\d+)_map\d+$", name)
        if not mm or (prefix and prefix not in name):
            continue
        meas = run_measures(path[: -len("_stats.csv")])
        if meas:
            rows.append({"map": mm.group(1), "rng": mm.group(2), "run": int(mm.group(3)), **meas})
    if not rows:
        sys.exit("No runs found.")
    df = pd.DataFrame(rows)
    measures = [c for c in df.columns if c not in ("map", "rng", "run")]
    for mp, g in df.groupby("map"):
        print(f"\n== {mp}  (runs: stock {sum(g.rng == 'stock')}, shared {sum(g.rng == 'shared')})")
        print(f"{'measure':<20}{'stock':>18}{'shared':>18}{'change':>10}{'p':>8}")
        for meas in measures:
            a = g[g.rng == "stock"][meas].dropna()
            b = g[g.rng == "shared"][meas].dropna()
            if len(a) == 0 or len(b) == 0:
                continue
            ch = 100 * (b.mean() - a.mean()) / a.mean() if a.mean() else np.nan
            p = sstats.ttest_ind(a, b, equal_var=False).pvalue if (sstats and len(a) > 1 and len(b) > 1) else np.nan
            print(f"{meas:<20}{a.mean():>10.3f} ± {a.std():<5.2f}{b.mean():>10.3f} ± {b.std():<5.2f}{ch:>9.1f}%{p:>8.2f}")
    out = os.path.join(folder, "compare_rng_per_run.csv")
    df.to_csv(out, index=False)
    print(f"\nPer-run values: {out}")


if __name__ == "__main__":
    main()
