"""Builds the calibration REAPER project: synthetic audio with known answers, for a quick visual
check of SANE's views after UI changes.

    python scripts/make_calibration_project.py [--out local/test-audio/calibration]

Writes, into the output folder (git-ignored: no audio in the repo):
  Calibration.rpp           the project: a Reference track routed to SANE's sidechain, and a
                            STEM SUM folder with SANE on it holding one Stems track
  audio/reference.wav       the reference: pink noise (plus a tone, or hits, in some sections)
  audio/stems.wav           the "stems": the reference with a known change in each section
  expected.md               what each section should show (also in the project's notes)

The project is laid out like the test songs, so render_check.py runs on it too. Each section
is a named region, 12 s of signal then 1 s of silence, so the history strips show one section at a
time and, by the end of each section, the summary line covers only that section. Needs numpy. See .dev/docs/dev-environment.md
("Calibration project").
"""

import argparse
import pathlib
import struct
import sys
import uuid

try:
    import numpy as np
except ImportError:
    sys.exit("make_calibration_project needs numpy: python -m pip install numpy")

ROOT = pathlib.Path(__file__).resolve().parent.parent
RATE = 44100
SECTION_S = 12.0  # longer than the summary's 10 s span, so it reads one section by the end of each
GAP_S = 1.0
LEVEL_DB = -20.0  # RMS of the pink noise
DELAY = 10  # samples, in the "stems late" section

# SANE's default state as REAPER saves it: the first line is the pin mapping (inputs 1-4 on track
# channels 1-4, outputs 1-2 on 1-2: render_check.py checks it), the rest the plugin's own state.
SANE_STATE = [
    "AregAe5e7f4EAAAAAQAAAAAAAAACAAAAAAAAAAQAAAAAAAAACAAAAAAAAAAEAAAAAQAAAAAAAAACAAAAAAAAAAQAAAAAAAAACAAAAAAAAAAkAAAAAQAAAP//AAA=",
    "FAAAAAEAAAAAAAAAAAAAAAAAAAAAAABAAAAAAAAAAAAAAAAA",
    "AAAAAAAA",
]

# ---------------------------------------------------------------------------------------------
# Signals


def pink_noise(n, rng):
    """Pink (−3 dB/octave) noise at LEVEL_DB RMS, flat below 20 Hz."""
    spec = np.fft.rfft(rng.standard_normal(n))
    f = np.fft.rfftfreq(n, 1.0 / RATE)
    spec /= np.sqrt(np.maximum(f, 20.0))
    x = np.fft.irfft(spec, n)
    return x * 10 ** (LEVEL_DB / 20) / np.sqrt(np.mean(x**2))


def biquad(x, b, a):
    b, a = np.asarray(b, float) / a[0], np.asarray(a, float) / a[0]
    y = np.zeros_like(x)
    x1 = x2 = y1 = y2 = 0.0
    for i, v in enumerate(x):
        out = b[0] * v + b[1] * x1 + b[2] * x2 - a[1] * y1 - a[2] * y2
        x2, x1, y2, y1 = x1, v, y1, out
        y[i] = out
    return y


def peaking(x, f0, gain_db, q):
    """RBJ peaking EQ."""
    A = 10 ** (gain_db / 40)
    w = 2 * np.pi * f0 / RATE
    al = np.sin(w) / (2 * q)
    return biquad(x, [1 + al * A, -2 * np.cos(w), 1 - al * A], [1 + al / A, -2 * np.cos(w), 1 - al / A])


def highs_removed(x, lo, hi):
    """Zero-phase removal of everything above `hi`, with a raised-cosine fade from `lo`: what a
    separator's mask does (no phase shift, so nothing changes below `lo`)."""
    spec = np.fft.rfft(x)
    f = np.fft.rfftfreq(len(x), 1.0 / RATE)
    t = np.clip((f - lo) / (hi - lo), 0.0, 1.0)
    return np.fft.irfft(spec * 0.5 * (1 + np.cos(np.pi * t)), len(x))


def hits(n, rng, attack_s):
    """Decaying noise hits every 0.5 s, peaking near -6 dBFS, with a linear attack of attack_s
    (0 = instant)."""
    out = np.zeros(n)
    burst = rng.standard_normal(int(0.25 * RATE))
    t = np.arange(len(burst)) / RATE
    env = np.exp(-t / 0.04)
    if attack_s > 0:
        env *= np.minimum(1.0, t / attack_s)
    shaped = 0.5 / 3 * burst * env
    for start in range(int(0.25 * RATE), n - len(burst), int(0.5 * RATE)):
        out[start : start + len(burst)] += shaped
    return out


# Each section: name, what to expect, and a function (pink noise, rng, n) -> (stems, reference).
def delayed(x, d):
    return np.r_[np.zeros(d), x[:-d]]


