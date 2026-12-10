"""Hard-negative mining: score every 200 ms window of non-sneeze audio and keep the confusing ones.

python -m ml.sneeze.mine --run <run dir> --manifest <manifest.csv> --split train --out <file.npz>

Windows are cut exactly like the firmware evaluates them (0.972 s, every 200 ms) from one split's
non-sneeze clips (whole VocalSound clips, random chunks of long MUSAN and device files). Windows whose
sneeze score reaches --min-score are kept as int16 audio with their class, at most --cap per source label
(highest scores first), for `train.py --hard`.
"""
import argparse
import heapq
from collections import Counter
from pathlib import Path

import numpy as np
import torch

from . import config as c
from .augment import pcm, read_audio
from .data import read_csv
from .train import batch_features, load_run

STEP = c.EVAL_STEP * c.HOP  # 200 ms, the firmware's evaluation step
BATCH = 512


def windows(x, offset=0):
    """Evaluation-aligned windows over one clip; a short clip is zero-padded to one window."""
    if len(x) < c.SAMPLES:
        x = np.pad(x, (0, c.SAMPLES - len(x)))
    starts = range(offset, len(x) - c.SAMPLES + 1, STEP)
    return [x[s:s + c.SAMPLES] for s in starts] or [x[:c.SAMPLES]]


def candidates(manifest, split):
    return [r for r in read_csv(manifest) if r["split"] == split and r["label"] != "sneeze_mark"
            and int(r["class_index"]) != c.SNEEZE and r["source"] in ("vocalsound", "musan", "device")]


@torch.inference_mode()
def mine(run, manifest, split, out, chunk_s=60., min_score=0.3, cap=2000, seed=0):
    if cap < 0:
        raise ValueError("cap must be nonnegative")
    model, _ = load_run(run)
    dev = next(model.parameters()).device
    rng = np.random.default_rng(seed)
    rows = candidates(manifest, split)
    kept, scanned, qualified = {}, Counter(), Counter()
    pending = []

    def flush():
        if not pending:
            return
        waves = [pcm(w) for w, _, _ in pending]
        probs = model(batch_features(waves, dev))[:, c.SNEEZE].cpu().numpy()
        for (_, key, k), p, wave in zip(pending, probs, waves):
            scanned[key] += 1
            if p >= min_score:
                qualified[key] += 1
                heap = kept.setdefault(key, [])
                # Earlier equal scores win, as in the original stable sort.
                item = (float(p), -scanned[key], wave, k)
                if len(heap) < cap:
                    heapq.heappush(heap, item)
                elif heap and p > heap[0][0]:
                    heapq.heapreplace(heap, item)
        pending.clear()

    for n, row in enumerate(rows, 1):
        long_file = row["source"] != "vocalsound"
        x = read_audio(row, rng, seconds=chunk_s if long_file else None).astype(np.float32)
        key = f'{row["source"]}/{row["label"]}'
        for w in windows(x, int(rng.integers(STEP))):
            pending.append((w, key, int(row["class_index"])))
            if len(pending) >= BATCH:
                flush()
        if n % 2000 == 0:
            print(f"{n}/{len(rows)} clips scanned", flush=True)
    flush()

    audio, classes, keys, scores = [], [], [], []
    print(f"{'source/label':28} {'windows':>8} {'>=min':>7} {'kept':>6}")
    for key in sorted(scanned):
        items = sorted(kept.get(key, []), reverse=True)
        for p, _, wave, k in items:
            audio.append(wave)
            classes.append(k)
            keys.append(key)
            scores.append(p)
        print(f"{key:28} {scanned[key]:8} {qualified[key]:7} {len(items):6}")
    if not audio:
        raise ValueError("no window reached the minimum score; nothing to save")
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    np.savez(out, audio=np.stack(audio), class_index=np.array(classes, np.int64),
             key=np.array(keys), score=np.array(scores, np.float32))
    print(f"Saved {len(audio)} hard negatives to {out}")


def load_hard(path):
    """Return (audio int16 [N, SAMPLES], class_index int64 [N]) from a mine.py file."""
    with np.load(path) as data:
        audio, classes = data["audio"], data["class_index"]
    if audio.ndim != 2 or audio.shape[1] != c.SAMPLES or audio.dtype != np.int16:
        raise ValueError(f"{path}: expected int16 windows of {c.SAMPLES} samples")
    if (classes == c.SNEEZE).any():
        raise ValueError(f"{path}: hard negatives must not be sneezes")
    return audio, classes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--run", required=True, type=Path)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--split", default="train", choices=("train", "val"))
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--chunk-seconds", default=60., type=float)
    parser.add_argument("--min-score", default=0.3, type=float)
    parser.add_argument("--cap", default=2000, type=int)
    parser.add_argument("--seed", default=0, type=int)
    args = parser.parse_args()
    mine(args.run, args.manifest, args.split, args.out, args.chunk_seconds, args.min_score, args.cap, args.seed)
