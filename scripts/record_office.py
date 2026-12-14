"""Record two local WAVs using Castform's USB sneeze firmware."""
import argparse
from datetime import datetime
from pathlib import Path
from types import SimpleNamespace
import sys
import wave

import capture_audio


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("--office", type=int, default=60, help="Office seconds (default 60)")
    parser.add_argument("--phone", type=int, default=60, help="Playback seconds (default 60)")
    args = parser.parse_args()
    if min(args.office, args.phone) < 1:
        parser.error("Use positive whole seconds.")
    try:
        import serial
    except ImportError:
        parser.error("Install pyserial with python3 -m pip install pyserial")
    folder = Path("recordings") / datetime.now().strftime("office-%Y%m%d-%H%M%S-%f")
    print("Save location", folder.resolve())
    print("Use the sneeze profile. Close Serial Monitor. Only record with permission.")
    for label, seconds, instruction in [
        ("office", args.office, "Leave your phone silent for the room baseline."),
        ("phone-sneezes", args.phone, "Wait for the meter, then play clips several seconds apart. Press Enter at each sneeze."),
    ]:
        print(f"\n{label} ({seconds} seconds). {instruction}")
        input("Press Enter to begin or Ctrl+C to quit. ")
        path = folder / (label + ".wav")
        result = capture_audio.record(serial, SimpleNamespace(
            port=args.port, minutes=seconds / 60, out=path))
        if result:
            return result
        with wave.open(str(path), "rb") as wav:
            if wav.getnframes() < seconds * capture_audio.RATE:
                print("Short take. Stopping here. Saved files remain in the session folder.")
                return 1
    print("Both takes saved. Upload full again to restore normal operation.")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (KeyboardInterrupt, EOFError):
        sys.exit("Stopped.")
    except (capture_audio.CaptureError, OSError, wave.Error) as exc:
        sys.exit(str(exc))