SECTIONS = [
    ("Matched",
     "Stems = reference. Spectrum: yellow line on the gray outline, no red/blue. Residual: nothing (the null is perfect). "
     "Phase: flat at 0°, full brightness. Summary: Level 0.00 dB, Left over at the floor, Fit 0.0 dB, timing 0, polarity normal.",
     lambda p, rng, n: (p, p)),
    ("+6 dB bell at 1 kHz",
     "Stems = reference through a +6 dB peaking EQ at 1 kHz, Q 1. Spectrum: a red bump centred on 1 kHz, about +6 dB at the top "
     "(hover there), about +2 dB an octave either side, and near 0 by 100 Hz and 4 kHz. Residual: highest at 1 kHz (about 0 dB). "
     "Phase: a small S-shaped swing around 1 kHz (about +18° at 500 Hz, −18° at 2 kHz), otherwise 0°. "
     "Summary: Level about +1.3 dB and Fit about +1.6 dB, both red (the boost is extra sound the reference lacks).",
     lambda p, rng, n: (peaking(p, 1000.0, 6.0, 1.0), p)),
    ("-3 dB level",
     "Stems = reference × −3 dB. Spectrum: an even blue band, −3.0 dB at every frequency. Residual: flat at −10.7 dB "
     "(the null of a 3 dB error). Phase: flat at 0°. Summary: Level −3.00 dB, Left over at the floor, Fit −3.0 dB.",
     lambda p, rng, n: (p * 10 ** (-3 / 20), p)),
    (f"Stems late by {DELAY} samples",
     f"Stems = reference delayed by {DELAY} samples ({DELAY / RATE * 1000:.2f} ms). Spectrum (Level): no red/blue (a delay doesn't "
     "change level). Residual: rising with frequency, about −17 dB at 100 Hz, +2 dB at 1 kHz, then a comb of notches "
     f"every {RATE / DELAY / 1000:.2f} kHz. Phase: a straight downward slope (about −80° at 1 kHz), −360° at {RATE / DELAY / 1000:.2f} kHz, "
     "wrapping above, and fading at high frequencies where the phase turns a long way within each band. "
     f"Summary: timing +{DELAY} samples (red). Level 0.00 dB, but Left over about +5 dB and Fit about +6 dB (red): the offset "
     "spoils the comparison, so the other figures mean little until the timing is fixed.",
     lambda p, rng, n: (delayed(p, DELAY), p)),
    ("Polarity flipped",
     "Stems = −reference. Spectrum (Level): no red/blue (level ignores phase). Residual: +6 dB everywhere. "
     "Phase: flat at ±180°. Summary: polarity inverted (red), Level 0.00 dB, Left over -- and Fit --.",
     lambda p, rng, n: (-p, p)),
    ("Highs missing above 11 kHz",
     "Stems = reference with everything above 11 kHz removed (faded out from 10 kHz, without phase shift), like a separator "
     "that stops at 11 kHz. Spectrum: no gap below 10 kHz, then a blue shelf from 10 kHz, the yellow line dropping to the floor "
     "above 11 kHz. Residual: nothing below 10 kHz, then 0 dB above 11 kHz (nothing there nulls). Phase: flat at 0°, with no "
     "curve above 11 kHz (no stems to compare). Summary: Level about −0.4 dB, Fit 0.0 dB (nothing in the stems is out of place; "
     "something is missing, which Fit doesn't measure).",
     lambda p, rng, n: (highs_removed(p, 10000.0, 11000.0), p)),
    ("Missing 440 Hz tone",
     "Reference = noise plus a 440 Hz tone at −20 dBFS; stems = the noise alone (a missing instrument). Spectrum: a narrow blue dip "
     "at 440 Hz (about −14 dB), nothing elsewhere. Residual: a peak at 440 Hz near 0 dB.",
     lambda p, rng, n: (p, p + 0.1 * np.sin(2 * np.pi * 440.0 * np.arange(n) / RATE))),
    ("Softened attacks",
     "Hits every 0.5 s over very quiet noise. The reference hits start instantly; the stems' hits fade in over 20 ms. "
     "Transients: a marker at the start of every hit (where the gray rises) reading about −8 dB (softer), and the yellow "
     "line rising later than the gray at each "
     "hit. Spectrum: the stems a few dB below the reference everywhere (the slower attacks carry less energy). Summary: "
     "Level about −2.8 dB.",
     None),  # built below: needs both versions of the hits
]


def build_audio(rng):
    n = int(SECTION_S * RATE)
    gap = np.zeros(int(GAP_S * RATE))
    stems, ref = [], []
    for name, _, make in SECTIONS:
        p = pink_noise(n, rng)
        if make is None:
            hit_rng = np.random.default_rng(99)
            r = hits(n, hit_rng, 0.0)
            hit_rng = np.random.default_rng(99)
            s = hits(n, hit_rng, 0.020)
            floor = p * 10 ** (-50 / 20)
            s, r = s + floor, r + floor
        else:
            s, r = make(p, rng, n)
        stems += [s, gap]
        ref += [r, gap]
    return np.concatenate(stems), np.concatenate(ref)


