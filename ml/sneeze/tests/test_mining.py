import weakref

import numpy as np
import pytest
import torch

from ml.sneeze import config as c
from ml.sneeze import mine as mining
from ml.sneeze.mine import STEP, load_hard, windows
from ml.sneeze.stream_sim import THRESHOLDS, recommend
from ml.sneeze.train import training_example


def test_windows_follow_the_evaluation_step():
    x = np.arange(c.SAMPLES + 3*STEP + 5, dtype=np.float32)
    cut = windows(x)
    assert len(cut) == 4
    assert all(len(w) == c.SAMPLES for w in cut)
    assert [w[0] for w in cut] == [0, STEP, 2*STEP, 3*STEP]
    # Offset 7 leaves room for only three whole windows before the end.
    assert len(windows(x, offset=7)) == 3 and windows(x, offset=7)[0][0] == 7


def test_short_clip_is_padded_to_one_window():
    cut = windows(np.ones(100, np.float32))
    assert len(cut) == 1 and len(cut[0]) == c.SAMPLES and cut[0][100:].sum() == 0


def test_mining_bounds_live_windows_and_keeps_stable_top_scores(tmp_path, monkeypatch, capsys):
    scores = [0.25, 0.5, 0.25, 0.75, 0.5, 0.75, 0.75, 0.125]
    rows = [dict(source="vocalsound", label=label, class_index=k, score=score, sample=2*i+k)
            for i, score in enumerate(scores) for label, k in (("speech", 3), ("cough", 1))]
    rows[10]["score"] = 0.875  # Later speech clip outranks the ties.
    monkeypatch.setattr(mining, "candidates", lambda *args: rows)
    monkeypatch.setattr(mining, "read_audio", lambda row, *args, **kwargs:
                        np.array([row["score"], row["sample"]/c.PCM_SCALE], np.float32))
    model = torch.nn.Linear(1, 1, bias=False)
    model.weight.data.fill_(1)
    monkeypatch.setattr(mining, "load_run", lambda run: (model, None))
    cap, batch = 2, 2
    monkeypatch.setattr(mining, "BATCH", batch)
    refs = []

    def features(waves, dev):
        refs[:] = [ref for ref in refs if ref() is not None]
        assert len(refs) <= cap * 2  # Retained PCM from prior batches, across both labels.
        refs.extend(weakref.ref(wave) for wave in waves)
        return torch.tensor([[w[0]/c.PCM_SCALE] for w in waves], dtype=torch.float32, device=dev)

    monkeypatch.setattr(mining, "batch_features", features)
    path = tmp_path / "mined.npz"
    mining.mine(None, None, "train", path, min_score=0.25, cap=cap)
    with np.load(path) as data:
        assert data["key"].tolist() == ["vocalsound/cough"]*2 + ["vocalsound/speech"]*2
        assert data["class_index"].tolist() == [1, 1, 3, 3]
        assert data["score"].tolist() == [0.75, 0.75, 0.875, 0.75]
        assert data["audio"][:, 1].tolist() == [7, 11, 13, 9]
    report = capsys.readouterr().out.splitlines()
    assert [line.split()[1:] for line in report if line.startswith("vocalsound/")] == [["8", "7", "2"]]*2


def test_hard_negatives_replace_only_non_sneezes():
    rng = np.random.default_rng(0)
    hard = (np.full((3, c.SAMPLES), 1000, np.int16), np.array([3, 3, 3]))
    sneeze = dict(class_index="0", source="synthetic", path="unused")
    for _ in range(20):
        with pytest.raises(Exception):
            # A sneeze row is never swapped, so it must try to read its (missing) file.
            training_example(sneeze, rng, hard, 1.0)
    cough = dict(class_index="1", source="synthetic", path="unused")
    x, k = training_example(cough, rng, hard, 1.0)
    assert k == 3 and x.shape == (c.SAMPLES,) and np.allclose(x, 1000/c.PCM_SCALE)


def test_load_hard_rejects_sneezes(tmp_path):
    path = tmp_path/"hard.npz"
    np.savez(path, audio=np.zeros((2, c.SAMPLES), np.int16), class_index=np.array([0, 3]))
    with pytest.raises(ValueError, match="must not be sneezes"):
        load_hard(path)
    np.savez(path, audio=np.zeros((2, 10), np.int16), class_index=np.array([3, 3]))
    with pytest.raises(ValueError, match="int16 windows"):
        load_hard(path)


def test_recommend_picks_highest_recall_under_the_limit():
    curve = [dict(threshold=t, false_per_hour=max(0., 10*(0.95-t)), recall=1-t) for t in THRESHOLDS]
    best = recommend(curve, max_per_hour=0.5)
    assert best["false_per_hour"] <= 0.5
    assert best["threshold"] == pytest.approx(0.90)
    assert recommend(curve, max_per_hour=-1) is None
