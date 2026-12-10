"""Record Castform's raw microphone audio to a crash-recoverable mono WAV."""
import argparse
from array import array
from contextlib import ExitStack
from datetime import datetime
import math
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import time
import wave

RATE = 16000
BEGIN = re.compile(rb"CAPTURE-BEGIN rate=16000 bits=16 channels=1 samples=(\d+)")
END = re.compile(rb"\nCAPTURE-END dropped=(\d+) sent=(\d+)\r?\n")
PREFIX = b"\nCAPTURE-END"
BOOT = (b"ESP-ROM:esp32s3", b"Castform boot. Reset reason")
WRONG_PROFILE = ("This board is not running the sneeze profile. Upload it with: "
                 "python3 scripts/castform.py upload sneeze <port>")


class CaptureError(Exception):
    pass


def read_capture(stream, seconds, write_pcm, stopping=lambda: False):
    """Read one reply from a serial-like stream. Deliver complete PCM samples as they arrive."""
    expected = seconds * RATE
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        line = stream.readline(512).strip()
        if line == b"Command unavailable in this profile.":
            raise CaptureError(WRONG_PROFILE)
        if line.startswith(b"Sneeze helper unavailable:"):
            raise CaptureError(line.decode("ascii", "replace"))
        if line.startswith(b"CAPTURE-BEGIN"):
            match = BEGIN.fullmatch(line)
            if not match or int(match[1]) != expected:
                raise CaptureError("Unexpected microphone stream format.")
            break
    else:
        raise CaptureError("The board did not start recording. Check the port and restart Castform.")

    pending = bytearray()
    written = 0
    aborted = False

    def deliver(count):
        nonlocal written
        count = min(count, 2*expected-written)
        count -= count % 2
        if count:
            write_pcm(bytes(pending[:count]))
            del pending[:count]
            written += count

    while True:
        if stopping() and not aborted:
            stream.write(b"!")
            aborted = True
        try:
            chunk = stream.read(2048)
        except OSError:
            chunk = b""
        pending.extend(chunk)
        for banner in BOOT:
            reset = pending.find(banner)
            if reset >= 0:
                deliver(reset)
                raise CaptureError("The board restarted during recording.")
        # An early abort puts the trailer inside the promised PCM byte count.
        # Match both the complete trailer and its byte position. A text-like
        # sequence with an unrelated sample count is ordinary microphone data.
        for end in END.finditer(bytes(pending)):
            sent = int(end[2])
            if sent <= expected and written+end.start() == 2*sent:
                dropped = int(end[1])
                deliver(end.start())
                return written//2, dropped
        if not chunk:
            # Preserve the last samples on unplug, including a short final read.
            trailer = pending.find(PREFIX)
            deliver(trailer if trailer >= 0 else len(pending))
            raise CaptureError("The microphone stream ended early. Check the USB cable.")
        # Keep enough lookbehind for a split trailer, a reset banner or half a sample.
        deliver(max(0, len(pending)-80))
        if written == 2*expected and len(pending) > 80:
            raise CaptureError("The board did not finish the microphone stream correctly.")


def open_outputs(stack, requested, directory=Path("recordings"), now=None):
    base = requested or directory / (now or datetime.now()).strftime("room-%Y%m%d-%H%M.wav")
    base.parent.mkdir(parents=True, exist_ok=True)
    for suffix in range(10000):
        path = base if suffix == 0 else base.with_name(f"{base.stem}-{suffix}{base.suffix}")
        marks = path.with_suffix(".marks.txt")
        if path == marks:
            raise CaptureError("Choose a WAV filename different from the marks filename.")
        if marks.exists():
            if requested:
                raise FileExistsError(marks)
            continue
        try:
            audio = path.open("xb")
        except FileExistsError:
            if requested:
                raise
            continue
        stack.enter_context(audio)
        marks_file = stack.enter_context(marks.open("x", encoding="ascii"))
        wav = stack.enter_context(wave.open(audio, "wb"))
        wav.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
        wav.writeframes(b"")
        audio.flush()
        return path, audio, wav, marks_file
    raise CaptureError("Choose another output filename with --out.")


def enter_pressed():
    if not sys.stdin.isatty():
        return False
    if sys.platform == "win32":
        import msvcrt
        return msvcrt.kbhit() and msvcrt.getwch() in ("\r", "\n")
    import select
    if select.select([sys.stdin], [], [], 0)[0]:
        return bool(sys.stdin.readline())
    return False


