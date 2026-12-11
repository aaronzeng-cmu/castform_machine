"""Prepare Castform's spoken reply using Python 3.8+ and macOS afconvert.

Writes castform_integration/bless_you_clip_local.h, which Git ignores, so your voice stays on your
computer; the firmware uses it instead of the committed placeholder whenever it is present.
--placeholder writes the committed castform_integration/bless_you_clip.h instead.
"""
import argparse
from array import array
import math
from pathlib import Path
import shutil
import subprocess
import sys
from uuid import uuid4
import wave

RATE = 16000
ROOT = Path(__file__).resolve().parents[1]
LOCAL_HEADER = "castform_integration/bless_you_clip_local.h"   # Git-ignored: your own voice
PLACEHOLDER_HEADER = "castform_integration/bless_you_clip.h"   # committed placeholder voice
SHORT = "Too short or silent. Record again a bit closer to the phone."
CLIPPED = "The recording is distorted (too loud). Record again a little further from the phone."
M4A = "Can't read .m4a on this computer. On a Mac this works directly; elsewhere, save as .wav."
NEED_WAV = "Please save as a 16 kHz mono PCM WAV."


def read_pcm(path, check_clipping=True):
    with wave.open(str(path), "rb") as wav:
        width, rate, channels = wav.getsampwidth(), wav.getframerate(), wav.getnchannels()
        raw = wav.readframes(wav.getnframes())
    if width not in (1, 2, 3, 4):
        raise ValueError(NEED_WAV)
    scale = 1 << (8*width-1)
    if width == 1:
        samples = [n-128 for n in raw]
    else:
        samples = [int.from_bytes(raw[i:i+width], "little", signed=True) for i in range(0, len(raw), width)]
    if check_clipping and sum(n in (-scale, scale-1) for n in samples) > len(samples)*0.001:
        raise ValueError(CLIPPED)
    mono = [sum(samples[i:i+channels])/(channels*scale) for i in range(0, len(samples), channels)]
    return mono, rate


def afconvert(src, dest, resample=False):
    fmt = "LEI16@16000" if resample else "LEI16"
    cmd = ["afconvert", "-f", "WAVE", "-d", fmt]
    if resample:
        cmd.extend(["-c", "1"])
    subprocess.run(cmd + [str(src), str(dest)], check=True, capture_output=True)


def read_scipy_wav(path):
    try:
        from scipy.io import wavfile
    except ImportError:
        raise ValueError(NEED_WAV)
    rate, audio = wavfile.read(path)
    if audio.dtype.kind == "f":
        clipped = abs(audio) >= 1
    elif audio.dtype.kind in ("i", "u"):
        scale = 1 << (8*audio.dtype.itemsize-1)
        unsigned = audio.dtype.kind == "u"
        audio = audio.astype("float64")
        if unsigned:
            audio -= scale
        clipped = (audio <= -scale) | (audio >= scale-1)
        audio /= scale
    else:
        raise ValueError(NEED_WAV)
    if clipped.sum() > audio.size*0.001:
        raise ValueError(CLIPPED)
    if audio.ndim == 2:
        audio = audio.mean(axis=1)
    return audio.tolist(), rate


