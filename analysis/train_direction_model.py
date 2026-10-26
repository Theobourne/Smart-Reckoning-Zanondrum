#!/usr/bin/env python3
"""First offline experiment for Step 3: predict a monster's new direction.

Usage:
    python3 analysis/train_direction_model.py <runs-folder> [tag-filter] [--out results.json]

Reads every *_decisions.csv in the folder (one row per P_NewChaseDir call,
written by the server with sr_log_decisions 1). Each row is one direction
decision, and each decision costs one MoveThing message today. A predictor
that both server and client run would save that message whenever it is right.

Only features the client could know are used: the monster's position and old
direction, its target's offset (players are synchronised), which of the 8
directions are free (the client has the map and roughly the other monsters),
crowding, and what blocked the last move (the client runs the same walking
code). The random step counter (movecount) is NOT a feature. Its only use is
the timing of a decision, which the server could send along in one byte.

Predictors compared (all predict one of 9 classes: 8 directions + "none"):
  same      keep the old direction
  direct    head for the target: diagonal if both offsets > 10 units, else the
            dominant axis (the first step of P_NewChaseDir)
  doomrule  Doom's P_NewChaseDir with the random parts replaced by their most
            likely outcome, using the logged free-direction mask
  mlp       a small neural network (scikit-learn MLP, 2 hidden layers)
  gbt       gradient-boosted trees, as a strong non-neural reference
  hybrid    the same MLP, also given the doomrule guess as input, so it only
            has to learn where the rule goes wrong

Evaluation:
  split A  train on run r1 of every map, test on run r2 (same maps, new runs)
  split B  leave one map out: train on all other maps, test on that map
Accuracy = share of decisions predicted exactly = share of direction messages
that could be skipped (before any tolerance for wrong guesses).

Needs: numpy, pandas, scikit-learn.
"""

import glob
import json
import os
import re
import sys
import time
import warnings

import numpy as np
import pandas as pd
from sklearn.ensemble import HistGradientBoostingClassifier
from sklearn.neural_network import MLPClassifier
from sklearn.preprocessing import StandardScaler

EAST, NE, NORTH, NW, WEST, SW, SOUTH, SE, NODIR = range(9)
OPPOSITE = [WEST, SW, SOUTH, SE, EAST, NE, NORTH, NW, NODIR]
DIAGS = [NW, NE, SW, SE]  # indexed by ((dy < 0) << 1) + (dx > 0)


# ----------------------------------------------------------------------------
# Data

def load(folder, filt):
    frames = []
    for path in sorted(glob.glob(os.path.join(folder, "*_decisions.csv"))):
        name = os.path.basename(path)
        if filt and filt not in name:
            continue
        m = re.search(r"_r(\d+)_map\d+_decisions\.csv$", name)
        mp = re.search(r"_(map\d\d|nuts)_", name)
        if not m or not mp:
            continue
        df = pd.read_csv(path, on_bad_lines="skip")
        # A run that was killed can end in a half-written line: drop incomplete rows.
        df = df.dropna()
        if df.empty:
            continue
        df = df.dropna(subset=["new_dir"]) if "new_dir" in df else df
        for c in ("old_dir", "new_dir", "free_mask", "movecount"):
            df[c] = df[c].astype(np.int64)
        df["map"], df["run"] = mp.group(1), int(m.group(1))
        df["rng"] = "shared" if "_shared_" in name else "stock"
        frames.append(df)
    if not frames:
        sys.exit("No *_decisions.csv files found.")
    return pd.concat(frames, ignore_index=True)


