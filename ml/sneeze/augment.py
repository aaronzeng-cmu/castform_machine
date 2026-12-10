"""Bounded audio reads, peak-aligned crops and split-specific augmentation."""
from functools import lru_cache
from math import gcd
from pathlib import Path

import numpy as np
from scipy import signal
import soundfile as sf

from . import config as c
from .data import read_csv


def pcm(x):
    return np.clip(np.rint(x * c.PCM_SCALE), -c.PCM_SCALE, c.PCM_SCALE-1).astype(np.int16)


def read_audio(row, rng=None, seconds=None):
    """Read at most seconds from the manifest interval, even for hour-long files."""
    with sf.SoundFile(row["path"]) as f:
        rate = f.samplerate
        first = round(float(row.get("start_s") or 0)*rate)
        last = min(len(f), round(float(row["end_s"])*rate)) if row.get("end_s") else len(f)
        count = last-first
        if count <= 0:
            raise ValueError(f"empty audio interval: {row}")
        if seconds is not None:
            count = min(count, max(1, round(seconds*rate)))
            slack = last-first-count
            first += int(rng.integers(slack+1)) if rng is not None else slack//2
        f.seek(first)
        audio = f.read(count, dtype="float32", always_2d=True).mean(axis=1)
    if rate != c.RATE:
        divisor = gcd(rate, c.RATE)
        audio = signal.resample_poly(audio, c.RATE//divisor, rate//divisor)
    return audio


def energy_peak(x):
    # Centre of the loudest 20 ms, including short clips.
    span = min(c.HOP, len(x))
    sums = np.r_[0., np.cumsum(np.square(x, dtype=np.float64))]
    return int(np.argmax(sums[span:] - sums[:-span])) + span//2


def crop(x, start, length=c.SAMPLES):
    out = np.zeros(length, dtype=np.float32)
    lo, hi = max(0, start), min(len(x), start+length)
    if hi > lo:
        out[lo-start:hi-start] = x[lo:hi]
    return out


PEAK_ALIGNED_SOURCES = ("vocalsound", "esc50")
NEGATIVE_PEAK_P = 0.75


def clip_window(row, rng=None, speed=False):
    positive = int(row["class_index"]) == c.SNEEZE
    # Short event clips (coughs, laughs, sniffs) are mostly aligned on their
    # energy peak too, so the hardest confusers are seen the way the gate
    # presents them in the stream; otherwise many windows would be silence.
    event_clip = row.get("source") in PEAK_ALIGNED_SOURCES
    align = positive or (event_clip and (rng is None or rng.random() < NEGATIVE_PEAK_P))
    # Need the entire vocalization to locate its energy peak. Background files
    # are sampled on disk before decoding or resampling.
    x = read_audio(row, rng, seconds=None if (positive or event_clip) else 1.25)
    if speed and rng.random() < 0.3:
        factor = rng.uniform(0.95, 1.05)
        x = signal.resample(x, max(1, round(len(x)/factor)))
    if align:
        position = rng.uniform(0.2, 0.8) if rng is not None else 0.5
        start = energy_peak(x) - int(c.SAMPLES*position)
    else:
        slack = len(x) - c.SAMPLES
        start = slack//2 if rng is None else int(rng.integers(min(0, slack), max(0, slack)+1))
        if rng is not None:
            start += int(rng.integers(-c.HOP, c.HOP+1))
    return crop(x, start)


def mix_at_snr(x, noise, snr):
    sig_power = np.mean(np.square(x, dtype=np.float64))
    noise_power = np.mean(np.square(noise, dtype=np.float64))
    if noise_power < 1e-14:
        return x
    return x + noise * np.sqrt(sig_power / (noise_power * 10**(snr/10)))


class Acoustics:
    def __init__(self, manifest, rows, split):
        path = Path(manifest).with_name("rirs.csv")
        self.rooms = [r for r in read_csv(path) if r["split"] == split] if path.exists() else []
        self.backgrounds = [r for r in rows if r["source"] in ("musan", "device")
                            and r["split"] == split and r["label"] != "sneeze_mark"]

    @staticmethod
    @lru_cache(maxsize=64)
    def impulse(path):
        # Preserve the beginning of the RIR and align its direct sound to t=0.
        with sf.SoundFile(path) as f:
            rate = f.samplerate
            ir = f.read(rate*2, dtype="float32", always_2d=True)[:, 0]
        if rate != c.RATE:
            divisor = gcd(rate, c.RATE)
            ir = signal.resample_poly(ir, c.RATE//divisor, rate//divisor)
        ir = ir[np.argmax(abs(ir)):]
        return ir / max(np.linalg.norm(ir), 1e-8)

    def apply(self, x, rng, training):
        if self.rooms and (not training or rng.random() < 0.5):
            ir = self.impulse(self.rooms[int(rng.integers(len(self.rooms)))]["path"])
            x = signal.oaconvolve(x, ir)[:len(x)]
        if self.backgrounds and (not training or rng.random() < 0.8):
            row = self.backgrounds[int(rng.integers(len(self.backgrounds)))]
            noise = read_audio(row, rng, seconds=len(x)/c.RATE)
            noise = np.resize(noise, len(x))
            x = mix_at_snr(x, noise, rng.uniform(0 if training else 5, 20))
        if training:
            if rng.random() < 0.3:
                sos = signal.butter(2, rng.uniform(3000, 6000), fs=c.RATE, output="sos")
                x = signal.sosfilt(sos, x)
            x = x * 10**(rng.uniform(-12, 12)/20)
        return x


def specaugment(features, rng):
    for sample in features:
        for axis, maximum in ((1, 8), (2, 6)):
            for _ in range(rng.integers(3)):
                width = int(rng.integers(maximum+1))
                start = int(rng.integers(sample.shape[axis]-width+1))
                sample.narrow(axis, start, width).zero_()
    return features
