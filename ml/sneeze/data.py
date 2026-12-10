"""Build immutable split assignments; an empty end_s means end of file."""
import argparse
from collections import Counter
import csv
from functools import lru_cache
from hashlib import md5
import json
from pathlib import Path
import re
import sys

import soundfile as sf

from .config import CLASSES

FIELDS = "path source label class_index split group start_s end_s licence".split()
RIR_FIELDS = "path split group licence".split()


def read_csv(path):
    with Path(path).open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f))


def write_csv(path, fields, rows):
    with Path(path).open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)


def hashed_split(key):
    bucket = int(md5(key.encode("utf-8")).hexdigest(), 16) % 10
    return "test" if bucket == 0 else "val" if bucket == 1 else "train"


def row(path, source, label, index, split, group, licence, start=0, end=""):
    return dict(zip(FIELDS, (str(path), source, label, index, split, group, start, end, licence)))


def required(path):
    if not path.is_file():
        raise ValueError(f"expected file {path}")
    return path


def vocalsound(base):
    labels = {r["mid"]: r["display_name"].lower() for r in
              read_csv(required(base / "class_labels_indices_vs.csv"))}
    indices = {"sneeze": 0, "cough": 1, "laughter": 2, "sigh": 2, "throat clearing": 2, "sniff": 2}
    speakers = {}
    for name, split in (("tr", "train"), ("val", "val"), ("te", "test")):
        path = required(base / "datafiles" / (name + ".json"))
        entries = json.loads(path.read_text(encoding="utf-8"))
        for entry in entries["data"] if isinstance(entries, dict) else entries:
            speaker = entry["spk_id"]
            previous = speakers.setdefault(speaker, split)
            if previous != split:
                raise ValueError(f"VocalSound speaker leak: {speaker} appears in {previous} and {split}")
            wav = required(base / "audio_16k" / Path(entry["wav"].replace("\\", "/")).name)
            mid = entry["labels"]
            if labels.get(mid) not in indices:
                raise ValueError(f"{path}: expected a VocalSound class MID, found {mid!r}")
            label = labels[mid]
            yield row(wav, "vocalsound", label, indices[label], split, speaker, "CC BY-SA 4.0")
    print("VocalSound speaker overlap: 0;", len(speakers), "distinct speakers")


@lru_cache(maxsize=32)
def musan_terms(path):
    """Read the source's per-track or collection-wide licence notices."""
    if not path.is_file():
        return {}
    contents = path.read_text(encoding="utf-8", errors="replace")
    terms = {}
    for section in re.split(r"(?m)^={5,}\s*$", contents):
        ids = re.findall(r"(?m)^(?:music|noise|speech)-[\w-]+\s*$", section)
        notice = next((line.strip() for line in section.splitlines()
                       if re.search(r"(^CC BY|^License:|licensed under|^Attribution|public domain)",
                                    line.strip(), re.IGNORECASE)), None)
        if notice:
            for key in ids or ["*"]:
                terms[key.strip()] = notice
    return terms


def musan(base):
    corpus = base / "musan" if (base / "musan").is_dir() else base
    for label, index in (("speech", 3), ("music", 4), ("noise", 5)):
        for wav in sorted((corpus / label).rglob("*.wav")):
            key = wav.relative_to(corpus).as_posix()
            notice = wav.parent / "LICENSE"
            terms = musan_terms(notice)
            reference = "MUSAN " + notice.relative_to(corpus).as_posix()
            text = terms.get(wav.stem, terms.get("*"))
            licence = f"{text} ({reference})" if text else reference
            yield row(wav, "musan", label, index, hashed_split(key), key, licence)


def esc50(base):
    corpus = base / "ESC-50-master"
    indices = dict(sneezing=0, coughing=1, laughing=2, breathing=2, snoring=2, crying_baby=2)
    for entry in read_csv(required(corpus / "meta/esc50.csv")):
        label = entry["category"]
        wav = required(corpus / "audio" / entry["filename"])
        licence = "CC BY" if entry.get("esc10", "").lower() == "true" else "CC BY-NC"
        yield row(wav, "esc50", label, indices.get(label, 5), "ood_test", entry["src_file"], licence)


def recordings(base):
    for i, wav in enumerate(sorted(base.glob("*.wav"))):
        split = ("train", "test")[i % 2]
        duration = sf.info(wav).duration
        marks_file = wav.with_suffix(".marks.txt")
        marks = sorted(float(t) for t in marks_file.read_text().splitlines() if t.strip()) if marks_file.exists() else []
        start = 0.
        for t in marks:
            if not 0 <= t <= duration:
                raise ValueError(f"{marks_file}: mark {t} outside recording")
            left, right = max(0., t-2), min(duration, t+2)
            if left > start:
                yield row(wav, "device", "background", 5, split, wav.name, "owner recording", start, left)
            yield row(wav, "device", "sneeze_mark", 0, "test", wav.name, "owner recording", t, t)
            start = max(start, right)
        if start < duration:
            yield row(wav, "device", "background", 5, split, wav.name, "owner recording", start, duration)


def rirs(base):
    corpus = base / "RIRS_NOISES"
    for wav in sorted((corpus / "simulated_rirs").rglob("*.wav")):
        room = wav.parent.relative_to(corpus / "simulated_rirs").as_posix()
        yield dict(path=str(wav), split=hashed_split(room), group=room, licence="OpenSLR 28 (Apache 2.0)")
    listing = corpus / "real_rirs_isotropic_noises/rir_list"
    if listing.is_file():
        for line in listing.read_text().splitlines():
            if line.strip():
                fields = line.split()
                wav = required(base / fields[-1])
                yield dict(path=str(wav), split="train", group=fields[fields.index("--room-id")+1],
                           licence="OpenSLR 28; see source RIR licence")


def build(root, out):
    root = Path(root).resolve()
    rows, rooms = [], []
    for name, reader in (("vocalsound", vocalsound), ("musan", musan), ("esc50", esc50),
                         ("recordings", recordings), ("rirs", rirs)):
        folder = root / name
        if not folder.is_dir():
            print(f"Warning: skipping missing {folder}", file=sys.stderr)
            continue
        collection = list(reader(folder))
        if not collection:
            print(f"Warning: no entries under {folder}", file=sys.stderr)
        (rooms if name == "rirs" else rows).extend(collection)
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    write_csv(out / "manifest.csv", FIELDS, rows)
    write_csv(out / "rirs.csv", RIR_FIELDS, rooms)
    counts = Counter((r["class_index"], r["split"]) for r in rows if r["label"] != "sneeze_mark")
    print("class          train    val   test  ood_test")
    for index, label in enumerate(CLASSES):
        print(f"{label:12}", *(f"{counts[index, split]:6}" for split in ("train", "val", "test", "ood_test")))
    print(len(rows), "manifest entries;", len(rooms), "RIRs")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True).add_parser("build")
    sub.add_argument("--root", required=True, type=Path)
    sub.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    try:
        build(args.root, args.out)
    except (KeyError, ValueError, OSError) as exc:
        parser.exit(1, f"Manifest error: {exc}\n")


if __name__ == "__main__":
    main()
