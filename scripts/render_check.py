#!/usr/bin/env python3
"""Headless render checks for SANE against a REAPER test project.

The project must have one track with SANE on it (the stem bus) and a receive on that track
from the reference track (SANE's sidechain). See .dev/docs/dev-environment.md.

Renders three variants of the project's master mix with REAPER's command line:
  sane.wav       the stem bus through SANE
  bypass.wav     the stem bus with SANE bypassed (the raw stem sum)
  reference.wav  the reference track alone

Then checks, using sane_analyze:
  1. passthrough: sane.wav must be sample-identical to bypass.wav
  2. null report: bypass.wav (stems) against reference.wav, saved as report.txt / report.json
  3. baseline (if baseline.json exists next to the project): the null figures must match it
  4. analysis tap: while sane.wav renders, the plugin records every packet its analysis receives
     (SANE_TAP_DUMP, a test hook in builds with SANE_TEST_HOOKS) to tap.bin; each packet must match
     the mid of bypass.wav and reference.wav at its song position. This proves the analysis sees
     exactly the audio SANE receives (mid and side). Skipped (with a note) for a plugin built without the hook.
  5. stems (only with --stems): renders each stem track in the SANE bus's folder alone, SANE bypassed,
     to renders/stems/<stem>.wav, and reports its energy share and stem fit against the reference
     (overall and per octave band; see .dev/docs/metrics.md, "Stem fit"). A report only: it doesn't
     affect PASS/FAIL. Reports are saved next to the renders.

Exit code 0 if every check passes, 1 if a check fails, 2 on a setup error.
Uses only the Python standard library.
"""

import argparse
import base64
import json
import os
import pathlib
import struct
import subprocess
import sys
import time

REPO = pathlib.Path(__file__).resolve().parent.parent
VARIANTS = ("sane", "bypass", "reference")
BASELINE_TOLERANCE_DB = 0.1
PHASE_DEG_TOLERANCE = 2.0
PHASE_COHERENCE_TOLERANCE = 0.02
FIT_CELL = 13  # width of one band's column in the --stems table


def fail_setup(msg):
    print(f"setup error: {msg}", file=sys.stderr)
    sys.exit(2)


# ---------------------------------------------------------------------------------------------
# .rpp editing


class Project:
    def __init__(self, path):
        self.path = path
        raw = path.read_bytes()
        self.newline = "\r\n" if b"\r\n" in raw else "\n"
        self.lines = raw.decode("utf-8").splitlines()

    def copy(self):
        other = Project.__new__(Project)
        other.path, other.newline, other.lines = self.path, self.newline, list(self.lines)
        return other

    def tracks(self):
        """(start, end) line ranges of the top-level tracks, end being the closing '  >'."""
        out = []
        for i, line in enumerate(self.lines):
            if line.startswith("  <TRACK"):
                j = i + 1
                while self.lines[j] != "  >":
                    j += 1
                out.append((i, j))
        return out

    def track_line(self, track, key):
        for k in range(track[0], track[1]):
            if self.lines[k].startswith("    " + key + " "):
                return k
        return None

    def set_track_value(self, track, key, value):
        k = self.track_line(track, key)
        if k is None:
            fail_setup(f"track at line {track[0] + 1} has no {key}")
        self.lines[k] = f"    {key} {value}"

    def set_or_add_track_value(self, track, key, value):
        """Like set_track_value, but inserts the line after the track's NAME when it's missing.
        Moves the lines after it: call before taking line numbers that follow this track."""
        if self.track_line(track, key) is not None:
            self.set_track_value(track, key, value)
            return
        k = self.track_line(track, "NAME")
        self.lines.insert((k if k is not None else track[0]) + 1, f"    {key} {value}")

    def track_name(self, track):
        k = self.track_line(track, "NAME")
        if k is None:
            return f"track {track[0] + 1}"
        return self.lines[k].split(" ", 5)[-1].strip().strip('"')

    def set_project_value(self, key, value):
        for k, line in enumerate(self.lines):
            if line.startswith("  " + key + " "):
                self.lines[k] = f"  {key} {value}"
                return
        self.lines.insert(1, f"  {key} {value}")

    def absolute_media(self):
        base = self.path.parent
        for k, line in enumerate(self.lines):
            stripped = line.lstrip()
            if stripped.startswith('FILE "'):
                rel, rest = stripped[6:].split('"', 1)
                full = pathlib.Path(rel)
                if not full.is_absolute():
                    full = (base / rel).resolve()
                if not full.exists():
                    fail_setup(f"media file not found: {full}")
                indent = line[: len(line) - len(stripped)]
                self.lines[k] = f'{indent}FILE "{full}"{rest}'

    def save(self, path):
        path.write_bytes((self.newline.join(self.lines) + self.newline).encode("utf-8"))