class Recording:
    def __init__(self, files, target):
        self.path, self.file, self.wav, self.marks = files
        self.target = target
        self.samples = self.squares = self.mark_count = self.peak = 0
        self.checked = False
        self.last_second = -1

    def append(self, pcm):
        self.wav.writeframes(pcm)  # wave patches RIFF and data sizes on every write.
        self.file.flush()
        values = array("h")
        values.frombytes(pcm)
        if sys.byteorder == "big":
            values.byteswap()
        self.samples += len(values)
        energy = sum(x*x for x in values)
        self.squares += energy
        self.peak = max(self.peak, max(abs(x) for x in values))
        if enter_pressed():
            self.marks.write(f"{self.samples/RATE:.3f}\n")
            self.marks.flush()
            self.mark_count += 1
        second = self.samples//RATE
        if not self.checked and second >= 3:
            self.checked = True
            if self.average_db() < -80:
                print("\nMicrophone sounds silent. Check the J9 cable.")
            elif self.average_db() > -10 or self.peak >= 32760:
                print("\nSound is very loud or distorted; move Castform away from the noise.")
        if second != self.last_second:
            self.last_second = second
            bars = round(20*min(1, max(0, (dbfs(energy, len(values))+80)/80)))
            print(f"\r[{'#'*bars}{' '*(20-bars)}] {duration(self.target-second)} left, "
                  f"{self.mark_count} sneezes marked.", end="", flush=True)

    def average_db(self):
        return dbfs(self.squares, self.samples)

    def summarize(self):
        db = self.average_db()
        if db < -80:
            level = "Very quiet (check the microphone"
        elif db > -10 or self.peak >= 32760:
            level = "Very loud (move away from noise"
        elif db < -40:
            level = "Level OK (quiet room"
        else:
            level = "Level OK (audible room sound"
        print(f"\nSaved {self.path} ({duration(self.samples//RATE)}). {level}, "
              f"{db:.0f} dBFS average). {self.mark_count} sneezes marked.")


def duration(seconds):
    return f"{seconds//60}:{seconds%60:02}"


def dbfs(squares, count):
    return 10*math.log10(max(1e-12, squares/max(1, count)/32768**2))


def record(serial, args):
    try:
        port = serial.Serial(args.port, 115200, timeout=1, write_timeout=2)
    except serial.SerialException as exc:
        raise CaptureError("Port busy: close Serial Monitor and try again.") from exc
    with ExitStack() as stack:
        stack.enter_context(port)
        if sys.platform == "darwin":
            awake = subprocess.Popen(["caffeinate", "-w", str(os.getpid())])
            stack.callback(awake.wait)
            stack.callback(awake.terminate)
        time.sleep(2)  # Opening USB serial may reset the board.
        port.reset_input_buffer()
        target = math.ceil(args.minutes*60)
        stopped = False

        def stop(*_):
            nonlocal stopped
            stopped = True

        old_handler = signal.signal(signal.SIGINT, stop)
        stack.callback(signal.signal, signal.SIGINT, old_handler)
        recording = Recording(open_outputs(stack, args.out), target)
        print("Press Enter whenever someone sneezes. Press Ctrl+C to finish early.")
        remaining = target
        try:
            while remaining and not stopped:
                seconds = min(remaining, 1200)
                port.write(f"capture-stream {seconds}\n".encode("ascii"))
                sent, dropped = read_capture(port, seconds, recording.append, lambda: stopped)
                if dropped:
                    print(f"\nThe board skipped {dropped/RATE:.2f} seconds of microphone audio.")
                if sent != seconds*RATE:
                    stopped = True
                    break
                remaining -= seconds
        except (CaptureError, OSError) as exc:
            print(f"\n{exc} Kept everything recorded so far.", file=sys.stderr)
            return 1
        finally:
            recording.summarize()
        if stopped:
            print("Recording stopped. Kept everything recorded so far.")
        return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", metavar="PORT")
    parser.add_argument("--minutes", type=float, default=15, help="Recording time (default 15 minutes).")
    parser.add_argument("--out", type=Path, help="New WAV path (default recordings/room-YYYYMMDD-HHMM.wav).")
    args = parser.parse_args()
    if not math.isfinite(args.minutes) or args.minutes <= 0:
        parser.error("--minutes must be a positive number")
    try:
        import serial
    except ImportError:
        print("This tool needs pyserial. Install it with: python3 -m pip install pyserial")
        return 1
    try:
        return record(serial, args)
    except FileExistsError as exc:
        print(f"File already exists: {exc}. Choose another name with --out.", file=sys.stderr)
    except (CaptureError, OSError) as exc:
        print(exc, file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