def load(path, scratch):
    source = path
    if path.suffix.lower() == ".m4a":
        if sys.platform != "darwin":
            raise ValueError(M4A)
        source = scratch / "decoded.wav"
        afconvert(path, source)
    try:
        samples, rate = read_pcm(source)
    except wave.Error:
        if sys.platform == "darwin":
            source = scratch / "pcm.wav"
            afconvert(path, source)
            samples, rate = read_pcm(source)
        else:
            samples, rate = read_scipy_wav(source)
    if rate == RATE:
        return samples
    if sys.platform == "darwin":
        resampled = scratch / "16k.wav"
        afconvert(source, resampled, True)
        return read_pcm(resampled, False)[0]
    try:
        from scipy.signal import resample_poly
    except ImportError:
        raise ValueError(NEED_WAV)
    divisor = math.gcd(rate, RATE)
    return resample_poly(samples, RATE//divisor, rate//divisor).tolist()


def prepare(samples):
    # First-order RC high-pass; measure voice in 10 ms blocks.
    alpha = math.exp(-2*math.pi*200/RATE)
    filtered = []
    previous = state = 0.
    for sample in samples:
        state = alpha*(state + sample - previous)
        filtered.append(state)
        previous = sample
    block = RATE//100
    rms = [math.sqrt(sum(x*x for x in filtered[i:i+block])/len(filtered[i:i+block]))
           for i in range(0, len(filtered), block)]
    cutoff = max(0.001, max(rms, default=0)*10**(-35/20))
    active = [i for i, energy in enumerate(rms) if energy >= cutoff]
    if not active:
        raise ValueError(SHORT)
    start = max(0, (active[0]-3)*block)
    stop = min(len(filtered), (active[-1]+1)*block)
    clip = filtered[start:stop]
    length = (len(clip) + RATE//10)/RATE
    if length < 0.25:
        raise ValueError(SHORT)
    if length > 1.5:
        raise ValueError('Too long ({:.1f} s). Record just one "Bless you!" under 1.5 s.'.format(length))
    for i in range(min(block, len(clip))):
        clip[i] *= i/(block-1)
        clip[-1-i] *= i/(block-1)
    voiced = [abs(x) for i in active for x in clip[i*block-start:(i+1)*block-start]]
    target, ceiling = 10**(-25.7/20), 10**(-12/20)

    def speech_power(gain):
        return sum(min(ceiling, gain*x)**2 for x in voiced)/len(voiced)

    low, high = 0., 1.
    while speech_power(high) < target**2 and high < 65536:
        high *= 2
    for _ in range(28):
        gain = (low + high)/2
        if speech_power(gain) < target**2:
            low = gain
        else:
            high = gain
    return [round(32768*max(-ceiling, min(ceiling, x*high))) for x in clip] + [0]*(RATE//10)


def make_clip(path, root, source, placeholder=False):
    scratch = root / (".make-clip-" + uuid4().hex)
    scratch.mkdir(parents=True)
    try:
        clip = prepare(load(path, scratch))
    finally:
        shutil.rmtree(scratch)
    preview = root / "recordings/bless-you-preview.wav"
    header = root / (PLACEHOLDER_HEADER if placeholder else LOCAL_HEADER)
    preview.parent.mkdir(parents=True, exist_ok=True)
    header.parent.mkdir(parents=True, exist_ok=True)
    pcm = array("h", clip)
    if sys.byteorder != "little":
        pcm.byteswap()
    with wave.open(str(preview), "wb") as wav:
        wav.setparams((1, 2, RATE, len(clip), "NONE", "not compressed"))
        wav.writeframes(pcm.tobytes())
    # Fixed-width octal escapes round-trip arbitrary UTF-8 metadata in C++17.
    literal = '"' + ''.join(chr(b) if 32 <= b <= 126 and b not in (34, 92)
                            else "\\%03o" % b for b in source.encode("utf-8")) + '"'
    with header.open("w", encoding="ascii", newline="\n") as f:
        f.write("#pragma once\n#include <stddef.h>\n#include <stdint.h>\n")
        f.write("constexpr int kBlessYouRate = 16000;\n")
        f.write("constexpr size_t kBlessYouLength = %d;\n" % len(clip))
        f.write("constexpr const char* kBlessYouSource = %s;\n" % literal)
        f.write("const int16_t kBlessYouClip[kBlessYouLength] = {\n")
        for start in range(0, len(clip), 20):
            f.write("  " + ", ".join(map(str, clip[start:start+20])) + ",\n")
        f.write("};\n")
    print("Clip ready: {:.2f} s, chime loudness. Listen first: afplay recordings/bless-you-preview.wav.\n"
          "Then upload: python3 scripts/castform.py upload full <port>".format(len(clip)/RATE))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    parser.add_argument("--source")
    parser.add_argument("--output-root", type=Path, default=ROOT)
    parser.add_argument("--placeholder", action="store_true",
                        help="write the committed placeholder header instead of your Git-ignored local one")
    args = parser.parse_args()
    try:
        make_clip(args.recording, args.output_root, args.source or args.recording.name, args.placeholder)
    except (OSError, ValueError, wave.Error, EOFError, subprocess.CalledProcessError) as exc:
        parser.exit(1, str(exc) + "\n")


if __name__ == "__main__":
    main()