def check_pin_map(state_line):
    """REAPER stores each plugin's pin mapping at the start of its state blob: a magic, the input
    pin count, one 64-bit track-channel mask per input pin, then the same for outputs. SANE needs
    inputs 1-4 on track channels 1-4 (stems L/R, reference L/R) and outputs 1-2 on channels 1-2."""
    try:
        blob = base64.b64decode(state_line.strip())
        pos = 8
        n_in = struct.unpack_from("<i", blob, pos)[0]
        pos += 4
        ins = [struct.unpack_from("<Q", blob, pos + 8 * i)[0] for i in range(n_in)]
        pos += 8 * n_in
        n_out = struct.unpack_from("<i", blob, pos)[0]
        pos += 4
        outs = [struct.unpack_from("<Q", blob, pos + 8 * i)[0] for i in range(n_out)]
    except (ValueError, struct.error):
        print("warning: could not read SANE's pin mapping", file=sys.stderr)
        return

    def chans(mask):
        return [c + 1 for c in range(64) if mask >> c & 1]

    problems = [f"input pin {i + 1} reads track channels {chans(m)}" for i, m in enumerate(ins) if m != 1 << i]
    problems += [f"output pin {i + 1} writes track channels {chans(m)}" for i, m in enumerate(outs) if m != 1 << i]
    if problems:
        fail_setup("SANE's pin mapping isn't the default (open the FX pin connector and reset it):\n  " + "\n  ".join(problems))


def find_routing(project):
    """Index of the SANE bus track, the line of SANE's BYPASS entry, and the reference track index."""
    tracks = project.tracks()
    bus = None
    for n, t in enumerate(tracks):
        for k in range(t[0], t[1]):
            if '<VST "VST3: SANE' in project.lines[k]:
                bus = n
                check_pin_map(project.lines[k + 1])
                bypass_line = None
                for b in range(k - 1, t[0], -1):  # the FX's BYPASS line precedes its <VST block
                    if project.lines[b].strip().startswith("BYPASS "):
                        bypass_line = b
                        break
                break
        if bus is not None:
            break
    if bus is None:
        fail_setup("no track has SANE on it")
    if bypass_line is None:
        fail_setup("could not find SANE's BYPASS entry")

    recv = project.track_line(tracks[bus], "AUXRECV")
    if recv is None:
        fail_setup("the SANE track has no receive: route the reference to its channels 3/4")
    fields = project.lines[recv].split()
    ref = int(fields[1])
    if fields[9] != "2":
        print(f"warning: the receive goes to channel index {fields[9]}, not 2 (channels 3/4)", file=sys.stderr)
    return tracks, bus, bypass_line, ref


def write_variants(project, out_dir):
    # Project-wide settings first: set_project_value inserts lines a project lacks (a generated one
    # may have no RENDER_* lines), which would move every track and the BYPASS line found below.
    base = project.copy()
    base.absolute_media()
    base.set_project_value("RENDER_FILE", f'"{out_dir}"')
    base.set_project_value("RENDER_PATTERN", "render")
    base.set_project_value("RENDER_STEMS", "0")  # master mix
    base.set_project_value("RENDER_ADDTOPROJ", "0")
    base.set_project_value("RENDER_DITHER", "0")
    base.set_project_value("RENDER_FMT", "0 2 0")  # stereo
    base.set_project_value("RENDER_RANGE", "1 0 0 0 1000")  # whole project, 1 s tail
    tracks, bus, bypass_line, ref = find_routing(base)
    var_dir = out_dir / "_variants"
    var_dir.mkdir(parents=True, exist_ok=True)
    paths = {}
    for name in VARIANTS:
        p = base.copy()
        p.set_project_value("RENDER_PATTERN", name)  # replaces the line above: nothing moves
        if name in ("sane", "bypass"):
            p.set_track_value(tracks[ref], "MAINSEND", "0 0")
            p.set_track_value(tracks[bus], "MAINSEND", "1 0")
        if name == "bypass":
            indent = p.lines[bypass_line][: len(p.lines[bypass_line]) - len(p.lines[bypass_line].lstrip())]
            p.lines[bypass_line] = indent + "BYPASS 1 0 0"
        if name == "reference":
            p.set_track_value(tracks[ref], "MAINSEND", "1 0")
            p.set_track_value(tracks[bus], "MAINSEND", "0 0")
        paths[name] = var_dir / f"{name}.rpp"
        p.save(paths[name])
    return paths


