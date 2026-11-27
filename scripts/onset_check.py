#!/usr/bin/env python3
"""Scores SANE's hit (onset) detection against a ground truth taken from an isolated drum stem.

The ground truth is computed here in numpy, independently of the plugin: in the drum stem's mid, a
hit is a 1 ms block whose peak rises at least RISE_DB above the lowest point of a 12 ms peak-hold over
the previous 20 ms and
is within RANGE_DB of the stem's loudest block. Hits closer than 25 ms merge. Each hit's onset is the
first block, between the lowest block before it and its peak, whose peak reaches the lowest level
plus 10% of the rise (in amplitude). That's the definition in .dev/docs/metrics.md ("Transients").

SANE's detections come from `sane_analyze onsets` run on the full mix (the reference). A detection
matches a ground-truth hit within +-TOLERANCE_MS; the script prints the share of drum hits found,
the detections that aren't drum hits (some are real hits by other instruments), and the timing
error of the matched ones.

    python scripts/onset_check.py <drums.wav> <mix.wav>
    python scripts/onset_check.py local/test-audio/hangar-18/renders/stems/drums.wav local/test-audio/hangar-18/renders/reference.wav

The drum stem render comes from `render_check.py --stems`. Needs numpy and a Release sane_analyze.
"""

import argparse
import csv
import io
import pathlib
import subprocess
import sys

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from reference_check import mid, read_wav  # noqa: E402

REPO = pathlib.Path(__file__).resolve().parent.parent
ANALYZE = REPO / "build/vs/Release/sane_analyze.exe"
BLOCK_MS = 1.0
RISE_DB = 10.0
RANGE_DB = 40.0
MIN_GAP_MS = 25
HOLD_MS = 12
TOLERANCE_MS = 15.0


def ground_truth(x, rate):
    """Onset times (s) of the hits in an isolated drum signal."""
    block = max(1, round(rate * BLOCK_MS / 1000))
    nb = len(x) // block
    peak = np.abs(x[: nb * block]).reshape(nb, block).max(axis=1)
    # The rise is judged on a HOLD_MS peak-hold, so a low tone's dips between its wave crests (a kick's
    # tail, a bass note) don't read as new hits.
    hold = np.array([peak[max(0, i - HOLD_MS + 1) : i + 1].max() for i in range(nb)])
    db = 20 * np.log10(np.maximum(peak, 1e-9))
    hold_db = 20 * np.log10(np.maximum(hold, 1e-9))
    gate = db.max() - RANGE_DB
    onsets = []
    last = -10**9
    b = 20
    while b < nb - 30:
        lowest = int(np.argmin(hold_db[b - 20 : b])) + b - 20
        if db[b] >= gate and db[b] - hold_db[lowest] >= RISE_DB and b - last >= MIN_GAP_MS:
            # Peak: the top of this rise, within 30 ms.
            p = b + int(np.argmax(db[b : b + 30]))
            floor, top = hold[lowest], peak[p]
            level = floor + 0.1 * (top - floor)
            start = lowest + int(np.argmax(peak[lowest : p + 1] >= level))
            onsets.append(start * block / rate)
            last = p
            b = p + 1
            continue
        b += 1
    return np.array(onsets)


def sane_onsets(mix_wav):
    out = subprocess.run([str(ANALYZE), "onsets", str(mix_wav), str(mix_wav)], capture_output=True, text=True, check=True).stdout
    rows = list(csv.DictReader(io.StringIO(out)))
    return np.array([float(r["onset_s"]) for r in rows]), np.array([float(r["peak_s"]) for r in rows])


def score(truth, found, label):
    tol = TOLERANCE_MS / 1000
    used = np.zeros(len(found), dtype=bool)
    errors = []
    for t in truth:
        if len(found) == 0:
            break
        j = int(np.argmin(np.abs(found - t)))
        if not used[j] and abs(found[j] - t) <= tol:
            used[j] = True
            errors.append(found[j] - t)
    errors = np.array(errors) * 1000
    found_share = len(errors) / max(1, len(truth))
    print(f"{label}")
    print(f"  drum hits found      {len(errors)} of {len(truth)} ({100 * found_share:.0f}%)")
    print(f"  other detections     {int((~used).sum())} of {len(found)} (not drum hits; some are other instruments)")
    if len(errors):
        a = np.abs(errors)
        print(f"  timing error         median {np.median(errors):+.1f} ms, |error| median {np.median(a):.1f} ms, "
              f"90th percentile {np.percentile(a, 90):.1f} ms, within 2 ms: {100 * (a <= 2.0).mean():.0f}%, "
              f"within 5 ms: {100 * (a <= 5.0).mean():.0f}%")
    return found_share, errors


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("drums", type=pathlib.Path, help="the isolated drum stem (WAV)")
    ap.add_argument("mix", type=pathlib.Path, help="the full mix (WAV)")
    args = ap.parse_args()
    if not ANALYZE.exists():
        sys.exit(f"{ANALYZE} not found: build sane_analyze in Release")

    drums, rate = read_wav(args.drums)
    truth = ground_truth(mid(drums), rate)
    print(f"Ground truth: {len(truth)} hits in {args.drums.name} ({len(drums[0]) / rate:.1f} s)\n")
    onsets, _ = sane_onsets(args.drums)
    score(truth, onsets, "SANE on the drum stem alone")
    onsets, _ = sane_onsets(args.mix)
    score(truth, onsets, "SANE on the full mix")


if __name__ == "__main__":
    main()
