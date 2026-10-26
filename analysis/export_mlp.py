#!/usr/bin/env python3
"""Train the direction MLP on logged decisions and export it for the server.

Usage:
    python3 analysis/export_mlp.py <runs-folder> <out-model.txt> [tag-filter] [--max N] [--dice]

Trains the same model as `train_direction_model.py` ("mlp": 2 hidden layers,
64 and 32 ReLU units, 9 output classes) on all decisions found, and writes a
plain-text file that engine/src/smartreckoning/sr_model.cpp reads:

    SRMLP 1
    features <n> <name_1> ... <name_n>
    mean <n numbers>                 (StandardScaler mean)
    scale <n numbers>                (StandardScaler scale)
    layers <k>
    layer <in> <out> <relu|identity>
    <in*out weights, row-major: weight[i][j] from input i to unit j>
    <out biases>
    ... (k times)
    classes <9 class labels, the order of the output units>

The prediction is the class of the largest output (no sampling, so it is
deterministic). The feature order must match SR_DirectionFeatures() in C++;
FEATURE_NAMES below is the contract between the two.
"""

import importlib.util
import os
import sys

import numpy as np
from sklearn.neural_network import MLPClassifier
from sklearn.preprocessing import StandardScaler

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("tdm", os.path.join(HERE, "train_direction_model.py"))
tdm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tdm)

FEATURE_NAMES = (
    [f"old_{d}" for d in range(9)] + [f"free_{d}" for d in range(8)] +
    ["has_target", "t_ux", "t_uy", "t_logdist", "t_ax", "t_ay", "t_ydom", "target_is_player",
     "timer_expired", "blocked_line", "blocked_mobj", "blocked_by_monster", "free_count",
     "near64", "near128", "speed", "chasegoal", "frightened"]
)
DICE_NAMES = ["shared", "dice_swap", "dice_sweep"]  # with --dice (shared random numbers)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    max_n = 400_000
    dice = "--dice" in sys.argv
    if "--max" in sys.argv:
        max_n = int(sys.argv[sys.argv.index("--max") + 1])
        args = [a for a in args if a != str(max_n)]
    if len(args) < 2:
        sys.exit(__doc__)
    folder, out = args[0], args[1]
    filt = args[2] if len(args) > 2 else ""

    df = tdm.load(folder, filt)
    X = tdm.features(df, dice=dice)
    names = FEATURE_NAMES + (DICE_NAMES if dice else [])
    assert list(X.columns) == names, "feature order changed: update FEATURE_NAMES and the C++ side"
    y = df["new_dir"].to_numpy()
    idx = tdm.subsample(np.arange(len(df)), max_n)
    print(f"Training on {len(idx):,} of {len(df):,} decisions")

    scaler = StandardScaler().fit(X.to_numpy()[idx])
    model = MLPClassifier(hidden_layer_sizes=(64, 32), max_iter=60, early_stopping=True,
                          random_state=0, batch_size=512)
    model.fit(scaler.transform(X.to_numpy()[idx]), y[idx])
    acc = (model.predict(scaler.transform(X.to_numpy())) == y).mean()
    print(f"Accuracy on all logged decisions (mostly training data): {acc:.1%}")

    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, "w") as f:
        f.write("SRMLP 1\n")
        f.write(f"features {len(names)} " + " ".join(names) + "\n")
        f.write("mean " + " ".join(f"{v:.9g}" for v in scaler.mean_) + "\n")
        f.write("scale " + " ".join(f"{v:.9g}" for v in scaler.scale_) + "\n")
        n = len(model.coefs_)
        f.write(f"layers {n}\n")
        for k, (W, b) in enumerate(zip(model.coefs_, model.intercepts_)):
            act = "relu" if k < n - 1 else "identity"
            f.write(f"layer {W.shape[0]} {W.shape[1]} {act}\n")
            f.write(" ".join(f"{v:.9g}" for v in W.ravel()) + "\n")
            f.write(" ".join(f"{v:.9g}" for v in b) + "\n")
        f.write("classes " + " ".join(str(int(c)) for c in model.classes_) + "\n")
    params = sum(W.size + b.size for W, b in zip(model.coefs_, model.intercepts_))
    print(f"Wrote {out}: {params:,} parameters, classes {list(model.classes_)}")


if __name__ == "__main__":
    main()