def stem_tracks(project, bus):
    """Indices of the tracks inside the SANE bus's folder (REAPER's ISBUS folder depth)."""
    tracks = project.tracks()
    out, depth = [], 0
    for n in range(bus, len(tracks)):
        k = project.track_line(tracks[n], "ISBUS")
        fields = project.lines[k].split() if k is not None else ["ISBUS", "0", "0"]
        if n > bus:
            out.append(n)
        depth += int(fields[2]) if fields[1] in ("1", "2") else 0
        if n > bus and depth <= 0:
            break
        if n == bus and depth <= 0:
            break  # the bus isn't a folder
    return out


def safe_name(name):
    return "".join(c if c.isalnum() or c in "-_" else "_" for c in name).strip("_") or "stem"


def write_stem_variants(project, out_dir):
    """One project per stem: that stem alone through the bus, SANE bypassed, the reference not on the master."""
    base = project.copy()
    base.absolute_media()
    base.set_project_value("RENDER_FILE", f'"{out_dir}"')
    base.set_project_value("RENDER_PATTERN", "render")
    base.set_project_value("RENDER_STEMS", "0")
    base.set_project_value("RENDER_ADDTOPROJ", "0")
    base.set_project_value("RENDER_DITHER", "0")
    base.set_project_value("RENDER_FMT", "0 2 0")
    base.set_project_value("RENDER_RANGE", "1 0 0 0 1000")
    tracks, bus, bypass_line, ref = find_routing(base)
    stems = stem_tracks(base, bus)
    var_dir = out_dir / "_variants"
    var_dir.mkdir(parents=True, exist_ok=True)
    paths = {}
    for keep in stems:
        name = safe_name(base.track_name(tracks[keep]))
        p = base.copy()
        p.set_project_value("RENDER_PATTERN", name)
        indent = p.lines[bypass_line][: len(p.lines[bypass_line]) - len(p.lines[bypass_line].lstrip())]
        p.lines[bypass_line] = indent + "BYPASS 1 0 0"
        # Edit from the last track backwards, so inserted lines don't move tracks still to be edited.
        for n in sorted(set(stems) | {bus, ref}, reverse=True):
            t = p.tracks()[n]
            if n == ref:
                p.set_track_value(t, "MAINSEND", "0 0")
            elif n == bus:
                p.set_track_value(t, "MAINSEND", "1 0")
            else:
                p.set_or_add_track_value(t, "MUTESOLO", "0 0 0" if n == keep else "1 0 0")
        paths[name] = var_dir / f"{name}.rpp"
        p.save(paths[name])
    return paths


def format_fit_row(label, rep):
    fit = rep.get("stemFitDb")
    cells = []
    for b in rep.get("fitBands", []):
        if b["fitDb"] is None:
            text = "--"
        elif b["uncertaintyDb"] > 3.0:
            text = "(n/a)"
        else:
            text = f"{b['fitDb']:+.1f}+/-{b['uncertaintyDb']:.1f}"
        cells.append(f"{text:>{FIT_CELL}}")
    fit_text = f"{fit:+7.2f}" if fit is not None else f"{'--':>7}"
    return f"  {label:16} {rep['energyShareDb']:+7.1f} {fit_text}" + "".join(cells)


def check_stems(args, project_path, out_dir, tool, full_sum_report):
    project = Project(project_path)
    count = len(stem_tracks(project, find_routing(project)[1]))
    if count < 2:
        print(f"  skipped: the SANE bus's folder has {count} stem track(s), so a single stem is the whole sum")
        return
    stem_dir = out_dir / "stems"
    stem_dir.mkdir(exist_ok=True)
    variants = write_stem_variants(project, stem_dir)
    reference = out_dir / "reference.wav"
    print(f"  {len(variants)} stems; read each fit against the full sum's (0 dB when the stems sum to the mix)")
    rows = [format_fit_row("full sum", full_sum_report)]
    for name, rpp in variants.items():
        wav = stem_dir / f"{name}.wav"
        if not args.skip_render:
            render(args.reaper, rpp, wav, args.timeout)
        elif not wav.exists():
            fail_setup(f"{wav} not found: run with --stems once without --skip-render")
        text = run_tool(tool, "null", wav, reference)
        js = run_tool(tool, "null", wav, reference, "--json")
        if text.returncode != 0 or js.returncode != 0:
            fail_setup(f"sane_analyze failed on {wav.name}: {(text.stderr or js.stderr).strip()}")
        (stem_dir / f"{name}.txt").write_text(text.stdout, encoding="utf-8")
        (stem_dir / f"{name}.json").write_text(js.stdout, encoding="utf-8")
        rows.append(format_fit_row(name, json.loads(js.stdout)))
    bands = [b["centreHz"] for b in full_sum_report.get("fitBands", [])]
    header = "".join(f"{(f'{hz / 1000:g}k' if hz >= 1000 else f'{hz:.0f}'):>{FIT_CELL}}" for hz in bands)
    print(f"\n  {'':16} {'share':>7} {'fit':>7}{header}")
    print("\n".join(rows))
    print("  share and fit in dB; per band: fit +/- uncertainty, (n/a) where the uncertainty exceeds 3 dB,")
    print(f"  -- where the stem is absent or cancels the mix there. Reports in {stem_dir}")


