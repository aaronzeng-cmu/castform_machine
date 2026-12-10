"""Compare the shipped C++ detector with every exported Python evaluation."""
import json
import os
from pathlib import Path
import subprocess
import sys
import warnings

import numpy as np
import pytest

from ml.sneeze.decision import Decision

HOST = Path(__file__).resolve().parents[3] / "tests/host"
sys.path.insert(0, str(HOST))
from build_host import build

GOLDEN = HOST / "golden"
EXPECTED = json.loads((GOLDEN / "expected.json").read_text())


@pytest.fixture(scope="module")
def runner():
    return build(if_needed=True)


def test_selftest(runner):
    result = json.loads(subprocess.check_output([runner, "--selftest"]))
    assert result["pass"]
    assert max(result["maxFeatureError"], result["maxProbError"]) <= 1e-3


def build_check(runner, name):
    build_dir = runner.parent
    exe = build_dir / (name + ".exe" if sys.platform == "win32" else name)
    env = {**os.environ,
           "ZIG_GLOBAL_CACHE_DIR": str(build_dir / "zig_global_cache_dir"),
           "ZIG_LOCAL_CACHE_DIR": str(build_dir / "zig_local_cache_dir")}
    dsp = HOST.parents[1] / "castform_integration"
    subprocess.run([sys.executable, "-m", "ziglang", "c++", "-std=c++17", "-O2", "-Wall", "-I", dsp,
                    HOST / (name + ".cpp"), dsp / "sneeze_dsp.cpp", "-o", exe],
                   check=True, env=env, cwd=build_dir)
    return exe


def test_detector_refuses_without_arena(runner):
    exe = build_check(runner, "guard_check")
    result = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    assert result.returncode == 0 and result.stdout.strip() == "PASS", result.stdout


def test_block_decision_trace(runner):
    exe = build_check(runner, "decision_trace")
    decision = Decision(threshold=0, gate_db=-200, abs_min_db=-200)
    inputs, expected = [], []
    previous_muted = False
    for block in range(529):
        # One ordinary rollover, then one missing read before received block 140.
        sequence = (2**32 - 20 + block + (block >= 140)) % 2**32
        muted = 73 <= block <= 80 or 221 <= block <= 229
        enabled = block != 58
        inputs.append(f"{sequence} {int(muted)} {int(enabled)}\n")
        block_muted = muted or block == 140
        event = dict(due=False, evaluated=False, trigger=False)
        if block:  # The first block primes the FFT.
            event = decision.push(-120.0, previous_muted or block_muted, enabled, lambda: 1.0)
        expected.append({key: event[key] for key in ("due", "evaluated", "trigger")})
        expected[-1]["cooldown"] = decision.cooldown
        previous_muted = block_muted

    result = subprocess.run([exe], input="".join(inputs), text=True, capture_output=True,
                            check=True, timeout=60)
    actual = [json.loads(line) for line in result.stdout.splitlines()]
    assert actual == expected
    # Blocks 128 and 188 still contain a muted block in their oldest FFT frame.
    # Block 518 consumes the last cooldown frame. The next due block may score.
    assert [i for i, event in enumerate(actual) if event["evaluated"]] == [48, 68, 138, 198, 208, 528]
    assert actual[208]["trigger"] and actual[208]["cooldown"] == 300
    assert actual[517]["cooldown"] == 1 and actual[518]["cooldown"] == 0


@pytest.mark.parametrize("reference", EXPECTED["clips"], ids=lambda clip: clip["file"])
def test_golden(runner, reference):
    output = json.loads(subprocess.check_output([runner, GOLDEN / reference["file"]]))
    assert output["model_id"] == EXPECTED["model_id"]
    threshold = EXPECTED["threshold"]
    assert abs(output["threshold"] - threshold) < 1e-7
    actual, = output["clips"]
    assert actual["file"] == reference["file"]
    np.testing.assert_allclose(actual["E"], reference["E"], rtol=0, atol=1e-3)
    by_frame = {}
    near = []
    for a, b in zip(actual["evaluations"], reference["evaluations"], strict=True):
        assert (a["frame"], a["gateOpen"]) == (b["frame"], b["gateOpen"])
        assert a["evaluated"] == (a["p"] is not None)
        np.testing.assert_allclose(np.ravel(a["z"]), np.ravel(b["z"]), atol=1e-3, rtol=0)
        by_frame[a["frame"]] = a
        if a["evaluated"] and b["evaluated"]:
            np.testing.assert_allclose(a["p"], b["p"], atol=1e-3, rtol=0)
        if any(p and abs(p[0]-threshold) < 0.005 for p in (a["p"], b["p"])):
            near.append(a["frame"])
    if near:
        warnings.warn(f"{actual['file']} near threshold at frames {near}", stacklevel=2)
    if not near:
        assert actual["trigger_frames"] == reference["trigger_frames"]
        assert [e["evaluated"] for e in actual["evaluations"]] == [
            e["evaluated"] for e in reference["evaluations"]]

    # A near-threshold crossing can shift later cooldowns. Replay Python's rule
    # with the measured C++ scores to check even those later evaluation frames.
    decision = Decision(threshold=threshold)
    triggers = []
    for frame, energy in enumerate(reference["E"]):
        event = decision.push(energy, False, True, lambda: by_frame[frame]["p"][0])
        if event["due"]:
            assert event["evaluated"] == by_frame[frame]["evaluated"]
        if event["trigger"]:
            triggers.append(frame)
    assert triggers == actual["trigger_frames"]
