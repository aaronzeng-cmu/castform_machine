"""Build and upload Castform profiles, including the sneeze helper and standalone voice test."""

import argparse
import os
from pathlib import Path
import struct
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
SKETCH = ROOT / "castform_integration"
FQBN = "esp32:esp32:XIAO_ESP32S3:PSRAM=opi"
BOARD_INDEX = "https://espressif.github.io/arduino-esp32/package_esp32_index.json"
PROFILES = {
    "servo": 1,
    "button": 2,
    "oled": 3,
    "weather": 4,
    "audio": 5,
    "lighting": 6,
    "voice": 7,
    "sneeze": 9,
    "full": 8,
}
SPEECH_PROFILES = {"voice"}


def arduino(*args):
    cli = os.environ.get("CASTFORM_CLI", "arduino-cli")
    subprocess.run([cli, *map(str, args)], cwd=ROOT, check=True)


def install_dependencies():
    arduino("core", "update-index", "--additional-urls", BOARD_INDEX)
    arduino("core", "install", "esp32:esp32@3.3.5", "--additional-urls", BOARD_INDEX)
    arduino(
        "lib", "install", "Adafruit SSD1306@2.5.15", "Adafruit GFX Library@2.0.0",
        "Adafruit BusIO@1.17.4", "Adafruit NeoPixel@1.15.2", "ArduinoJson@7.4.2",
    )


def find_model_partition(partitions):
    table = partitions.read_bytes()
    entry = struct.Struct("<HBBII16sI")
    for index in range(0, len(table) - entry.size + 1, entry.size):
        magic, kind, _, offset, size, label, _ = entry.unpack_from(table, index)
        if magic == 0x50AA and kind == 1 and label.rstrip(b"\0") == b"model":
            return offset, size
    raise ValueError("The compiled partition table has no model partition.")


def build(profile):
    output = SKETCH / "build" / profile
    output.mkdir(parents=True, exist_ok=True)
    model = output / "srmodels.bin"
    # A prior successful build must never hide a missing model in a new build.
    model.unlink(missing_ok=True)
    print(f"Building {profile}", flush=True)
    arduino(
        "compile", "--fqbn", FQBN, "--jobs", "4", "--warnings", "default",
        "--build-path", output, "--build-property",
        f"compiler.cpp.extra_flags=-DCASTFORM_PROFILE={PROFILES[profile]}", SKETCH,
    )

    prefix = output / "castform_integration.ino"
    image = bytearray(prefix.with_suffix(".ino.merged.bin").read_bytes())
    model_offset = None
    if profile in SPEECH_PROFILES:
        if not model.is_file():
            raise ValueError("Arduino did not export srmodels.bin for the speech profile.")
        model_offset, limit = find_model_partition(prefix.with_suffix(".ino.partitions.bin"))
        data = model.read_bytes()
        model_count = int.from_bytes(data[:4], "little")
        if (not 0 < model_count <= 32 or b"wn9_hiesp" not in data[:4096] or
                len(data) > limit or model_offset + limit > len(image)):
            raise ValueError("The speech model is missing, unexpected, or too large.")
        end = model_offset + len(data)
        if image[model_offset:end].count(255) != len(data):
            raise ValueError("The speech model would overlap data in the merged image.")
        image[model_offset:end] = data

    artifact = output / f"castform-{profile}.flash.bin"
    artifact.write_bytes(image)
    print(f"Built {artifact}", flush=True)
    return output, model_offset


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subcommands = parser.add_subparsers(dest="action", required=True)
    subcommands.add_parser("deps", help="Install the pinned Arduino packages.")
    build_parser = subcommands.add_parser("build", help="Compile a profile without a board.")
    build_parser.add_argument("profile", choices=[*PROFILES, "all"],
                              help="Select a profile or build all nine in bench-test order.")
    upload_parser = subcommands.add_parser("upload", help="Compile and flash a profile.")
    upload_parser.add_argument("profile", choices=PROFILES)
    upload_parser.add_argument("port", help="For example /dev/cu.usbmodem1101 on macOS.")
    args = parser.parse_args()

    if args.action == "deps":
        install_dependencies()
    elif args.action == "build":
        for profile in PROFILES if args.profile == "all" else [args.profile]:
            build(profile)
    else:
        output, model_offset = build(args.profile)
        upload_options = []
        if model_offset is not None:
            model_path = (output / "srmodels.bin").as_posix()
            upload_options = ["--upload-property", f'upload.extra_flags=0x{model_offset:X} "{model_path}"']
        arduino("upload", "--fqbn", FQBN, "--port", args.port,
                "--input-dir", output, *upload_options, SKETCH)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"Castform build tool: {error}", file=sys.stderr)
        sys.exit(1)