# ---------------------------------------------------------------------------------------------
# Rendering and checks


def render(reaper, rpp, wav, timeout, tap_dump=None):
    if wav.exists():
        wav.unlink()
    env = None
    if tap_dump is not None:
        if tap_dump.exists():
            tap_dump.unlink()
        env = dict(os.environ, SANE_TAP_DUMP=str(tap_dump))
    started = time.time()
    cmd = [str(reaper), "-newinst", "-nosplash", "-renderproject", str(rpp)]
    try:
        subprocess.run(cmd, timeout=timeout, check=False, env=env)
    except subprocess.TimeoutExpired:
        fail_setup(f"REAPER did not finish rendering {rpp.name} within {timeout} s (a dialog may be open)")
    if not wav.exists():
        fail_setup(f"REAPER finished but {wav} was not written")
    print(f"  rendered {wav.name} in {time.time() - started:.1f} s")


def find_analyzer(explicit):
    if explicit:
        return pathlib.Path(explicit)
    for rel in ("build/vs/Release/sane_analyze.exe", "build/vs/Debug/sane_analyze.exe", "build/tests/sane_analyze"):
        p = REPO / rel
        if p.exists():
            return p
    fail_setup("sane_analyze not found; build it (cmake --build --preset vs-release --target sane_analyze) or pass --analyze")


def run_tool(tool, *args):
    return subprocess.run([str(tool), *map(str, args)], capture_output=True, text=True)


