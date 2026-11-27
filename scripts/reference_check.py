"""Independent check of SANE's spectrum analysis against a numpy reimplementation.

The reimplementation below is written from the spec, .dev/docs/metrics.md ("Spectral delta" and
"Phase and coherence", "Stem fit"), not from the C++. It is run on the same audio as `sane_analyze
frames`, and the two are compared frame by frame: every display point of every frame, for the stems,
the reference and the residual levels, phase, coherence, stem fit, and the broadband offset and
correlation.

    python scripts/reference_check.py                  # synthetic signals at 44.1, 48, 96 and 192 kHz
    python scripts/reference_check.py stems.wav ref.wav  # a pair of renders, e.g. a test song

Needs numpy (`python -m pip install numpy`) and a Release build of sane_analyze. Prints
RESULT: PASS or RESULT: FAIL, and exits 1 on failure. See .dev/docs/verification-plan.md.
"""

import argparse
import os
import pathlib
import struct
import subprocess
import sys
import tempfile

try:
    import numpy as np
except ImportError:
    sys.exit("reference_check needs numpy: python -m pip install numpy")

ROOT = pathlib.Path(__file__).resolve().parent.parent
ANALYZE = ROOT / "build" / "vs" / "Release" / "sane_analyze.exe"

# ------------------------------------------------------------------------------------------
# The spec, as numbers (metrics.md)

POINTS = 256
MIN_HZ, MAX_HZ = 20.0, 20000.0
FLOOR_DB = -120.0
GATE_DB = -90.0
FIT_LIMIT_DB = 40.0
BAND_OCTAVES = 1.0 / 6.0
ATTACK_S, RELEASE_S = 0.010, 0.300
PHASE_TAU_S = 0.250
OVERLAP = 4


def fft_size_for(rate):
    """The power of two nearest (in log terms) to 4096 * rate / 48 kHz."""
    return int(2 ** round(np.log2(4096.0 * rate / 48000.0)))


def point_hz():
    return MIN_HZ * (MAX_HZ / MIN_HZ) ** (np.arange(POINTS) / (POINTS - 1))


def to_db(power):
    with np.errstate(divide="ignore"):
        return np.maximum(10.0 * np.log10(power), FLOOR_DB)


class Bands:
    """For each display point: the bins within 1/6 octave around it (mean power), or, where fewer
    than two bins lie inside, linear interpolation between the two bins either side."""

    def __init__(self, rate, n):
        bin_hz = rate / n
        nyquist = rate / 2.0
        self.members = []  # (first, last) inclusive, or None
        self.frac = np.zeros(POINTS)
        self.above = np.zeros(POINTS, dtype=bool)
        for i, f in enumerate(point_hz()):
            lo = f * 2.0 ** (-BAND_OCTAVES / 2)
            hi = min(f * 2.0 ** (BAND_OCTAVES / 2), nyquist)
            if f > nyquist:
                self.above[i] = True
                self.members.append(None)
                continue
            first = int(np.ceil(lo / bin_hz))
            last = int(np.floor(hi / bin_hz))
            if last - first + 1 >= 2:
                self.members.append((first, last))
            else:
                self.members.append(None)
                self.frac[i] = f / bin_hz

    def power(self, p):
        out = np.empty(POINTS)
        for i, m in enumerate(self.members):
            if self.above[i]:
                out[i] = 0.0
            elif m is not None:
                out[i] = p[m[0] : m[1] + 1].mean()
            else:
                k = int(np.floor(self.frac[i]))
                t = self.frac[i] - k
                out[i] = p[k] * (1.0 - t) + p[k + 1] * t
        return out

    def sum(self, x):
        """Sum of a per-bin quantity over each point's band (the interpolated bands weight their two bins)."""
        out = np.zeros(POINTS, dtype=x.dtype)
        for i, m in enumerate(self.members):
            if self.above[i]:
                continue
            if m is not None:
                out[i] = x[m[0] : m[1] + 1].sum()
            else:
                k = int(np.floor(self.frac[i]))
                t = self.frac[i] - k
                out[i] = x[k] * (1.0 - t) + x[k + 1] * t
        return out


