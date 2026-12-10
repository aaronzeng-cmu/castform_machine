"""Train C2 with balanced batches and select an operating point on validation clips."""
import argparse
import csv
import json
from pathlib import Path
import random

import numpy as np
import torch
from torch import nn
from sklearn.metrics import roc_curve

from . import config as c
from .augment import Acoustics, clip_window, pcm, specaugment
from .data import read_csv
from .features import torch_features
from .model import SneezeNet

BATCH = 48


def device():
    return torch.device("cuda" if torch.cuda.is_available() else "cpu")


def save_json(path, obj):
    Path(path).write_text(json.dumps(obj, indent=2, allow_nan=False) + "\n", encoding="utf-8")


def load_run(run):
    checkpoint = torch.load(Path(run)/"best.pt", weights_only=True, map_location="cpu")
    model = SneezeNet(checkpoint["widths"])
    model.load_state_dict(checkpoint["model"])
    return model.to(device()).eval(), checkpoint


def batch_features(waves, dev):
    return torch_features(torch.from_numpy(np.stack(waves)).to(dev))


@torch.inference_mode()
def predict(model, rows, acoustics=None, seed=0):
    model.eval()
    rng = np.random.default_rng(seed)
    probs = []
    for start in range(0, len(rows), BATCH):
        waves = []
        for row in rows[start:start+BATCH]:
            x = clip_window(row)
            if acoustics is not None:
                x = acoustics.apply(x, rng, training=False)
            waves.append(pcm(x))
        batch = batch_features(waves, next(model.parameters()).device)
        probs.append(model(batch).cpu().numpy())
    return np.concatenate(probs) if probs else np.empty((0, len(c.CLASSES)))


def select_threshold(labels, scores):
    if not labels.any() or labels.all():
        raise ValueError("validation requires sneeze and non-sneeze clips")
    fpr, recall, thresholds = roc_curve(labels, scores, drop_intermediate=False)
    eligible = np.flatnonzero((fpr <= 0.02) & np.isfinite(thresholds))
    if len(eligible):
        # Ties favor fewer false positives, then the more conservative threshold.
        best = max(eligible, key=lambda i: (recall[i], -fpr[i], thresholds[i]))
        t = float(thresholds[best])
    else:
        t = 1.0
    hits = scores >= t
    tp = int(np.sum(hits & labels))
    fp = int(np.sum(hits & ~labels))
    return t, tp/int(labels.sum()), tp/max(1, tp+fp), fp/int((~labels).sum())


def balanced_batches(pools, count, rng):
    # Rotating remainder also balances partial final batches.
    for start in range(0, count, BATCH):
        classes = np.arange(start, min(start+BATCH, count)) % len(pools)
        rng.shuffle(classes)
        yield [pools[k][int(rng.integers(len(pools[k])))] for k in classes]


@torch.inference_mode()
def predict_windows(model, audio):
    """Sneeze scores for ready-cut int16 windows (hard negatives)."""
    model.eval()
    dev = next(model.parameters()).device
    scores = [model(batch_features(list(audio[s:s+BATCH]), dev))[:, c.SNEEZE].cpu().numpy()
              for s in range(0, len(audio), BATCH)]
    return np.concatenate(scores) if scores else np.empty(0)


def training_example(row, rng, hard, hard_fraction):
    """One raw training waveform and its class; non-sneeze draws may become hard negatives."""
    k = int(row["class_index"])
    if hard is not None and k != c.SNEEZE and rng.random() < hard_fraction:
        i = int(rng.integers(len(hard[0])))
        return hard[0][i].astype(np.float32) / c.PCM_SCALE, int(hard[1][i])
    return clip_window(row, rng, speed=True), k


def load_hard_sets(paths):
    """Concatenate one or more mine.py files (a single path is accepted too)."""
    from .mine import load_hard
    if isinstance(paths, (str, Path)):
        paths = [paths]
    sets = [load_hard(p) for p in paths]
    return np.concatenate([a for a, _ in sets]), np.concatenate([k for _, k in sets])


