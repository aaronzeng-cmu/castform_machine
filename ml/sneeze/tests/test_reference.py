from pathlib import Path
import re

import numpy as np
import pytest
import torch

from ml.sneeze import config as c
from ml.sneeze.decision import Decision
from ml.sneeze.features import (FrameStream, dc_block, frame_energy_db, logmel_frames, mel_table,
                                normalize_window, stream_frames, torch_features, torch_logmel_frames)
from ml.sneeze.model import SneezeNet, fold_batchnorm, numpy_forward


def test_mel_triangles():
    start, count, offset, weights = mel_table()
    f = np.arange(257)*16000/512
    edges = 700*(10**(np.linspace(2595*np.log10(1+100/700), 2595*np.log10(1+7600/700), 42)/2595)-1)
    np.testing.assert_allclose(edges[[0, -1]], [100, 7600])
    cursor = 0
    for i, (a, b, d) in enumerate(zip(edges, edges[1:], edges[2:])):
        def triangle(hz):
            return np.maximum(0, np.minimum((hz-a)/(b-a), (d-hz)/(d-b)))

        assert triangle(b) == 1.0
        bins = np.flatnonzero((a < f) & (f < d))
        assert (start[i], count[i], offset[i]) == (bins[0], len(bins), cursor)
        np.testing.assert_allclose(weights[cursor:cursor+len(bins)], triangle(f[bins]), atol=3e-8)
        cursor += len(bins)
    assert cursor == len(weights)


@pytest.mark.parametrize("device", ["cpu"] + (["cuda"] if torch.cuda.is_available() else []))
def test_feature_parity(device):
    rng = np.random.default_rng(948)
    # The generated firmware reply supplies a real speech waveform offline.
    path = Path(__file__).resolve().parents[3]/"castform_integration/bless_you_clip.h"
    body = re.search(r'kBlessYouClip\[kBlessYouLength\]\s*=\s*\{([^}]*)', path.read_text())[1]
    voice = np.array(re.findall(r"-?\d+", body), dtype=np.int16)
    rows = [rng.integers(-32768, 32768, c.SAMPLES, dtype=np.int16),
            np.resize(voice, c.SAMPLES), np.zeros(c.SAMPLES, dtype=np.int16)]
    x = torch.from_numpy(np.stack(rows)).to(device)
    logs = np.stack([logmel_frames(row) for row in rows])
    np.testing.assert_allclose(torch_logmel_frames(x).cpu(), logs, atol=1e-4, rtol=0)
    np.testing.assert_allclose(torch_features(x).cpu()[:, 0], np.stack([normalize_window(v) for v in logs]),
                               atol=1e-4, rtol=0)


def test_stream_carries_state_and_overlap():
    x = np.random.default_rng(1).integers(-20000, 20000, c.SAMPLES+941, dtype=np.int16)
    y = dc_block(x)
    np.testing.assert_allclose(y[0], x[0]/32768)
    np.testing.assert_allclose(y[1:], np.diff(x.astype(float))/32768 + c.DC_ALPHA*y[:-1], atol=1e-14)
    frames = np.lib.stride_tricks.sliding_window_view(y, c.FFT)[::c.HOP]
    expected = frame_energy_db(frames)
    stream = FrameStream()
    results = [stream.feed(x[i:i+317]) for i in range(0, len(x), 317)]
    np.testing.assert_allclose(np.concatenate([r[0] for r in results]), expected, atol=1e-12)
    np.testing.assert_allclose(np.concatenate([r[1] for r in results]), logmel_frames(x), atol=1e-12)
    energy, mel = zip(*stream_frames(x))
    np.testing.assert_allclose(energy, expected)
    np.testing.assert_allclose(mel, logmel_frames(x))


@pytest.mark.parametrize("widths", [c.WIDTHS, (5, 7, 11, 13)])
def test_folded_network(widths):
    torch.manual_seed(217)
    model = SneezeNet(widths)
    with torch.no_grad():
        for conv, bn, _ in model.layers.values():
            conv.weight.mul_(1.6)
            bn.running_mean.uniform_(-0.5, 0.5)
            bn.running_var.uniform_(0.3, 1.3)
            bn.weight.uniform_(0.5, 1.5)
            bn.bias.uniform_(-0.3, 0.3)
        model.eval()
        x = torch.randn(4, 1, c.FRAMES, c.MELS)
        pytorch = model(x).numpy()
    folded = fold_batchnorm(model)
    actual = np.stack([numpy_forward(window, folded) for window in x.numpy()[:, 0]])
    np.testing.assert_allclose(actual, pytorch, atol=1e-5, rtol=0)


def warm():
    detector = Decision()
    for _ in range(47):
        detector.push(-80, False, True, forbidden)
    return detector


def forbidden():
    pytest.fail("network called on an ineligible frame")


def test_consecutive_hits_and_cooldown():
    detector = warm()
    fired = [i for i in range(47, 68) if detector.push(-35, False, True, lambda: [0.9])["trigger"]]
    assert fired == [57]
    assert detector.cooldown == 290
    for _ in range(12):
        detector.push(-35, True, True, forbidden)
    assert detector.cooldown == 290
    for _ in range(290):
        detector.push(-35, False, True, forbidden)
    assert detector.cooldown == 0


def test_skipped_evaluation_breaks_streak():
    detector = warm()
    events = [detector.push(-40, False, i != 57, forbidden if i == 57 else lambda: 0.9)
              for i in range(47, 78)]
    assert [e["frame"] for e in events if e["trigger"]] == [77]


def test_muted_window():
    detector = warm()
    for i in range(47, 95):
        assert not detector.push(-40, i == 47, True, forbidden)["evaluated"]
    events = [detector.push(-40, False, True, lambda: 0.81) for _ in range(13)]
    assert [e["frame"] for e in events if e["evaluated"]] == [97, 107]
    assert events[-1]["trigger"]


@pytest.mark.parametrize("floor,peak,expected", [(-100, -67, False), (-100, -65, True),
                                                 (-40, -35, False), (-40, -31, True)])
def test_gate(floor, peak, expected):
    detector = Decision()
    for _ in range(47):
        detector.push(floor, False, True, forbidden)
    e = detector.push(peak, False, True, (lambda: 0.1) if expected else forbidden)
    assert e["gateOpen"] == e["evaluated"] == expected
