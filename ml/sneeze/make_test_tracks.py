"""Build owner bench tracks from held-out recordings with per-clip provenance."""
import argparse
from pathlib import Path

import numpy as np
import soundfile as sf

from . import config as c
from .augment import pcm, read_audio
from .data import read_csv
from .train import save_json


def tracks(manifest, out, seed=0):
    rng = np.random.default_rng(seed)
    held = [r for r in read_csv(manifest) if r["split"] in ("test", "ood_test") and r["label"] != "sneeze_mark"]
    pos = [r for r in held if int(r["class_index"]) == c.SNEEZE]
    if len(pos) < 20:
        raise ValueError("test-sneezes.wav requires 20 distinct held-out sneezes")
    groups = [[r for r in held if r["label"] in labels] for labels in (
        {"cough", "coughing"}, {"laughter", "laughing"}, {"speech"}, {"music"})]
    if any(not pool for pool in groups):
        raise ValueError("must-not-trigger.wav requires held-out coughs, laughs, speech and music")
    out.mkdir(parents=True, exist_ok=True)
    listing = {}
    for name in ("test-sneezes.wav", "must-not-trigger.wav"):
        entries = []
        with sf.SoundFile(out/name, "w", c.RATE, 1, subtype="PCM_16") as f:
            if name == "test-sneezes.wav":
                sequence = [pos[i] for i in rng.choice(len(pos), 20, replace=False)]
            i = 0
            while True:
                if name == "test-sneezes.wav":
                    if i == len(sequence):
                        break
                    row = sequence[i]
                    f.write(np.zeros(10*c.RATE, np.int16))
                    x = read_audio(row)
                else:
                    remaining = 180*c.RATE-f.tell()
                    if remaining <= 0:
                        break
                    pool = groups[i % len(groups)]
                    row = pool[int(rng.integers(len(pool)))]
                    x = read_audio(row, rng, seconds=min(5, remaining/c.RATE))[:remaining]
                start = f.tell()/c.RATE
                f.write(pcm(x))
                entries.append(dict(start_s=start, end_s=f.tell()/c.RATE,
                                    **{k: row[k] for k in ("path", "source", "licence", "label", "split")}))
                i += 1
        listing[name] = entries
        print(f"{name}: {len(entries)} clips, {entries[-1]['end_s']:.2f} s")
    save_json(out/"tracks.json", listing)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    tracks(args.manifest, args.out)