def features(df, dice=False):
    """Client-knowable features as a numeric matrix.

    With dice=True three more columns are added for runs with shared random
    numbers (sr_shared_rng 1): whether they were in use, and the outcome of
    the two random choices of P_DoNewChaseDir (axis swap: draw > 200; search
    order: draw & 1). A client can compute these; for stock runs they are 0.
    """
    X = pd.DataFrame(index=df.index)
    for d in range(9):
        X[f"old_{d}"] = (df["old_dir"] == d).astype(np.float32)
    mask = df["free_mask"].to_numpy(dtype=np.int64)
    for d in range(8):
        X[f"free_{d}"] = ((mask >> d) & 1).astype(np.float32)
    has_t = df["target_dist"] > 0
    dist = df["target_dist"].where(has_t, 0.0)
    X["has_target"] = has_t.astype(np.float32)
    X["t_ux"] = np.where(has_t, df["target_dx"] / dist.replace(0, 1), 0.0)
    X["t_uy"] = np.where(has_t, df["target_dy"] / dist.replace(0, 1), 0.0)
    X["t_logdist"] = np.log1p(dist)
    X["t_ax"] = np.sign(df["target_dx"]) * (df["target_dx"].abs() > 10)
    X["t_ay"] = np.sign(df["target_dy"]) * (df["target_dy"].abs() > 10)
    X["t_ydom"] = (df["target_dy"].abs() > df["target_dx"].abs()).astype(np.float32)
    X["target_is_player"] = df["target_is_player"].astype(np.float32)
    X["timer_expired"] = df["timer_expired"].astype(np.float32)
    X["blocked_line"] = df["blocked_line"].astype(np.float32)
    X["blocked_mobj"] = df["blocked_mobj"].astype(np.float32)
    X["blocked_by_monster"] = df["blocked_by_monster"].astype(np.float32)
    X["free_count"] = df["free_count"].astype(np.float32)
    X["near64"] = np.log1p(df["near64"])
    X["near128"] = np.log1p(df["near128"])
    X["speed"] = df["speed"].astype(np.float32)
    X["chasegoal"] = df["chasegoal"].astype(np.float32)
    X["frightened"] = df["frightened"].astype(np.float32)
    if dice:
        shared = df["shared"].fillna(0).to_numpy() if "shared" in df else np.zeros(len(df))
        swap = df["dice_swap"].fillna(-1).to_numpy() if "dice_swap" in df else -np.ones(len(df))
        sweep = df["dice_sweep"].fillna(-1).to_numpy() if "dice_sweep" in df else -np.ones(len(df))
        on = shared == 1
        X["shared"] = on.astype(np.float32)
        X["dice_swap"] = (on & (swap > 200)).astype(np.float32)
        X["dice_sweep"] = (on & (np.mod(sweep, 2) == 1)).astype(np.float32)
    return X.astype(np.float32)


# ----------------------------------------------------------------------------
# Rule-based predictors

def pred_same(df):
    return df["old_dir"].to_numpy()


def _axes(dx, dy):
    d1 = EAST if dx > 10 else WEST if dx < -10 else NODIR
    d2 = SOUTH if dy < -10 else NORTH if dy > 10 else NODIR
    return d1, d2


def pred_direct(df):
    out = np.empty(len(df), dtype=np.int64)
    for i, (dx, dy, has) in enumerate(zip(df["target_dx"], df["target_dy"], df["target_dist"] > 0)):
        if not has:
            out[i] = NODIR
            continue
        d1, d2 = _axes(dx, dy)
        if d1 != NODIR and d2 != NODIR:
            out[i] = DIAGS[((dy < 0) << 1) + (dx > 0)]
        else:
            out[i] = d1 if d1 != NODIR else d2
    return out


def pred_doomrule(df):
    """P_NewChaseDir with known free directions and the random choices fixed.

    Random parts replaced: the d1/d2 swap (pr_newchasedir() > 200, ~22%) is
    ignored, and the final sweep over all directions starts from east instead
    of a random end.
    """
    out = np.empty(len(df), dtype=np.int64)
    cols = zip(df["target_dx"], df["target_dy"], df["target_dist"] > 0, df["old_dir"], df["free_mask"])
    for i, (dx, dy, has, old, mask) in enumerate(cols):
        def free(d):
            return d != NODIR and (mask >> d) & 1
        turnaround = OPPOSITE[old]
        choice = NODIR
        if has:
            d1, d2 = _axes(dx, dy)
            if d1 != NODIR and d2 != NODIR:
                diag = DIAGS[((dy < 0) << 1) + (dx > 0)]
                if diag != turnaround and free(diag):
                    out[i] = diag
                    continue
            if abs(dy) > abs(dx):
                d1, d2 = d2, d1
            if d1 == turnaround:
                d1 = NODIR
            if d2 == turnaround:
                d2 = NODIR
            for d in (d1, d2, old):
                if d != NODIR and d != turnaround and free(d):
                    choice = d
                    break
        if choice == NODIR:
            for d in range(8):
                if d != turnaround and free(d):
                    choice = d
                    break
        if choice == NODIR and free(turnaround):
            choice = turnaround
        out[i] = choice
    return out


RULES = {"same": pred_same, "direct": pred_direct, "doomrule": pred_doomrule}


# ----------------------------------------------------------------------------
# Learned predictors

