"""C1 reference. Rows are frames, columns are HTK mel bands."""
from functools import lru_cache

import numpy as np
from scipy.signal import lfilter

from . import config as c


def _dc_chunk(audio, state):
    audio = np.asarray(audio)
    if audio.dtype != np.int16 or audio.ndim != 1:
        raise ValueError("expected mono int16 audio")
    if not audio.size:
        return audio.astype(np.float64), state
    return lfilter([1., -1.], [1., -c.DC_ALPHA], audio / c.PCM_SCALE, zi=state)


def dc_block(audio):
    return _dc_chunk(audio, [0.])[0]


def frame_energy_db(frames):
    return 10 * np.log10(np.mean(np.square(frames, dtype=np.float64), axis=-1) + c.ENERGY_EPS)


@lru_cache
def _tables():
    mel_edges = c.HTK_FACTOR * np.log10(1 + np.array([c.FMIN, c.FMAX]) / c.HTK_BREAK_HZ)
    edges = c.HTK_BREAK_HZ * np.expm1(np.linspace(*mel_edges, c.MELS + 2) * np.log(10) / c.HTK_FACTOR)
    bins = np.fft.rfftfreq(c.FFT, 1 / c.RATE)
    left, peak, right = (v[:, None] for v in (edges[:-2], edges[1:-1], edges[2:]))
    filters = np.maximum(0, np.minimum((bins-left)/(peak-left), (right-bins)/(right-peak)))
    hann = 0.5 - 0.5 * np.cos(2 * np.pi * np.arange(c.FFT) / c.FFT)
    return hann, filters


def mel_table():
    """(start, count, offset, weights), in ascending band and bin order."""
    filters = _tables()[1]
    mask = filters > 0
    counts = mask.sum(axis=1)
    offsets = np.cumsum(counts) - counts
    return (mask.argmax(axis=1).astype('uint16'), counts.astype('uint16'),
            offsets.astype('uint16'), filters[mask].astype('float32'))


def _frame_values(frames):
    hann, filters = _tables()
    fft = np.fft.rfft(frames * hann)
    return frame_energy_db(frames), np.log((fft.real**2 + fft.imag**2) @ filters.T + c.LOG_EPS)


class FrameStream:
    """Continuous DC filter and sample overlap, independent of input block size."""
    def __init__(self):
        self.state = [0.]
        self.tail = np.empty(0)

    def feed(self, audio):
        filtered, self.state = _dc_chunk(audio, self.state)
        data = np.concatenate((self.tail, filtered))
        if len(data) < c.FFT:
            self.tail = data
            return np.empty(0), np.empty((0, c.MELS))
        frames = np.lib.stride_tricks.sliding_window_view(data, c.FFT)[::c.HOP]
        self.tail = data[len(frames)*c.HOP:].copy()
        return _frame_values(frames)


def logmel_frames(audio):
    return FrameStream().feed(audio)[1]


def stream_frames(audio):
    stream = FrameStream()
    for start in range(0, len(audio), 64*c.HOP):
        yield from zip(*stream.feed(audio[start:start + 64*c.HOP]))


def normalize_window(window):
    window = np.asarray(window, dtype=np.float64)
    if window.shape != (c.FRAMES, c.MELS):
        raise ValueError(f"expected [{c.FRAMES}, {c.MELS}]")
    return np.clip((window - window.mean()) / max(window.std(), c.NORM_FLOOR),
                   -c.NORM_CLAMP, c.NORM_CLAMP)


@lru_cache(maxsize=8)
def _torch_tables(device, n, fft_length):
    import torch
    hann, filters = (torch.as_tensor(v, dtype=torch.float64, device=device) for v in _tables())
    # DC blocker impulse response. Zero padding makes this a linear convolution.
    impulse = torch.ones(n, dtype=torch.float64, device=device)
    impulse[1:] = (c.DC_ALPHA-1) * c.DC_ALPHA**torch.arange(n-1, device=device, dtype=torch.float64)
    return torch.fft.rfft(impulse, n=fft_length), hann, filters


def torch_logmel_frames(audio):
    import torch
    if audio.dtype != torch.int16 or audio.ndim != 2:
        raise ValueError("expected [batch, samples] int16")
    n = audio.shape[-1]
    if n < c.FFT:
        return torch.empty((len(audio), 0, c.MELS), dtype=torch.float64, device=audio.device)
    fft_length = 1 << (2*n-2).bit_length()
    kernel, hann, filters = _torch_tables(audio.device, n, fft_length)
    spectrum = torch.fft.rfft(audio.double() / c.PCM_SCALE, n=fft_length)
    y = torch.fft.irfft(spectrum * kernel, n=fft_length)[..., :n]
    frames = y.unfold(-1, c.FFT, c.HOP)
    power = torch.fft.rfft(frames * hann).abs().square()
    return (power @ filters.T + c.LOG_EPS).log()


def torch_features(audio):
    logs = torch_logmel_frames(audio)
    if logs.shape[1] != c.FRAMES:
        raise ValueError(f"expected {c.FRAMES} frames")
    dims = (-2, -1)
    std = logs.std(dim=dims, correction=0, keepdim=True).clamp_min(c.NORM_FLOOR)
    return ((logs - logs.mean(dim=dims, keepdim=True)) / std).clamp(-c.NORM_CLAMP, c.NORM_CLAMP).float()[:, None]
