from contextlib import ExitStack
from datetime import datetime
import io
import wave

import pytest

from scripts import capture_audio as capture


class Stream(io.BytesIO):
    """Split PCM and control lines at arbitrary USB packet boundaries."""
    def __init__(self, data, packet):
        super().__init__(data)
        self.packet = packet
        self.commands = []

    def read(self, size=-1):
        return super().read(min(self.packet, size))

    def write(self, data):
        self.commands.append(data)
        return len(data)


def stream(pcm, trailer=True, packet=31):
    data = b"Castform boot.\r\nCAPTURE-BEGIN rate=16000 bits=16 channels=1 samples=16000\n" + pcm
    if trailer:
        data += f"\nCAPTURE-END dropped=320 sent={len(pcm)//2}\n".encode()
    return Stream(data, packet)


def test_normal():
    false_trailer = b"\nCAPTURE-END dropped=0 sent=9999\n"
    pcm = (b"\0\xff"*16000)[:32000-len(false_trailer)] + false_trailer
    out = io.BytesIO()
    assert capture.read_capture(stream(pcm), 1, out.write) == (16000, 320)
    assert out.getvalue() == pcm


def test_early_abort():
    pcm = bytes(range(128))*5
    port = stream(pcm, packet=1)
    out = io.BytesIO()
    assert capture.read_capture(port, 1, out.write, lambda: True) == (320, 320)
    assert port.commands == [b"!"]
    assert out.getvalue() == pcm


def test_unplug_keeps_playable_audio(tmp_path, monkeypatch):
    monkeypatch.setattr(capture, "enter_pressed", lambda: False)
    pcm = b"\x12\x34"*2100
    with ExitStack() as stack:
        files = capture.open_outputs(stack, tmp_path/"partial.wav")
        session = capture.Recording(files, 1)
        with pytest.raises(capture.CaptureError, match="ended early"):
            capture.read_capture(stream(pcm+b"x", trailer=False), 1, session.append)
        # Open before final close to exercise the incremental header repair.
        with wave.open(str(files[0]), "rb") as wav:
            assert (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) == (16000, 1, 2)
            assert wav.getnframes() == 2100
            assert wav.readframes(2100) == pcm


def test_board_reset():
    pcm = b"\x42\x77"*800
    out = io.BytesIO()
    with pytest.raises(capture.CaptureError, match="restarted"):
        capture.read_capture(stream(pcm+b"Castform boot. Reset reason 1.\n", trailer=False),
                             1, out.write)
    assert out.getvalue() == pcm


def test_wrong_profile():
    with pytest.raises(capture.CaptureError) as error:
        capture.read_capture(io.BytesIO(b"Command unavailable in this profile.\r\n"), 1, bytes)
    assert str(error.value) == capture.WRONG_PROFILE


def test_no_overwrite(tmp_path):
    now = datetime(2026, 12, 10, 19, 30)
    original = tmp_path/"room-20261210-1930.wav"
    original.write_bytes(b"previous recording")
    with ExitStack() as stack:
        with pytest.raises(FileExistsError):
            capture.open_outputs(stack, original)
        new, *_ = capture.open_outputs(stack, None, tmp_path, now)
        assert new == tmp_path/"room-20261210-1930-1.wav"
    assert original.read_bytes() == b"previous recording"
    original.with_suffix(".marks.txt").write_text("1.25\n")
    with ExitStack() as stack, pytest.raises(FileExistsError):
        capture.open_outputs(stack, original)
    assert original.with_suffix(".marks.txt").read_text() == "1.25\n"