def make_models():
    return {
        "hybrid": lambda: MLPClassifier(hidden_layer_sizes=(64, 32), max_iter=60, early_stopping=True,
                                        random_state=0, batch_size=512),
        "mlp": lambda: MLPClassifier(hidden_layer_sizes=(64, 32), max_iter=60, early_stopping=True,
                                     random_state=0, batch_size=512),
        "gbt": lambda: HistGradientBoostingClassifier(max_iter=200, learning_rate=0.1, random_state=0),
    }


def fit_predict(kind, Xtr, ytr, Xte):
    model = make_models()[kind]()
    if kind in ("mlp", "hybrid"):
        scaler = StandardScaler().fit(Xtr)
        model.fit(scaler.transform(Xtr), ytr)
        return model.predict(scaler.transform(Xte))
    model.fit(Xtr, ytr)
    return model.predict(Xte)


def subsample(idx, n, seed=0):
    if len(idx) <= n:
        return idx
    return np.random.default_rng(seed).choice(idx, n, replace=False)


# ----------------------------------------------------------------------------

def evaluate(df, X, XH, y, train_idx, test_idx, max_train):
    res = {}
    te = df.loc[test_idx]
    for name, fn in RULES.items():
        res[name] = float((fn(te) == y[test_idx]).mean())
    tr = subsample(train_idx, max_train)
    for kind in make_models():
        t0 = time.time()
        M = XH if kind == "hybrid" else X
        p = fit_predict(kind, M.loc[tr].to_numpy(), y[tr], M.loc[test_idx].to_numpy())
        res[kind] = float((p == y[test_idx]).mean())
        res[kind + "_seconds"] = round(time.time() - t0, 1)
    res["n_train"], res["n_test"] = int(len(tr)), int(len(test_idx))
    return res


def main():
    warnings.filterwarnings("ignore", category=UserWarning)
    warnings.filterwarnings("ignore", module="sklearn")
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    out = sys.argv[sys.argv.index("--out") + 1] if "--out" in sys.argv else None
    if out:
        args = [a for a in args if a != out]
    if not args:
        sys.exit(__doc__)
    folder, filt = args[0], (args[1] if len(args) > 1 else "")
    max_train = 300_000

    df = load(folder, filt)
    X = features(df)
    rule = pred_doomrule(df)
    XH = X.copy()
    for d in range(9):
        XH[f"rule_{d}"] = (rule == d).astype(np.float32)
    y = df["new_dir"].to_numpy()
    print(f"Decisions: {len(df):,} from {df.groupby(['map', 'run']).ngroups} runs")
    print(df.groupby("map").size().rename("decisions").to_string(), "\n")
    print("Share of decisions that keep the old direction: "
          f"{(df['new_dir'] == df['old_dir']).mean():.1%}; timer-triggered: {df['timer_expired'].mean():.1%}\n")

    results = {"split_A_by_map": {}, "split_B_leave_map_out": {}}
    cols = ["same", "direct", "doomrule", "mlp", "gbt", "hybrid"]

    print("Split A: train on run 1, test on run 2 (accuracy = share of direction messages saved)")
    print(f"{'map':<8}" + "".join(f"{c:>10}" for c in cols) + f"{'n_test':>10}")
    for m in sorted(df["map"].unique()):
        tr = df.index[(df["run"] == 1)]
        te = df.index[(df["run"] == 2) & (df["map"] == m)]
        if len(te) == 0:
            continue
        r = evaluate(df, X, XH, y, tr, te, max_train)
        results["split_A_by_map"][m] = r
        print(f"{m:<8}" + "".join(f"{r[c]:>10.1%}" for c in cols) + f"{r['n_test']:>10,}")

    print("\nSplit B: leave one map out (train on the other maps, both runs)")
    print(f"{'map':<8}" + "".join(f"{c:>10}" for c in cols) + f"{'n_test':>10}")
    for m in sorted(df["map"].unique()):
        tr = df.index[df["map"] != m]
        te = df.index[df["map"] == m]
        r = evaluate(df, X, XH, y, tr, te, max_train)
        results["split_B_leave_map_out"][m] = r
        print(f"{m:<8}" + "".join(f"{r[c]:>10.1%}" for c in cols) + f"{r['n_test']:>10,}")

    if out:
        with open(out, "w") as f:
            json.dump(results, f, indent=2)
        print(f"\nResults written to {out}")


if __name__ == "__main__":
    main()
