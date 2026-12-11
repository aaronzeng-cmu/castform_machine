import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

import numpy as np
import pytest
import soundfile as sf

from ml.sneeze import config as c

ROOT = Path(__file__).resolve().parents[3]


def run(*args, **kwargs):
    return subprocess.run([sys.executable, "-B", *map(str, args)], cwd=ROOT,
                          capture_output=True, text=True, **kwargs)


def test_export_deterministic_and_compiles(tmp_path):
    hashes = []
    for name, options in (("one", ()), ("two", ()), ("explicit", ("--widths", "24,32,48,64"))):
        root = tmp_path/name
        result = run("-m", "ml.sneeze.export", "--random", "--seed", 0, *options, "--output-root", root)
        assert result.returncode == 0, result.stderr
        assert "kPracticeModel = true" in result.stdout
        hashes.append({p.relative_to(root): hashlib.sha256(p.read_bytes()).digest()
                       for p in root.rglob("*") if p.is_file()})
    assert hashes[0] == hashes[1] == hashes[2]
    folder = root/"tests/host/golden"
    data = json.loads((folder/"expected.json").read_text())
    assert len(data["clips"]) == len(list(folder.glob("*.wav"))) >= 20
    evaluated = 0
    for clip in data["clips"]:
        wav = sf.info(folder/clip["file"])
        assert wav.subtype == "PCM_16" and wav.channels == 1 and wav.samplerate == c.RATE and wav.duration <= 10.
        assert len(clip["E"]) == 1+(wav.frames-c.FFT)//c.HOP
        for evaluation in clip["evaluations"]:
            assert np.shape(evaluation["z"]) == (c.FRAMES, c.MELS)
            if evaluation["evaluated"]:
                # expected.json rounds each probability to 7 decimals, so the sum is 1 to about 1e-6.
                np.testing.assert_allclose(sum(evaluation["p"]), 1., rtol=0, atol=1e-6)
                evaluated += 1
    assert evaluated > 0
    check_header_compiles(root, tmp_path, c.WIDTHS)


def test_wider_practice_export(tmp_path):
    root = tmp_path/"wide"
    result = run("-m", "ml.sneeze.export", "--random", "--seed", 0, "--widths", "32,48,64,96",
                 "--output-root", root)
    assert result.returncode == 0, result.stderr
    check_header_compiles(root, tmp_path, (32, 48, 64, 96))


def check_header_compiles(root, tmp_path, widths):
    cpp = root/"include.cpp"
    width_checks = "".join(f"static_assert(sneeze_model::kC{i} == {w});\n" for i, w in enumerate(widths))
    cpp.write_text('#include "castform_integration/sneeze_model_data.h"\n'
                   'static_assert(sneeze_model::kPracticeModel);\n'
                   'static_assert(sneeze_model::kGoldenSamples == 15552);\n' + width_checks)
    env = dict(os.environ, ZIG_GLOBAL_CACHE_DIR=str(tmp_path/"zig-global"), ZIG_LOCAL_CACHE_DIR=str(tmp_path/"zig-local"))
    compiler = ("-m", "ziglang", "c++", "-std=c++17")
    result = run(*compiler, "-fsyntax-only", "-c", cpp, env=env)
    # Zig 0.17.1 on Windows tries to cache an object after Clang has
    # successfully completed syntax-only checking. Verify by emitting it.
    if result.returncode and "failed to rename" in result.stderr and "FileNotFound" in result.stderr:
        result = run(*compiler, "-c", cpp, "-o", tmp_path/"include.o", env=env)
    assert result.returncode == 0, result.stderr


LOCAL = "castform_integration/bless_you_clip_local.h"
PLACEHOLDER = "castform_integration/bless_you_clip.h"


def make_clip(root, samples, rate=c.RATE, *options):
    path = root/"Bless me.wav"
    sf.write(path, samples, rate, subtype="PCM_16")
    return run(ROOT/"scripts/make_clip.py", path, "--source", 'owner "voice"', "--output-root", root, *options)


def test_clip_success(tmp_path):
    rate = 44100
    tone = 0.4*np.sin(2*np.pi*750*np.arange(round(rate*0.55))/rate)
    x = np.r_[np.zeros(rate//4), tone, np.zeros(rate//4)]
    result = make_clip(tmp_path, np.stack((x, x*.8), axis=1), rate)
    assert result.returncode == 0, result.stderr
    preview = tmp_path/"recordings/bless-you-preview.wav"
    samples, sr = sf.read(preview, dtype="int16")
    assert sr == c.RATE and samples.ndim == 1 and not samples[-1600:].any()
    assert abs(samples.astype(int)).max() <= round(32768*10**(-12/20))
    rms = np.sqrt(np.mean((samples[2400:7200]/32768.)**2))
    assert 20*np.log10(rms) == pytest.approx(-25.7, abs=0.25)
    message = (f"Clip ready: {len(samples)/sr:.2f} s, chime loudness. Listen first: afplay recordings/bless-you-preview.wav.\n"
               "Then upload: python3 scripts/castform.py upload full <port>")
    assert result.stdout.strip() == message
    # The owner's voice goes only into the Git-ignored local header.
    assert not (tmp_path/PLACEHOLDER).exists()
    header = (tmp_path/LOCAL).read_text()
    assert f"kBlessYouLength = {len(samples)}" in header
    body = header.split("kBlessYouClip[kBlessYouLength] = {")[1].split("}")[0]
    np.testing.assert_array_equal(np.array(re.findall(r"-?\d+", body), dtype=int), samples)


def test_clip_placeholder_option_writes_committed_header(tmp_path):
    tone = 0.4*np.sin(2*np.pi*750*np.arange(round(c.RATE*0.55))/c.RATE)
    x = np.r_[np.zeros(c.RATE//4), tone, np.zeros(c.RATE//4)]
    result = make_clip(tmp_path, x, c.RATE, "--placeholder")
    assert result.returncode == 0, result.stderr
    assert (tmp_path/PLACEHOLDER).exists() and not (tmp_path/LOCAL).exists()


def test_local_clip_is_git_ignored_and_preferred():
    ignored = subprocess.run(["git", "check-ignore", "-q", LOCAL], cwd=ROOT)
    assert ignored.returncode == 0
    audio = (ROOT/"castform_integration/audio.cpp").read_text(encoding="utf-8")
    local, placeholder = audio.index('#include "bless_you_clip_local.h"'), audio.index('#include "bless_you_clip.h"')
    assert '__has_include("bless_you_clip_local.h")' in audio and local < placeholder


@pytest.mark.parametrize("kind,message", [
    ("long", 'Too long (2.4 s). Record just one "Bless you!" under 1.5 s.'),
    ("short", "Too short or silent. Record again a bit closer to the phone."),
    ("silent", "Too short or silent. Record again a bit closer to the phone."),
    ("clipped", "The recording is distorted (too loud). Record again a little further from the phone."),
])
def test_clip_refusals(tmp_path, kind, message):
    n = {"long": round(2.3*c.RATE), "short": 600, "silent": c.RATE, "clipped": c.RATE}[kind]
    x = (5000*np.sin(2*np.pi*280*np.arange(n)/c.RATE)).astype(np.int16)
    if kind == "silent":
        x[:] = 0
    if kind == "clipped":
        x[:n//100] = 32767
    result = make_clip(tmp_path, x)
    assert result.returncode != 0 and result.stderr.strip() == message
    assert not (tmp_path/LOCAL).exists() and not (tmp_path/PLACEHOLDER).exists()
