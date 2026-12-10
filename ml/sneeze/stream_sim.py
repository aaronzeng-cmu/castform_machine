"""Run two continuous, sample-aligned passes over the same held-out background."""
import argparse
from pathlib import Path

import numpy as np
import torch

from . import config as c
from .augment import read_audio, pcm
from .data import read_csv
from .decision import Decision
from .features import FrameStream, normalize_window
from .train import load_run, save_json


def chime(sunny):
    pieces = []
    for freq, ms in ((660 if sunny else 440, 170), (0, 30), (880 if sunny else 330, 210), (0, 100)):
        n = ms*c.RATE//1000
        t = np.arange(n)
        envelope = np.minimum(160, np.minimum(t, n-t)) / 160
        samples = np.trunc(2400*envelope*np.sin(t*2*np.pi*freq/c.RATE))
        pieces.append(samples.astype(np.float32)/32768)
    return np.concatenate(pieces)


def background(rows, total, seed, split="test"):
    rng = np.random.default_rng(seed)
    pools = {}
    for row in rows:
        if row["split"] != split or row["label"] == "sneeze_mark" or int(row["class_index"]) == c.SNEEZE:
            continue
        if row["source"] in ("musan", "vocalsound", "device"):
            pools.setdefault((row["source"], row["label"]), []).append(row)
    if not pools:
        raise ValueError("stream needs held-out background audio")
    sources = [*pools, ("chime", "sunny"), ("chime", "rainy")]
    while total > 0:
        for i in rng.permutation(len(sources)):
            key = sources[i]
            if key[0] == "chime":
                x = chime(key[1] == "sunny")
            else:
                pool = pools[key]
                x = read_audio(pool[int(rng.integers(len(pool)))], rng, seconds=10.)
            x = x[:total]
            yield x
            total -= len(x)
            if total == 0:
                return


def blocks(pieces, length=30*c.RATE):
    buffer = np.empty(length, np.float32)
    filled = 0
    for x in pieces:
        while len(x):
            n = min(len(x), length-filled)
            buffer[filled:filled+n] = x[:n]
            filled += n
            x = x[n:]
            if filled == length:
                yield buffer
                filled = 0
    if filled:
        yield buffer[:filled]


def sneeze_event(row):
    x = read_audio(row)
    # Ignore leading and trailing quiet in the source when measuring end latency.
    active = np.flatnonzero(abs(x) >= max(1/32768, float(np.max(abs(x)))*0.02))
    return x[active[0]:active[-1]+1] if len(active) else np.empty(0)


def inject(x, origin, positives, events, rng, next_start):
    # Each block is independently bounded. Defer a near-boundary event to the
    # next block so no sneeze is cut at a processing boundary.
    cursor = max(origin, next_start)
    while cursor < origin + len(x):
        row = positives[int(rng.integers(len(positives)))]
        voice = sneeze_event(row)
        i = cursor-origin
        if i+len(voice) > len(x):
            return origin+len(x)
        room = x[i:i+len(voice)]
        if not len(voice) or np.max(abs(room)) < 1/32768:
            cursor += c.RATE
            continue
        snr = float(rng.uniform(5, 20))
        scale = (np.linalg.norm(room) / np.linalg.norm(voice)) * 10**(snr/20)
        mixture = room + scale*voice
        # A common gain preserves the requested SNR in the int16 stream.
        room[:] = mixture / max(1., np.max(abs(mixture)) / (32767/32768))
        events.append(dict(path=row["path"], start_s=cursor/c.RATE, end_s=(cursor+len(voice))/c.RATE,
                           snr_db=snr))
        cursor += len(voice) + 12*c.RATE
    return cursor