def compare_baseline(report, baseline):
    """Returns (problems, missing): figures that moved by more than their tolerance, and report
    keys the baseline doesn't have yet (an older baseline; re-save it once the new figures are accepted)."""
    problems, missing = [], []

    def check(label, got, want, tolerance=BASELINE_TOLERANCE_DB, unit="dB"):
        if abs(got - want) > tolerance:
            problems.append(f"{label}: {got:+.2f} {unit}, baseline {want:+.2f} {unit}")

    def has(key):
        if key in baseline:
            return True
        missing.append(key)
        return False

    if report["lagSamples"] != baseline["lagSamples"]:
        problems.append(f"alignment: {report['lagSamples']} samples, baseline {baseline['lagSamples']}")
    check("best-fit gain", report["gainDb"], baseline["gainDb"])
    check("null after gain", report["gainCorrectedNullDb"], baseline["gainCorrectedNullDb"])
    for ch, want in baseline["broadbandNullDb"].items():
        check(f"broadband null {ch}", report["broadbandNullDb"].get(ch, float("nan")), want)
    for got, want in zip(report["bands"], baseline["bands"]):
        hz = want["centreHz"]
        check(f"{hz:g} Hz level delta", got["levelDeltaDb"], want["levelDeltaDb"])
        check(f"{hz:g} Hz null depth", got["residualDepthDb"], want["residualDepthDb"])

    if has("polarityInverted") and report["polarityInverted"] != baseline["polarityInverted"]:
        problems.append(f"polarity inverted: {report['polarityInverted']}, baseline {baseline['polarityInverted']}")
    if has("phaseBands"):
        for got, want in zip(report["phaseBands"], baseline["phaseBands"]):
            hz = want["centreHz"]
            check(f"{hz:g} Hz coherence", got["coherence"], want["coherence"], PHASE_COHERENCE_TOLERANCE, "")
            if want["coherence"] >= 0.5:  # phase means little where coherence is low
                wrapped = (got["phaseDeg"] - want["phaseDeg"] + 180.0) % 360.0 - 180.0
                check(f"{hz:g} Hz phase", want["phaseDeg"] + wrapped, want["phaseDeg"], PHASE_DEG_TOLERANCE, "deg")
    if has("onsetCount") and report["onsetCount"] != baseline["onsetCount"]:
        problems.append(f"onsets: {report['onsetCount']}, baseline {baseline['onsetCount']}")
    if has("medianAttackDeltaDb"):
        check("median attack difference", report["medianAttackDeltaDb"], baseline["medianAttackDeltaDb"])
    if has("medianPreEchoDb"):
        check("median pre-echo", report["medianPreEchoDb"], baseline["medianPreEchoDb"])
    return problems, missing


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("project", type=pathlib.Path, help="REAPER project (.rpp) with SANE on the stem bus")
    ap.add_argument("--reaper", default=os.environ.get("SANE_REAPER"), help="reaper.exe (default: $SANE_REAPER)")
    ap.add_argument("--analyze", help="sane_analyze executable (default: found in build/)")
    ap.add_argument("--skip-render", action="store_true", help="reuse the existing renders")
    ap.add_argument("--save-baseline", action="store_true", help="store this run's null report as baseline.json")
    ap.add_argument("--timeout", type=int, default=900, help="seconds allowed per render")
    ap.add_argument("--stems", action="store_true", help="also render each stem alone and report its energy share and stem fit")
    args = ap.parse_args()

    project_path = args.project.resolve()
    if not project_path.exists():
        fail_setup(f"{project_path} not found")
    out_dir = project_path.parent / "renders"
    out_dir.mkdir(exist_ok=True)
    tool = find_analyzer(args.analyze)
    wavs = {name: out_dir / f"{name}.wav" for name in VARIANTS}
    tap_dump = out_dir / "tap.bin"

    if not args.skip_render:
        if not args.reaper or not pathlib.Path(args.reaper).exists():
            fail_setup("REAPER not found: set SANE_REAPER or pass --reaper (close other REAPER windows that hold SANE.vst3 first)")
        print(f"Rendering {project_path.name} ...")
        variants = write_variants(Project(project_path), out_dir)
        for name in VARIANTS:
            render(args.reaper, variants[name], wavs[name], args.timeout, tap_dump if name == "sane" else None)

    ok = True

    print("\n[1] Passthrough: SANE active vs bypassed")
    r = run_tool(tool, "identical", wavs["sane"], wavs["bypass"])
    print("  " + (r.stdout or r.stderr).strip())
    if r.returncode != 0:
        ok = False

    print("\n[2] Null report: stem sum vs reference")
    text = run_tool(tool, "null", wavs["bypass"], wavs["reference"])
    js = run_tool(tool, "null", wavs["bypass"], wavs["reference"], "--json")
    if text.returncode != 0 or js.returncode != 0:
        print("  " + (text.stderr or js.stderr).strip())
        sys.exit(2)
    (out_dir / "report.txt").write_text(text.stdout, encoding="utf-8")
    (out_dir / "report.json").write_text(js.stdout, encoding="utf-8")
    print("  " + text.stdout.strip().replace("\n", "\n  "))
    report = json.loads(js.stdout)

    baseline_path = project_path.parent / "baseline.json"
    if args.save_baseline:
        baseline_path.write_text(js.stdout, encoding="utf-8")
        print(f"\n[3] Baseline saved to {baseline_path}")
    elif baseline_path.exists():
        print("\n[3] Baseline")
        problems, missing = compare_baseline(report, json.loads(baseline_path.read_text(encoding="utf-8")))
        if missing:
            print("  not in baseline yet (not checked): " + ", ".join(missing))
        if problems:
            ok = False
            print(f"  CHANGED (tolerance {BASELINE_TOLERANCE_DB} dB):")
            for p in problems:
                print("   - " + p)
        else:
            print(f"  matches baseline (within {BASELINE_TOLERANCE_DB} dB, {PHASE_DEG_TOLERANCE} deg, {PHASE_COHERENCE_TOLERANCE} coherence)")
    else:
        print("\n[3] No baseline.json yet: run with --save-baseline once the results look right")

    print("\n[4] Analysis tap: what SANE's analysis received vs the rendered audio")
    if tap_dump.exists():
        r = run_tool(tool, "tap", tap_dump, wavs["bypass"], wavs["reference"])
        print("  " + (r.stdout or r.stderr).strip().replace("\n", "\n  "))
        if r.returncode != 0:
            ok = False
    else:
        print("  skipped: no tap.bin (the plugin was built without SANE_TEST_HOOKS, or --skip-render with no earlier dump)")

    if args.stems:
        print("\n[5] Stems: each stem alone vs reference (a report; doesn't affect the result)")
        check_stems(args, project_path, out_dir, tool, report)

    print("\nRESULT: " + ("PASS" if ok else "FAIL"))
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
