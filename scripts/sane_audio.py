"""Audio helpers shared by SANE's numpy-based scripts: WAV I/O, the plugin's mid, and an RBJ peaking EQ."""

import pathlib
import struct
import sys

try:
    import numpy as np
except ImportError:
    sys.exit(f"{pathlib.Path(sys.argv[0]).stem} needs numpy: python -m pip install numpy")


# ------------------------------------------------------------------------------------------
# WAV I/O (enough for float32 and 16/24-bit PCM)

def write_wav(path, channels, rate):
    """32-bit float WAV. `channels`: one signal, or a sequence of per-channel signals."""
    x = np.asarray(channels, dtype="<f4")
    if x.ndim == 1:
        x = x[None, :]
    frames = x.T.tobytes()
    fmt = struct.pack("<HHIIHH", 3, x.shape[0], int(rate), int(rate) * 4 * x.shape[0], 4 * x.shape[0], 32)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(frames)) + frames
    pathlib.Path(path).write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)


def read_wav(path):
    """(channels, rate): channels as a (channels, frames) float array."""
    data = pathlib.Path(path).read_bytes()
    pos, fmt, samples = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos : pos + 4], struct.unpack_from("<I", data, pos + 4)[0]
        body = data[pos + 8 : pos + 8 + size]
        if cid == b"fmt ":
            tag, ch, rate, _, _, bits = struct.unpack_from("<HHIIHH", body)
            if tag == 0xFFFE:
                tag = struct.unpack_from("<H", body, 24)[0]
            fmt = (tag, ch, rate, bits)
        elif cid == b"data":
            samples = body
        pos += 8 + size + (size & 1)
    tag, ch, rate, bits = fmt
    if tag == 3 and bits == 32:
        x = np.frombuffer(samples, "<f4").astype(float)
    elif tag == 3 and bits == 64:
        x = np.frombuffer(samples, "<f8")
    elif tag == 1 and bits == 16:
        x = np.frombuffer(samples, "<i2") / 32768.0
    elif tag == 1 and bits == 24:
        b = np.frombuffer(samples, np.uint8).reshape(-1, 3).astype(np.int32)
        v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
        x = np.where(v >= 1 << 23, v - (1 << 24), v) / 8388608.0
    elif tag == 1 and bits == 32:
        x = np.frombuffer(samples, "<i4") / 2147483648.0
    else:
        raise ValueError(f"{path}: unsupported WAV format {fmt}")
    return x.reshape(-1, ch).T, rate


def mid(channels):
    """The tap's mid: the mean of the first two channels, or the only one (in float32, as the plugin)."""
    c = np.asarray(channels, dtype=np.float32)
    if c.shape[0] >= 2:
        return ((c[0] + c[1]) * np.float32(0.5)).astype(float)
    return c[0].astype(float)


# ------------------------------------------------------------------------------------------
# Filters

def peaking(x, rate, f0, gain_db, q):
    """RBJ peaking EQ."""
    a = 10 ** (gain_db / 40)
    w = 2 * np.pi * f0 / rate
    alpha = np.sin(w) / (2 * q)
    b = np.array([1 + alpha * a, -2 * np.cos(w), 1 - alpha * a])
    den = np.array([1 + alpha / a, -2 * np.cos(w), 1 - alpha / a])
    b, den = b / den[0], den / den[0]
    y = np.zeros_like(x)
    x1 = x2 = y1 = y2 = 0.0
    for i, v in enumerate(x):  # plain loop: clear, and fast enough for a few seconds
        out = b[0] * v + b[1] * x1 + b[2] * x2 - den[1] * y1 - den[2] * y2
        x2, x1, y2, y1 = x1, v, y1, out
        y[i] = out
    return y