def write_wav(path, x):
    """Stereo 32-bit float WAV with the same signal on both channels."""
    data = np.repeat(np.asarray(x, "<f4")[:, None], 2, axis=1).tobytes()
    fmt = struct.pack("<HHIIHH", 3, 2, RATE, RATE * 8, 8, 32)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(data)) + data
    path.write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)


# ---------------------------------------------------------------------------------------------
# Project


def guid():
    return "{" + str(uuid.uuid4()).upper() + "}"


def item(name, file, length):
    return [
        "    <ITEM",
        "      POSITION 0",
        f"      LENGTH {length}",
        "      LOOP 0",
        f"      NAME \"{name}\"",
        f"      GUID {guid()}",
        "      <SOURCE WAVE",
        f"        FILE \"{file}\"",
        "      >",
        "    >",
    ]


def track(name, isbus, nchan, mainsend, body):
    g = guid()
    return [f"  <TRACK {g}", f"    NAME \"{name}\"", f"    ISBUS {isbus}", f"    NCHAN {nchan}", f"    TRACKID {g}",
            f"    MAINSEND {mainsend} 0"] + body + ["  >"]


def project(length, notes):
    lines = ["<REAPER_PROJECT 0.1 \"7.0/win64\" 0 0", "  <NOTES 0 2"]
    lines += ["    |" + line for line in notes.splitlines()]
    lines += ["  >", f"  SAMPLERATE {RATE} 0 0", "  TEMPO 120 4 4 0"]
    start = 0.0
    for i, (name, _, _) in enumerate(SECTIONS, 1):
        lines.append(f"  MARKER {i} {start} \"{i}. {name}\" 1 0 1 R {guid()} 0")
        lines.append(f"  MARKER {i} {start + SECTION_S} \"\" 1")
        start += SECTION_S + GAP_S
    lines += track("Reference", "0 0", 2, 0, item("reference.wav", "audio\\reference.wav", length))
    sane = [
        "    AUXRECV 0 0 1 0 0 0 0 0 2 -1:U 0 -1 ''",  # from track 1 (Reference) into channels 3/4
        "    <FXCHAIN",
        "      SHOW 0",
        "      LASTSEL 0",
        "      DOCKED 0",
        "      BYPASS 0 0 0",
        "      <VST \"VST3: SANE (SANE contributors)\" SANE.vst3 0 \"\" 27309826{F2AEE70D00DE4F4E536E667853616E65} \"\"",
    ] + ["        " + s for s in SANE_STATE] + [
        "      >",
        f"      FXID {guid()}",
        "      WAK 0 0",
        "    >",
    ]
    lines += track("STEM SUM", "1 1", 4, 1, sane)
    lines += track("Stems", "2 -1", 2, 1, item("stems.wav", "audio\\stems.wav", length))
    lines.append(">")
    return "\r\n".join(lines) + "\r\n"


def expected_md():
    out = ["# Calibration project: what each section should show", "",
           "Generated by `scripts/make_calibration_project.py`. Each section is a region: 12 s of signal, then 1 s of silence. "
           "The summary line covers the last 10 s, so read it near the end of a section. Use a Snapshot to read a section at leisure, and hover on the Spectrum view to read exact values. "
           "In the noise sections the Transients view marks random onsets (noise has peaks too); only section 8 is meant for it.", ""]
    start = 0.0
    for i, (name, expect, _) in enumerate(SECTIONS, 1):
        out.append(f"{i}. **{name}** ({start:.0f}–{start + SECTION_S:.0f} s). {expect}")
        start += SECTION_S + GAP_S
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", default=str(ROOT / "local" / "test-audio" / "calibration"))
    args = ap.parse_args()
    out = pathlib.Path(args.out)
    (out / "audio").mkdir(parents=True, exist_ok=True)

    stems, ref = build_audio(np.random.default_rng(2026))
    peak = max(np.abs(stems).max(), np.abs(ref).max())
    if peak >= 1.0:
        sys.exit(f"internal error: the signals clip (peak {peak:.2f})")
    write_wav(out / "audio" / "stems.wav", stems)
    write_wav(out / "audio" / "reference.wav", ref)
    length = len(ref) / RATE
    md = expected_md()
    (out / "expected.md").write_text(md, encoding="utf-8")
    (out / "Calibration.rpp").write_bytes(project(length, md).encode("utf-8"))
    print(f"wrote {out / 'Calibration.rpp'} ({length:.0f} s, {len(SECTIONS)} sections, peak {20 * np.log10(peak):.1f} dBFS)")


if __name__ == "__main__":
    main()
