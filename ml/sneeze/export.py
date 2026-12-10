"""Generate the firmware header and host vectors using C1-C4 reference arithmetic."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import shutil
from uuid import uuid4

import numpy as np
import soundfile as sf
import torch

from . import config as c
from .augment import pcm, read_audio
from .data import read_csv
from .decision import Decision
from .features import FrameStream, logmel_frames, mel_table, normalize_window
from .model import SneezeNet, fold_batchnorm, numpy_forward

ROOT = Path(__file__).resolve().parents[2]
CLIPS = 20


def synthesized(rng):
    for index in range(CLIPS):
        n = c.SAMPLES + (12+index % 7)*c.HOP
        t = np.arange(n)/c.RATE
        center = 0.78 + 0.03*(index % 5)
        envelope = np.exp(-0.5*((t-center)/0.09)**2)
        kind = index % 5
        if kind == 0:
            x = np.zeros(n) if index == 0 else np.full(n, 0.015*index)
        elif kind == 1:
            x = 0.3*envelope*np.sin(2*np.pi*(250+index*51)*t)
        elif kind == 2:
            x = rng.normal(size=n)*envelope*0.18
        elif kind == 3:
            x = 0.2*np.sin(2*np.pi*440*t)*(t > center/2)
        else:
            x = 0.35*envelope*np.sign(np.sin(2*np.pi*130*t)) + rng.normal(0, 0.003, n)
        yield pcm(x), dict(source="synthesized", pattern=kind)


def heldout(manifest, rng):
    rows = [r for r in read_csv(manifest) if r["split"] in ("test", "ood_test") and r["label"] != "sneeze_mark"]
    pos = [r for r in rows if int(r["class_index"]) == c.SNEEZE]
    neg = [r for r in rows if int(r["class_index"]) != c.SNEEZE]
    if not pos or not neg:
        raise ValueError("trained golden export needs held-out sneezes and confusers")
    for pool in (pos, neg):
        rng.shuffle(pool)
    for i in range(CLIPS):
        pool = (pos, neg)[i % 2]
        row = pool[(i//2) % len(pool)]
        x = read_audio(row, rng, seconds=9.)
        # Quiet lead-in for floor initialization and tail for the second evaluation.
        audio = pcm(np.r_[np.zeros(c.RATE//2), x, np.zeros(c.RATE//2)])
        yield audio, {key: row[key] for key in ("source", "label", "path", "licence")}


def golden_clip(audio, weights, threshold):
    energies, logs = FrameStream().feed(audio)
    detector = Decision(threshold=threshold)
    evaluations, triggers = [], []
    for i, e in enumerate(energies):
        due = i >= c.FRAMES-1 and (i-c.FRAMES+1) % c.EVAL_STEP == 0
        z = normalize_window(logs[i-c.FRAMES+1:i+1]) if due else None
        event = detector.push(e, False, True, lambda: numpy_forward(z, weights))
        if due:
            p = event["p"]
            # Rounded far below the parity tolerance (1e-3) to keep the committed JSON small.
            evaluations.append(dict(frame=i, gateOpen=event["gateOpen"], evaluated=event["evaluated"],
                                    z=np.round(z, 5).tolist(), p=None if p is None else np.round(p, 7).tolist()))
        if event["trigger"]:
            triggers.append(i)
    return dict(E=np.round(energies, 5).tolist(), evaluations=evaluations, trigger_frames=triggers)


def literal(value):
    token = format(np.float32(value), ".9g")
    if "." not in token and "e" not in token:
        token += ".0"
    return token+"f"


def array_def(f, typename, name, values, size=""):
    f.write(f"constexpr {typename} {name}[{size}] = {{\n")
    render = literal if typename == "float" else str
    values = np.asarray(values).ravel()
    for i in range(0, len(values), 12):
        f.write("  " + ", ".join(map(render, values[i:i+12])) + ",\n")
    f.write("};\n")


def header(path, model, weights, model_id, practice, threshold, audio):
    z = normalize_window(logmel_frames(audio))
    probs = numpy_forward(z, weights)
    with path.open("w", encoding="ascii", newline="\n") as f:
        f.write("#pragma once\n#include <stdint.h>\n\nnamespace sneeze_model {\n")
        f.write(f'constexpr const char* kModelId = "{model_id}";\n')
        f.write(f"constexpr bool kPracticeModel = {str(practice).lower()};\n")
        for name, value in dict(SampleRate=c.RATE, FftSize=c.FFT, Hop=c.HOP, Mels=c.MELS, Frames=c.FRAMES,
                                Classes=len(c.CLASSES), SneezeClass=c.SNEEZE).items():
            f.write(f"constexpr int k{name} = {value};\n")
        names = ", ".join(json.dumps(label) for label in c.CLASSES)
        f.write(f"constexpr const char* kClassNames[kClasses] = {{{names}}};\n")
        for name, value in dict(DcAlpha=c.DC_ALPHA, LogEps=c.LOG_EPS, NormStdFloor=c.NORM_FLOOR,
                                NormClamp=c.NORM_CLAMP, DefaultThreshold=threshold, DefaultGateDb=c.GATE_DB,
                                DefaultAbsMinDb=c.ABS_MIN_DB).items():
            f.write(f"constexpr float k{name} = {literal(value)};\n")
        for i, width in enumerate(model.widths):
            f.write(f"constexpr int kC{i} = {width};\n")
        starts, counts, offsets, mel_weights = mel_table()
        for name, values in zip(("Start", "Count", "Offset"), (starts, counts, offsets)):
            array_def(f, "uint16_t", "kMel"+name, values, "kMels")
        array_def(f, "float", "kMelWeights", mel_weights)
        for name, values in weights.items():
            array_def(f, "float", name, values)
        f.write("constexpr int kGoldenSamples = kFftSize + (kFrames - 1) * kHop;\n")
        array_def(f, "int16_t", "kGoldenAudio", audio, "kGoldenSamples")
        array_def(f, "float", "kGoldenFeatures", z, "kFrames * kMels")
        array_def(f, "float", "kGoldenProbs", probs, "kClasses")
        f.write("}  // namespace sneeze_model\n")


def _generate(root, run, threshold, seed, widths, golden="synthetic"):
    practice = run is None
    if golden not in ("synthetic", "heldout"):
        raise ValueError("golden must be 'synthetic' or 'heldout'")
    if practice:
        threshold = c.THRESHOLD if threshold is None else threshold
        torch.manual_seed(seed)
        model = SneezeNet(widths).eval()
        model_id = f"placeholder-seed{seed}"
        clips = synthesized(np.random.default_rng(seed))
    else:
        checkpoint = torch.load(run/"best.pt", weights_only=True, map_location="cpu")
        threshold = checkpoint["threshold"] if threshold is None else threshold
        model = SneezeNet(checkpoint["widths"]).eval()
        model.load_state_dict(checkpoint["model"])
        # Synthesized clips by default: parity only needs identical arithmetic, and the repo then holds
        # no dataset audio. Use --golden heldout (into a scratch --output-root) to check real clips.
        rng = np.random.default_rng(seed)
        clips = synthesized(rng) if golden == "synthetic" else heldout(checkpoint["manifest"], rng)
    if not 0 <= threshold <= 1:
        raise ValueError("threshold must be between 0 and 1")
    threshold = float(np.float32(threshold))
    weights = fold_batchnorm(model)
    if not practice:
        digest = sha256()
        for value in weights.values():
            digest.update(value.astype("<f4").tobytes())
        digest.update(np.float32(threshold).tobytes())
        model_id = "v1-" + digest.hexdigest()[:12]
    folder = root/"tests/host/golden"
    folder.mkdir(parents=True, exist_ok=True)
    destination = root/"castform_integration/sneeze_model_data.h"
    destination.parent.mkdir(parents=True, exist_ok=True)
    records = []
    for i, (audio, meta) in enumerate(clips):
        audio = np.pad(audio, (0, (-len(audio)) % c.HOP))
        name = f"clip-{i:02}.wav"
        sf.write(folder/name, audio, c.RATE, subtype="PCM_16")
        records.append(dict(file=name, **meta, **golden_clip(audio, weights, threshold)))
        if i == 2:
            sample = np.pad(audio[:c.SAMPLES], (0, max(0, c.SAMPLES-len(audio))))
            header(destination, model, weights, model_id, practice, threshold, sample)
    with (folder/"expected.json").open("w", encoding="utf-8", newline="\n") as f:
        json.dump(dict(model_id=model_id, threshold=threshold, clips=records), f,
                  separators=(",", ":"), allow_nan=False)
        f.write("\n")
    return (f"{model_id}: kPracticeModel = {str(practice).lower()}, "
            f"{sum(v.size for v in weights.values())} folded weights and biases, {len(records)} golden WAVs")


def export(root, run=None, threshold=None, seed=0, widths=c.WIDTHS, golden="synthetic"):
    root.mkdir(parents=True, exist_ok=True)
    # Generate the complete set before replacing a usable firmware header.
    # Stage on the same filesystem so each published file is replaced atomically.
    # Plain mkdir inherits the output root's Windows ACL.
    staged = root/f".sneeze-export-{uuid4().hex}"
    staged.mkdir()
    try:
        summary = _generate(staged, run, threshold, seed, widths, golden)
        golden = Path("tests/host/golden")
        (root/golden).mkdir(parents=True, exist_ok=True)
        for src in sorted((staged/golden).iterdir()):
            src.replace(root/golden/src.name)
        header_path = Path("castform_integration/sneeze_model_data.h")
        (root/header_path).parent.mkdir(parents=True, exist_ok=True)
        (staged/header_path).replace(root/header_path)
    finally:
        shutil.rmtree(staged)
    print(summary)


def parse_widths(value):
    widths = tuple(map(int, value.split(",")))
    if len(widths) != 4 or min(widths) < 1:
        raise argparse.ArgumentTypeError("expected four positive channel widths")
    return widths


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--run", type=Path)
    mode.add_argument("--random", action="store_true")
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--widths", metavar="C0,C1,C2,C3", type=parse_widths, default=c.WIDTHS,
                        help="channel widths for --random (default: %(default)s); --run uses its checkpoint")
    parser.add_argument("--threshold", type=float)
    parser.add_argument("--output-root", type=Path, default=ROOT)
    parser.add_argument("--golden", choices=("synthetic", "heldout"), default="synthetic",
                        help="host test clips: synthesized (default, committed) or held-out dataset clips "
                             "(--run only; keep those out of Git)")
    args = parser.parse_args()
    export(args.output_root, args.run, args.threshold, args.seed, args.widths, args.golden)