def reference_frames(stems, ref, rate):
    """Every display frame for two mid signals, per the spec. Returns a dict of (frames, points) arrays."""
    n = fft_size_for(rate)
    hop = n // OVERLAP
    window = 0.5 - 0.5 * np.cos(2.0 * np.pi * np.arange(n) / n)  # Hann
    power_scale = (2.0 / window.sum()) ** 2  # a full-scale sine reads 0 dB in its bin
    bands = Bands(rate, n)
    attack = 1.0 - np.exp(-hop / rate / ATTACK_S)
    release = 1.0 - np.exp(-hop / rate / RELEASE_S)
    phase_coeff = 1.0 - np.exp(-hop / rate / PHASE_TAU_S)
    max_lag = n // 4

    length = max(len(stems), len(ref))
    s_all = np.zeros(length + n)
    r_all = np.zeros(length + n)
    s_all[n : n + len(stems)] = stems  # n zeros of history before the first sample
    r_all[n : n + len(ref)] = ref

    smoothed = {k: np.full(POINTS, FLOOR_DB) for k in ("stems", "ref", "residual")}
    cross_avg = np.zeros(n // 2 + 1, dtype=complex)
    s_avg = np.zeros(n // 2 + 1)
    r_avg = np.zeros(n // 2 + 1)
    out = {k: [] for k in ("stems", "ref", "residual", "phase", "coherence", "fit", "lag", "correlation")}

    for k in range(length // hop):
        end = n + (k + 1) * hop  # the frame ends after the (k+1)-th hop of input
        s = s_all[end - n : end]
        r = r_all[end - n : end]
        S = np.fft.rfft(s * window)
        R = np.fft.rfft(r * window)
        D = np.fft.rfft((s - r) * window)

        for key, spec in (("stems", S), ("ref", R), ("residual", D)):
            target = to_db(bands.power(np.abs(spec) ** 2 * power_scale))
            cur = smoothed[key]
            coeff = np.where(target > cur, attack, release)
            cur = cur + coeff * (target - cur)
            smoothed[key] = cur
            out[key].append(cur.copy())

        cross_avg += phase_coeff * (S * np.conj(R) - cross_avg)
        s_avg += phase_coeff * (np.abs(S) ** 2 - s_avg)
        r_avg += phase_coeff * (np.abs(R) ** 2 - r_avg)
        c = bands.sum(cross_avg)
        ps = bands.sum(s_avg)
        pr = bands.sum(r_avg)
        silent = (smoothed["stems"] < GATE_DB) & (smoothed["ref"] < GATE_DB)
        with np.errstate(divide="ignore", invalid="ignore"):
            coh = np.where(silent | (ps * pr <= 0.0), 0.0, np.minimum(1.0, np.abs(c) ** 2 / (ps * pr)))
        out["phase"].append(np.where(silent, 0.0, np.degrees(np.angle(c))))
        out["coherence"].append(coh)
        # Stem fit: 20 log10(sum |S|^2 / Re sum C), clamped; no positive correlation reads the upper
        # limit, no stems signal the lower one, and silence 0.
        with np.errstate(divide="ignore", invalid="ignore"):
            fit = np.clip(20.0 * np.log10(ps / c.real), -FIT_LIMIT_DB, FIT_LIMIT_DB)
        fit = np.where(c.real <= 0.0, FIT_LIMIT_DB, fit)
        fit = np.where(ps <= 0.0, -FIT_LIMIT_DB, fit)
        out["fit"].append(np.where(silent | bands.above, 0.0, fit))

        # Broadband offset: peak |cross-correlation| within a quarter of the FFT size.
        xc = np.fft.irfft(cross_avg, n)
        norm = np.sqrt(np.fft.irfft(s_avg, n)[0] * np.fft.irfft(r_avg, n)[0])
        lags = np.r_[np.arange(0, max_lag + 1), np.arange(-max_lag, 0)]
        vals = xc[lags % n]
        j = int(np.argmax(np.abs(vals)))
        out["lag"].append(int(lags[j]))
        out["correlation"].append(vals[j] / norm if norm > 0 else 0.0)

    return {k: np.array(v) for k, v in out.items()}, n, hop


# ------------------------------------------------------------------------------------------
# SANE's frames

def read_frame_dump(path):
    data = pathlib.Path(path).read_bytes()
    if data[:8] != b"SANEFRM2":
        raise ValueError(f"{path}: not a frame dump")
    frames, points, n, hop = struct.unpack_from("<4I", data, 8)
    (rate,) = struct.unpack_from("<d", data, 24)
    rec = np.dtype([("arrays", "<f4", (6, points)), ("lag", "<i4"), ("correlation", "<f4")])
    recs = np.frombuffer(data, dtype=rec, count=frames, offset=32)
    a = recs["arrays"].astype(float)
    return {
        "stems": a[:, 0], "ref": a[:, 1], "residual": a[:, 2], "phase": a[:, 3], "coherence": a[:, 4], "fit": a[:, 5],
        "lag": recs["lag"].astype(int), "correlation": recs["correlation"].astype(float),
    }, n, hop, rate


def sane_frames(stems_wav, ref_wav, workdir):
    out = pathlib.Path(workdir) / "frames.bin"
    subprocess.run([str(ANALYZE), "frames", str(stems_wav), str(ref_wav), str(out)], check=True)
    return read_frame_dump(out)


# ------------------------------------------------------------------------------------------
# WAV I/O (enough for float32 and 16/24-bit PCM)

def write_wav(path, channels, rate):
    x = np.asarray(channels, dtype="<f4")
    if x.ndim == 1:
        x = x[None, :]
    frames = x.T.tobytes()
    fmt = struct.pack("<HHIIHH", 3, x.shape[0], int(rate), int(rate) * 4 * x.shape[0], 4 * x.shape[0], 32)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(frames)) + frames
    pathlib.Path(path).write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)


def read_wav(path):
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
# Synthetic signals

def biquad_peaking(x, rate, f0, gain_db, q):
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


def synthetic_cases(rate, seconds=3.0):
    rng = np.random.default_rng(int(rate))
    n = int(rate * seconds)
    t = np.arange(n) / rate
    noise = 0.2 * rng.standard_normal(n)
    other = 0.2 * rng.standard_normal(n)

    def delayed(x, d):
        return np.r_[np.zeros(d), x[:-d]]

    tones = sum(0.2 * np.sin(2 * np.pi * f * t) for f in (60.0, 440.0, 3150.0, 12500.0))
    gate = ((t % 1.0) < 0.6).astype(float)  # on 0.6 s, off 0.4 s: attack and release
    return {
        "level offset and extra noise": (0.7 * noise + 0.02 * other, noise),
        "peaking cut, 5-sample delay": (delayed(biquad_peaking(noise, rate, 1000.0, -9.0, 1.5), 5), noise),
        "polarity flip": (-noise, noise),
        "gated tones, one missing": ((tones - 0.2 * np.sin(2 * np.pi * 3150.0 * t)) * gate, tones * gate),
        "stereo (mid only)": (np.vstack([noise + other, noise - other]), np.vstack([noise, noise])),
        "near the gate": (10 ** (-88 / 20) * noise / 0.2, 10 ** (-93 / 20) * other / 0.2),
        "single stem, part of the mix": (0.5 * noise + 0.1 * other[::-1], noise + other),
    }


# ------------------------------------------------------------------------------------------
# Comparison

TOL = {"db": 0.01, "phase": 0.1, "coherence": 1e-3, "correlation": 1e-3, "fit": 0.01}


def compare(ours, theirs):
    """Returns (failures, lines): max differences per quantity where they are meaningful."""
    lines, failures = [], 0
    frames = min(len(ours["stems"]), len(theirs["stems"]))
    if len(ours["stems"]) != len(theirs["stems"]):
        lines.append(f"  frame count: numpy {len(ours['stems'])}, SANE {len(theirs['stems'])}")
        failures += 1
    o = {k: v[:frames] for k, v in ours.items()}
    s = {k: v[:frames] for k, v in theirs.items()}

    def report(name, diff, mask, tol, unit):
        nonlocal failures
        if not mask.any():
            lines.append(f"  {name:<12} (nothing to compare)")
            return
        d = np.abs(diff[mask])
        worst = float(d.max())
        ok = worst <= tol
        failures += 0 if ok else 1
        where = np.argwhere(mask & (np.abs(diff) == worst))[0]
        at = f" (worst at frame {where[0]}" + (f", point {where[1]})" if len(where) > 1 else ")")
        lines.append(f"  {name:<12} max diff {worst:.5f} {unit} over {mask.sum()} values{'' if ok else at}  {'ok' if ok else 'FAIL'}")

    # Levels: wherever either reads above -100 dB (below that, float32 rounding of tiny powers dominates).
    for key in ("stems", "ref", "residual"):
        mask = (o[key] > -100.0) | (s[key] > -100.0)
        report(key + " dB", o[key] - s[key], mask, TOL["db"], "dB")

    # Phase: where the relationship is clear (coherent, and well above the gate).
    mask = (o["coherence"] > 0.5) & (o["ref"] > -80.0) & (o["stems"] > -80.0)
    report("phase", (o["phase"] - s["phase"] + 180.0) % 360.0 - 180.0, mask, TOL["phase"], "deg")
    # Coherence everywhere, except where the silence gate's decision is a matter of rounding: both
    # levels below the gate on one side and one of them within 0.01 dB of it.
    def near_gate(x):
        return np.abs(x - GATE_DB) < 0.01
    borderline = near_gate(o["stems"]) | near_gate(o["ref"]) | near_gate(s["stems"]) | near_gate(s["ref"])
    report("coherence", o["coherence"] - s["coherence"], ~borderline, TOL["coherence"], "")
    # Stem fit: where it's well defined (some correlation, well above the gate, inside the limits);
    # elsewhere it is a ratio of near-cancelling sums, and only its clamped value is checked.
    defined = (o["coherence"] > 0.05) & (o["ref"] > -80.0) & (o["stems"] > -80.0) & (np.abs(o["fit"]) < FIT_LIMIT_DB - 1.0)
    report("stem fit", o["fit"] - s["fit"], defined & ~borderline, TOL["fit"], "dB")
    pinned = (np.abs(o["fit"]) == FIT_LIMIT_DB) & (o["coherence"] > 0.05) & ~borderline
    report("fit limits", o["fit"] - s["fit"], pinned, TOL["fit"], "dB")

    # Broadband offset: wherever there is a clear correlation peak.
    mask = np.abs(o["correlation"]) > 0.3
    report("correlation", o["correlation"] - s["correlation"], np.abs(o["correlation"]) > 0.05, TOL["correlation"], "")
    if mask.any():
        wrong = int((o["lag"][mask] != s["lag"][mask]).sum())
        failures += 1 if wrong else 0
        lines.append(f"  {'offset':<12} {wrong} of {mask.sum()} frames differ  {'ok' if not wrong else 'FAIL'}")
    return failures, lines


def check_pair(label, stems_channels, ref_channels, rate, workdir):
    stems_wav = pathlib.Path(workdir) / "stems.wav"
    ref_wav = pathlib.Path(workdir) / "ref.wav"
    write_wav(stems_wav, stems_channels, rate)
    write_wav(ref_wav, ref_channels, rate)
    return check_files(label, stems_wav, ref_wav, workdir)


def check_files(label, stems_wav, ref_wav, workdir):
    s_ch, rate = read_wav(stems_wav)
    r_ch, rate_r = read_wav(ref_wav)
    if rate != rate_r:
        raise ValueError("the files have different sample rates")
    theirs, n_sane, hop_sane, _ = sane_frames(stems_wav, ref_wav, workdir)
    ours, n, hop = reference_frames(mid(s_ch), mid(r_ch), rate)
    failures, lines = compare(ours, theirs)
    if (n, hop) != (n_sane, hop_sane):
        lines.insert(0, f"  FFT size / hop: numpy {n}/{hop}, SANE {n_sane}/{hop_sane}")
        failures += 1
    print(f"{label} ({rate} Hz, FFT {n}, {len(theirs['stems'])} frames): {'ok' if not failures else 'FAIL'}")
    for line in lines:
        print(line)
    return failures


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("stems", nargs="?", help="stems render (WAV); omit for the synthetic suite")
    ap.add_argument("reference", nargs="?", help="reference render (WAV)")
    args = ap.parse_args()
    if not ANALYZE.exists():
        sys.exit(f"build sane_analyze first: cmake --build --preset vs-release --target sane_analyze ({ANALYZE} missing)")

    failures = 0
    with tempfile.TemporaryDirectory(prefix="sane-ref-") as work:
        if args.stems:
            if not args.reference:
                ap.error("give both the stems and the reference")
            failures += check_files(pathlib.Path(args.stems).name, args.stems, args.reference, work)
        else:
            for rate in (44100, 48000, 96000, 192000):
                for label, (stems, ref) in synthetic_cases(rate).items():
                    failures += check_pair(label, stems, ref, rate, work)
    print(f"RESULT: {'PASS' if not failures else 'FAIL'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