@torch.inference_mode()
def score_stream(model, rows, total, positives=None, seed=0, split="test"):
    stream = FrameStream()
    # A never-triggering detector identifies the union of frames any sweep
    # member could evaluate. A real cooldown can only shrink this set.
    gate = Decision(threshold=float("inf"))
    rng = np.random.default_rng(seed+1)
    history = np.empty((0, c.MELS))
    energy_parts, scores, events = [], {}, []
    origin, next_start = 0, 4*c.RATE
    dev = next(model.parameters()).device
    for x in blocks(background(rows, total, seed, split)):
        if positives is not None:
            next_start = inject(x, origin, positives, events, rng, next_start)
        origin += len(x)
        energies, logs = stream.feed(pcm(x))
        energy_parts.append(energies)
        joined = np.concatenate((history, logs))
        windows, indices = [], []
        for i, energy in enumerate(energies):
            event = gate.push(energy, False, True, lambda: 0.)
            if event["evaluated"]:
                end = len(history)+i+1
                windows.append(normalize_window(joined[end-c.FRAMES:end]))
                indices.append(event["frame"])
        history = joined[-(c.FRAMES-1):].copy()
        if windows:
            tensor = torch.from_numpy(np.array(windows, dtype=np.float32))[:, None]
            probs = torch.cat([model(part.to(dev))[:, c.SNEEZE].cpu()
                               for part in tensor.split(128)])
            scores.update(zip(indices, probs.tolist()))
    return np.concatenate(energy_parts), scores, events


def triggers(energies, scores, threshold):
    detector = Decision(threshold=threshold)
    triggered = []

    def score():
        return scores[detector.frame]

    for energy in energies:
        event = detector.push(energy, False, True, score)
        if event["trigger"]:
            # Frames are consumed when their final 320-sample DMA block arrives.
            end = event["frame"]*c.HOP+c.FFT
            triggered.append(((end+c.HOP-1)//c.HOP)*c.HOP/c.RATE)
    return triggered


def latencies(times, events):
    delays = []
    for event in events:
        idx = np.searchsorted(times, event["start_s"])
        if idx < len(times) and times[idx] <= event["end_s"]+1.:
            delays.append(times[idx]-event["end_s"])
    return delays


THRESHOLDS = [p/100 for p in range(50, 100)] + [0.993, 0.996, 0.998, 0.999]


def sweep(model, rows, hours, split="test", seed=0):
    """Clean and sneeze-injected passes over one split; returns the threshold curve and injections."""
    total = round(hours*3600*c.RATE)
    if total < c.SAMPLES:
        raise ValueError("stream is shorter than one evaluation window")
    positives = [r for r in rows if r["source"] == "vocalsound" and r["split"] == split
                 and int(r["class_index"]) == c.SNEEZE]
    if not positives:
        raise ValueError(f"stream needs VocalSound sneezes in split {split!r}")
    clean, clean_scores, _ = score_stream(model, rows, total, seed=seed, split=split)
    mixed, mixed_scores, events = score_stream(model, rows, total, positives, seed=seed, split=split)
    curve = []
    for t in THRESHOLDS:
        false = triggers(clean, clean_scores, t)
        hits = triggers(mixed, mixed_scores, t)
        delays = latencies(hits, events)
        curve.append(dict(threshold=t, false_triggers=len(false), false_per_hour=len(false)/hours,
                          detections=len(delays), recall=len(delays)/len(events) if events else None,
                          latency_from_end_s=delays))
    return curve, events


def recommend(curve, max_per_hour=0.5):
    """Highest recall with at most max_per_hour false triggers per hour."""
    eligible = [p for p in curve if p["false_per_hour"] <= max_per_hour and p["recall"] is not None]
    return max(eligible, key=lambda p: (p["recall"], -p["false_per_hour"],
                                        -abs(p["threshold"]-c.THRESHOLD)), default=None)


def simulate(run, manifest, hours, split="test", max_per_hour=0.5):
    rows = read_csv(manifest)
    model, _ = load_run(run)
    curve, events = sweep(model, rows, hours, split)
    best = recommend(curve, max_per_hour)
    result = dict(hours=hours, split=split, seed=0, max_false_per_hour=max_per_hour, injections=events,
                  curve=curve, detection_deadline_after_end_s=1.,
                  recommended_threshold=best["threshold"] if best else None, recommended=best)
    name = "stream_report.json" if split == "test" else f"stream_report_{split}.json"
    save_json(run/name, result)
    print(f"{hours:g} h per pass ({split}), {len(events)} injections. Recommended operating point: {best}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", required=True, type=Path)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--hours", default=5., type=float)
    parser.add_argument("--split", default="test", choices=("val", "test"))
    parser.add_argument("--max-false-per-hour", default=0.5, type=float)
    args = parser.parse_args()
    simulate(args.run, args.manifest, args.hours, args.split, args.max_false_per_hour)