def train(manifest, out, epochs, limit, seed, widths, hard_path=None, hard_fraction=0.3, hard_val_path=None,
          select="clip", stream_hours=2., stream_every=5, max_false_per_hour=1., init=None, lr=0.001):
    torch.manual_seed(seed)
    random.seed(seed)
    rng = np.random.default_rng(seed)
    rows = [r for r in read_csv(manifest) if r["label"] != "sneeze_mark"]
    pools = [[r for r in rows if r["split"] == "train" and int(r["class_index"]) == k]
             for k in range(len(c.CLASSES))]
    missing = [c.CLASSES[k] for k, pool in enumerate(pools) if not pool]
    if missing:
        raise ValueError("missing training classes: " + ", ".join(missing))
    val = [r for r in rows if r["split"] == "val"]
    val_labels = np.array([int(r["class_index"]) == c.SNEEZE for r in val], dtype=bool)
    hard = load_hard_sets(hard_path) if hard_path else None
    hard_val = load_hard_sets(hard_val_path)[0] if hard_val_path else None
    acoustics = Acoustics(manifest, rows, "train")
    count = sum(map(len, pools))
    if limit is not None:
        count = min(count, limit)
    if epochs <= 0 or count <= 0:
        raise ValueError("epochs and example count must be positive")
    if select not in ("clip", "stream"):
        raise ValueError("select must be 'clip' or 'stream'")
    dev = device()
    print(f"Training on {dev} ({torch.cuda.get_device_name() if dev.type == 'cuda' else 'CPU'}), "
          f"{count} draws/epoch, {len(val)} validation clips, "
          f"{0 if hard is None else len(hard[0])} hard negatives (fraction {hard_fraction}), "
          f"{0 if hard_val is None else len(hard_val)} hard validation windows, select by {select}", flush=True)
    model = SneezeNet(widths).to(dev)
    if init is not None:
        start = torch.load(Path(init), weights_only=True, map_location="cpu")
        if tuple(start["widths"]) != tuple(widths):
            raise ValueError(f"--init has widths {tuple(start['widths'])}, but --widths is {tuple(widths)}")
        model.load_state_dict(start["model"])
        print(f"Starting from {init} (epoch {start.get('epoch')})", flush=True)
    optimizer = torch.optim.AdamW(model.parameters(), lr=lr)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer, T_max=epochs)
    criterion = nn.CrossEntropyLoss(label_smoothing=0.05)
    out.mkdir(parents=True, exist_ok=True)
    settings = dict(widths=widths, seed=seed, epochs=epochs, limit=limit, classes=c.CLASSES,
                    manifest=str(manifest.resolve()), device=str(dev), batch_size=BATCH,
                    hard=[str(p) for p in hard_path] if isinstance(hard_path, (list, tuple))
                    else (str(hard_path) if hard_path else None), hard_fraction=hard_fraction,
                    hard_val=str(hard_val_path) if hard_val_path else None, select=select,
                    stream_hours=stream_hours, max_false_per_hour=max_false_per_hour,
                    init=str(init) if init else None, lr=lr)
    best = (-1., -float("inf"))
    fields = ("epoch loss val_recall val_precision val_fpr threshold hard_val_fpr "
              "stream_recall stream_false_per_hour stream_threshold").split()

    def checkpoint(name, epoch, threshold):
        torch.save(dict(model=model.state_dict(), widths=widths, threshold=threshold,
                        manifest=settings["manifest"], epoch=epoch), out/name)

    with (out/"train_log.csv").open("w", newline="") as log:
        writer = csv.DictWriter(log, fieldnames=fields, restval="")
        writer.writeheader()
        for epoch in range(1, epochs+1):
            model.train()
            total_loss = 0.
            for batch in balanced_batches(pools, count, rng):
                examples = [training_example(r, rng, hard, hard_fraction) for r in batch]
                waves = [pcm(acoustics.apply(x, rng, training=True)) for x, _ in examples]
                features = specaugment(batch_features(waves, dev), rng)
                targets = torch.tensor([k for _, k in examples], device=dev)
                optimizer.zero_grad(set_to_none=True)
                loss = criterion(model.logits(features), targets)
                loss.backward()
                optimizer.step()
                total_loss += loss.item()*len(batch)
            scheduler.step()
            scores = predict(model, val)[:, c.SNEEZE]
            t, recall, precision, fpr = select_threshold(val_labels, scores)
            record = dict(epoch=epoch, loss=total_loss/count, val_recall=recall, val_precision=precision,
                          val_fpr=fpr, threshold=t)
            if hard_val is not None:
                record["hard_val_fpr"] = float(np.mean(predict_windows(model, hard_val) >= t))
            point = None
            if select == "stream" and (epoch % stream_every == 0 or epoch == epochs):
                from .stream_sim import recommend, sweep
                model.eval()
                curve, _ = sweep(model, rows, stream_hours, split="val", seed=seed)
                point = recommend(curve, max_false_per_hour)
                if point is not None:
                    record.update(stream_recall=point["recall"], stream_false_per_hour=point["false_per_hour"],
                                  stream_threshold=point["threshold"])
            writer.writerow(record)
            log.flush()
            print(record, flush=True)
            checkpoint("last.pt", epoch, t if point is None else point["threshold"])
            if select == "clip":
                improved = fpr <= 0.02 and (recall, precision) > best
                key, chosen = (recall, precision), t
            else:
                improved = point is not None and (point["recall"], -point["false_per_hour"]) > best
                key, chosen = (None if point is None else (point["recall"], -point["false_per_hour"]),
                               None if point is None else point["threshold"])
            if improved:
                best = key
                settings.update(best_epoch=epoch, threshold=chosen)
                checkpoint("best.pt", epoch, chosen)
                save_json(out/"config.json", settings)
    if best[0] < 0:
        raise ValueError("no checkpoint met the validation false-positive constraint")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--out", default=c.RUNS/"sneeze", type=Path)
    parser.add_argument("--epochs", type=int, default=30)
    parser.add_argument("--limit", type=int)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--widths", default=",".join(map(str, c.WIDTHS)))
    parser.add_argument("--hard", type=Path, nargs="+", help="mine.py file(s) of training hard negatives")
    parser.add_argument("--init", type=Path, help="start from this checkpoint (best.pt or last.pt)")
    parser.add_argument("--lr", type=float, default=0.001, help="AdamW learning rate (cosine schedule)")
    parser.add_argument("--hard-fraction", type=float, default=0.3,
                        help="share of non-sneeze draws replaced by a hard negative")
    parser.add_argument("--hard-val", type=Path, help="mine.py file of validation hard negatives (reported)")
    parser.add_argument("--select", choices=("clip", "stream"), default="clip",
                        help="checkpoint choice: clip recall at <= 2%% FPR, or streaming recall on a val stream")
    parser.add_argument("--stream-hours", type=float, default=2.)
    parser.add_argument("--stream-every", type=int, default=5)
    parser.add_argument("--max-false-per-hour", type=float, default=1.)
    args = parser.parse_args()
    train(args.manifest, args.out, args.epochs, args.limit, args.seed, tuple(map(int, args.widths.split(","))),
          args.hard, args.hard_fraction, args.hard_val, args.select, args.stream_hours, args.stream_every,
          args.max_false_per_hour, args.init, args.lr)


if __name__ == "__main__":
    main()

