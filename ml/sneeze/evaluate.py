"""Clip-level held-out evaluation at the validation-selected threshold."""
import argparse
from pathlib import Path

import numpy as np
from sklearn.metrics import confusion_matrix

from . import config as c
from .augment import Acoustics
from .data import read_csv
from .train import load_run, predict, save_json


def rate(hits):
    return float(np.mean(hits)) if len(hits) else None


def metrics(rows, probs, threshold):
    truth = np.array([int(row["class_index"]) for row in rows], dtype=int)
    hits = probs[:, c.SNEEZE] >= threshold
    sublabels = np.array([r["label"] for r in rows], dtype=str)
    return dict(count=len(rows), confusion_matrix=confusion_matrix(
        truth, probs.argmax(axis=1), labels=np.arange(len(c.CLASSES))).tolist(),
        sneeze_recall=rate(hits[truth == c.SNEEZE]), fpr=rate(hits[truth != c.SNEEZE]),
        cough_fpr=rate(hits[np.isin(sublabels, ["cough", "coughing"])]),
        laughter_fpr=rate(hits[np.isin(sublabels, ["laughter", "laughing"])]))


def evaluate(run, manifest):
    model, checkpoint = load_run(run)
    threshold = checkpoint["threshold"]
    rows = read_csv(manifest)
    acoustics = Acoustics(manifest, rows, "test")
    result = dict(classes=c.CLASSES, threshold=threshold, augmentation_seed=0,
                  test_rirs=len(acoustics.rooms), test_backgrounds=len(acoustics.backgrounds))
    for name, source, split, effects in (("vocalsound_clean", "vocalsound", "test", None),
            ("vocalsound_augmented", "vocalsound", "test", acoustics), ("esc50", "esc50", "ood_test", None)):
        subset = [r for r in rows if r["source"] == source and r["split"] == split]
        result[name] = metrics(subset, predict(model, subset, effects), threshold)
        print(f"{name}: n={len(subset)}, recall={result[name]['sneeze_recall']}, FPR={result[name]['fpr']}",
              flush=True)
    save_json(run/"metrics.json", result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, required=True)
    parser.add_argument("--manifest", type=Path, required=True)
    args = parser.parse_args()
    evaluate(args.run, args.manifest)
