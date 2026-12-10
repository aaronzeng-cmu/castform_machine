"""Constants shared with the portable firmware."""
import os
from pathlib import Path

RATE = 16_000
PCM_SCALE = 32768
FFT = 512
HOP = 320
MELS = 40
FMIN, FMAX = 100, 7600
HTK_FACTOR, HTK_BREAK_HZ = 2595., 700.
FRAMES = 48
SAMPLES = FFT + (FRAMES - 1) * HOP
DC_ALPHA = 0.975
ENERGY_EPS = 1e-12
LOG_EPS = 1e-6
NORM_FLOOR, NORM_CLAMP = 1.5, 4.0

WIDTHS = (24, 32, 48, 64)
KERNEL = 3
CONV0_STRIDE = 2
BLOCK_STRIDES = (1, 2, 2, 1)
CLASSES = ("sneeze", "cough", "other vocal", "speech", "music", "background")
SNEEZE = 0
THRESHOLD, GATE_DB, ABS_MIN_DB = 0.80, 8.0, -65.0
EVAL_STEP, GATE_WINDOW, COOLDOWN = 10, 30, 300
FLOOR_RISE, HITS = 0.02, 2
RUNS = Path(os.environ.get("CASTFORM_RUNS", r"C:\Files\castform-sneeze-work\runs"))
