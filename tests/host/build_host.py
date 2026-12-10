"""Build the portable sneeze runner with the current Python environment's Zig."""
import os
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
DSP = HERE.parents[1] / "castform_integration"
BUILD = HERE / "build"
RUNNER = BUILD / ("sneeze_host.exe" if os.name == "nt" else "sneeze_host")
SOURCES = [HERE / "sneeze_host.cpp", DSP / "sneeze_dsp.cpp"]


def build(if_needed=False):
    inputs = [*SOURCES, DSP / "sneeze_dsp.h", DSP / "sneeze_model_data.h", Path(__file__)]
    if if_needed and RUNNER.exists() and all(
        path.stat().st_mtime_ns <= RUNNER.stat().st_mtime_ns for path in inputs
    ):
        return RUNNER
    env = os.environ.copy()
    for key in ("ZIG_GLOBAL_CACHE_DIR", "ZIG_LOCAL_CACHE_DIR"):
        folder = BUILD / key.lower()
        folder.mkdir(parents=True, exist_ok=True)
        env[key] = str(folder)
    subprocess.run([sys.executable, "-m", "ziglang", "c++", "-std=c++17", "-O2", "-Wall",
                    "-I", DSP, *SOURCES, "-o", RUNNER], check=True, env=env, cwd=BUILD)
    return RUNNER


if __name__ == "__main__":
    print(build())
