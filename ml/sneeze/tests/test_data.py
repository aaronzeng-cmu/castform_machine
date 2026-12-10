import json
from pathlib import Path

import numpy as np
import pytest
import soundfile as sf

from ml.sneeze import config as c
from ml.sneeze.augment import clip_window, energy_peak
from ml.sneeze.data import build, hashed_split, read_csv, write_csv


def make_wav(path, seconds=0.1):
    path.parent.mkdir(parents=True, exist_ok=True)
    sf.write(path, np.zeros(round(seconds*c.RATE), np.int16), c.RATE)


def fake(root):
    base = root/"vocalsound"
    (base/"datafiles").mkdir(parents=True)
    labels = ["Sneeze", "Cough", "Laughter", "Sigh", "Throat clearing", "Sniff"]
    write_csv(base/"class_labels_indices_vs.csv", ["mid", "display_name"],
              [dict(mid=f"/m/{i}", display_name=label) for i, label in enumerate(labels)])
    for split in ("tr", "val", "te"):
        entries = []
        for i in range(6):
            name = f"{split}_{i}.wav"
            make_wav(base/"audio_16k"/name)
            entries.append(dict(wav=f"/authors/path/{name}", spk_id=split, labels=f"/m/{i}"))
        (base/"datafiles"/(split+".json")).write_text(json.dumps(dict(data=entries)))
    for name in ("music", "speech", "noise"):
        make_wav(root/"musan"/"musan"/name/"subset"/"a.wav")
    esc = root/"esc50"/"ESC-50-master"
    (esc/"meta").mkdir(parents=True)
    categories = ["sneezing", "coughing", "laughing", "dog"]
    write_csv(esc/"meta/esc50.csv", ["filename", "category", "src_file"],
              [dict(filename=label+".wav", category=label, src_file=label) for label in categories])
    for label in categories:
        make_wav(esc/"audio"/(label+".wav"))
    for name in ("A", "B"):
        make_wav(root/"recordings"/(name+".wav"), 10)
        (root/"recordings"/(name+".marks.txt")).write_text("5\n")
    for n in ("a.wav", "b.wav"):
        make_wav(root/"rirs/RIRS_NOISES/simulated_rirs/smallroom/Room001"/n)


def test_manifest(tmp_path):
    fake(tmp_path)
    out = tmp_path/"out"
    build(tmp_path, out)
    rows = read_csv(out/"manifest.csv")
    for split in ("train", "val", "test"):
        vs = [r for r in rows if r["source"] == "vocalsound" and r["split"] == split]
        assert [int(r["class_index"]) for r in vs] == [0, 1, 2, 2, 2, 2]
        assert all(Path(r["path"]).is_file() for r in vs)
    musan = [r for r in rows if r["source"] == "musan"]
    assert {r["label"]: int(r["class_index"]) for r in musan} == {"music": 4, "speech": 3, "noise": 5}
    for r in musan:
        assert r["split"] == hashed_split(r["label"]+"/subset/a.wav")
    esc = [r for r in rows if r["source"] == "esc50"]
    assert [int(r["class_index"]) for r in esc] == [0, 1, 2, 5]
    assert {r["split"] for r in esc} == {"ood_test"}
    device = [r for r in rows if r["source"] == "device"]
    assert [(float(r["start_s"]), float(r["end_s"])) for r in device if r["split"] == "train"] == [(0, 3), (7, 10)]
    assert len([r for r in device if r["label"] == "sneeze_mark" and r["split"] == "test"]) == 2
    rooms = read_csv(out/"rirs.csv")
    assert len(rooms) == 2 and len({r["split"] for r in rooms}) == 1


@pytest.mark.parametrize("error", ["leak", "missing"])
def test_bad_vocalsound(tmp_path, error):
    fake(tmp_path)
    path = tmp_path/"vocalsound/datafiles/val.json"
    entries = json.loads(path.read_text())
    if error == "leak":
        entries["data"][0]["spk_id"] = "tr"
    else:
        entries["data"][0]["wav"] = "/author/absent.wav"
    path.write_text(json.dumps(entries))
    with pytest.raises(ValueError, match="speaker leak" if error == "leak" else "absent.wav"):
        build(tmp_path, tmp_path/"out")


def test_peak_stays_in_middle(tmp_path):
    x = np.zeros(3*c.RATE, np.float32)
    x[-350:-30] = 0.75
    sf.write(tmp_path/"late.wav", x, c.RATE)
    row = dict(path=str(tmp_path/"late.wav"), class_index=0)
    rng = np.random.default_rng(4)
    for _ in range(30):
        window = clip_window(row, rng, speed=True)
        assert len(window) == c.SAMPLES
        assert .2*c.SAMPLES-1 <= energy_peak(window) <= .8*c.SAMPLES+1
