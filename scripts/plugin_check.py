#!/usr/bin/env python3
"""Host-independent stress tests of the built SANE.vst3: pluginval and Steinberg's VST3 validator.

pluginval (Tracktion) loads the plugin the way a host does and exercises it: cold and warm opens,
the editor (also while processing), audio at many sample rates and block sizes, state save and
restore, automation, bus layouts and, at strictness 6 and up, parameter fuzzing. With the VST3
validator it also runs Steinberg's own conformance suite. These catch the crashes and API misuse
that hosts other than REAPER tend to hit.

Tools are fetched once into local/tools/ (git-ignored):
  pluginval   the pinned release zip from GitHub, checked against its SHA-256
  validator   built from the VST3 SDK at the version iPlug2 uses (needs git, CMake and VS 2022)

Usage:
  python scripts/plugin_check.py                  # strictness 10, the default sample rates and block sizes
  python scripts/plugin_check.py --strictness 5   # quicker
  python scripts/plugin_check.py --skip-gui       # no editor tests (for a session without a desktop)

Logs go to local/plugin-check/. Prints RESULT: PASS or FAIL.
Exit code 0 if both tools pass, 1 if either fails, 2 on a setup error.
Uses only the Python standard library.
"""

import argparse
import hashlib
import pathlib
import shutil
import subprocess
import sys
import urllib.request
import zipfile

REPO = pathlib.Path(__file__).resolve().parent.parent
TOOLS = REPO / "local" / "tools"
LOGS = REPO / "local" / "plugin-check"
PLUGIN = REPO / "build" / "vs" / "out" / "SANE.vst3"

PLUGINVAL_VERSION = "v1.0.4"
PLUGINVAL_URL = f"https://github.com/Tracktion/pluginval/releases/download/{PLUGINVAL_VERSION}/pluginval_Windows.zip"
PLUGINVAL_SHA256 = "c08e61ce3b96db41636f8ec7e76f4c7e2c13ebdac7fa1b5a1f52b4f32ec715ab"
PLUGINVAL_DIR = TOOLS / f"pluginval-{PLUGINVAL_VERSION.lstrip('v')}"

# Keep in step with the SDK version in .dev/docs/dev-env-restore.md (download-vst3-sdk.sh).
VST3SDK_TAG = "v3.8.1_build_84"
VST3SDK_DIR = TOOLS / "vst3sdk-3.8.1"
VALIDATOR = VST3SDK_DIR / "build" / "bin" / "Release" / "validator.exe"

# Wider than pluginval's defaults: odd and extreme block sizes are where hosts differ most.
SAMPLE_RATES = "22050,44100,48000,88200,96000,192000"
BLOCK_SIZES = "1,17,64,333,512,1024,4096"


def fail_setup(msg):
    print(f"setup error: {msg}", file=sys.stderr)
    sys.exit(2)


def run(cmd, log=None, **kwargs):
    if log is None:
        return subprocess.run(cmd, **kwargs).returncode
    with open(log, "w", encoding="utf-8", errors="replace") as f:
        return subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, **kwargs).returncode


def ensure_pluginval():
    exe = PLUGINVAL_DIR / "pluginval.exe"
    if exe.exists():
        return exe
    PLUGINVAL_DIR.mkdir(parents=True, exist_ok=True)
    zip_path = PLUGINVAL_DIR / "pluginval_Windows.zip"
    print(f"Downloading pluginval {PLUGINVAL_VERSION} ...")
    with urllib.request.urlopen(PLUGINVAL_URL, timeout=120) as r:
        zip_path.write_bytes(r.read())
    digest = hashlib.sha256(zip_path.read_bytes()).hexdigest()
    if digest != PLUGINVAL_SHA256:
        zip_path.unlink()
        fail_setup(f"pluginval download has SHA-256 {digest}, expected {PLUGINVAL_SHA256}")
    with zipfile.ZipFile(zip_path) as z:
        z.extract("pluginval.exe", PLUGINVAL_DIR)
    return exe


def ensure_validator():
    if VALIDATOR.exists():
        return VALIDATOR
    for tool in ("git", "cmake"):
        if shutil.which(tool) is None:
            fail_setup(f"{tool} not found (needed to build the VST3 validator)")
    if not VST3SDK_DIR.exists():
        print(f"Cloning the VST3 SDK {VST3SDK_TAG} ...")
        if run(["git", "clone", "-q", "--depth", "1", "--branch", VST3SDK_TAG, "--recurse-submodules", "--shallow-submodules",
                "https://github.com/steinbergmedia/vst3sdk.git", str(VST3SDK_DIR)]) != 0:
            fail_setup("cloning the VST3 SDK failed")
    print("Building the VST3 validator ...")
    build = VST3SDK_DIR / "build"
    log = TOOLS / "vst3-validator-build.log"
    if run(["cmake", "-S", str(VST3SDK_DIR), "-B", str(build), "-G", "Visual Studio 17 2022", "-A", "x64",
            "-DSMTG_ENABLE_VST3_PLUGIN_EXAMPLES=OFF", "-DSMTG_ENABLE_VST3_HOSTING_EXAMPLES=ON",
            "-DSMTG_ENABLE_VSTGUI_SUPPORT=OFF", "-DSMTG_CREATE_PLUGIN_LINK=OFF", "-DSMTG_RUN_VST_VALIDATOR=OFF"], log) != 0 \
            or run(["cmake", "--build", str(build), "--config", "Release", "--target", "validator"], log) != 0 \
            or not VALIDATOR.exists():
        fail_setup(f"building the VST3 validator failed, see {log}")
    return VALIDATOR


def summary_line(log, needles):
    for line in reversed(log.read_text(encoding="utf-8", errors="replace").splitlines()):
        if any(n in line for n in needles):
            return line.strip()
    return "(no summary in log)"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--plugin", type=pathlib.Path, default=PLUGIN, help=f"VST3 bundle to test (default: {PLUGIN.relative_to(REPO)})")
    ap.add_argument("--strictness", type=int, default=10, choices=range(1, 11), metavar="1-10",
                    help="pluginval strictness (default 10; 5 is pluginval's recommended minimum)")
    ap.add_argument("--skip-gui", action="store_true", help="skip the tests that open the editor")
    ap.add_argument("--timeout-ms", type=int, default=300000, help="pluginval's no-output timeout (default 300000)")
    args = ap.parse_args()

    if sys.platform != "win32":
        fail_setup("this script runs on Windows (the dev VM)")
    plugin = args.plugin.resolve()
    if not plugin.exists():
        fail_setup(f"{plugin} not found; build it first: cmake --build --preset vs-release --target SANE-vst3")

    pluginval = ensure_pluginval()
    validator = ensure_validator()
    LOGS.mkdir(parents=True, exist_ok=True)

    print(f"Plugin: {plugin}")
    ok = True

    log = LOGS / "vst3-validator.txt"
    code = run([str(validator), str(plugin)], log)
    print(f"  VST3 validator   {'pass' if code == 0 else 'FAIL'}   {summary_line(log, ['Result:'])}   ({log.relative_to(REPO)})")
    ok &= code == 0

    log = LOGS / "pluginval.txt"
    cmd = [str(pluginval), "--strictness-level", str(args.strictness), "--timeout-ms", str(args.timeout_ms),
           "--sample-rates", SAMPLE_RATES, "--block-sizes", BLOCK_SIZES, "--vst3validator", str(validator)]
    if args.skip_gui:
        cmd.append("--skip-gui-tests")
    code = run(cmd + ["--validate", str(plugin)], log)
    print(f"  pluginval (strictness {args.strictness})   {'pass' if code == 0 else 'FAIL'}   ({log.relative_to(REPO)})")
    if code != 0:
        for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
            if "!!!" in line or "FAILED" in line or "*** " in line:
                print(f"    {line.strip()}")
    ok &= code == 0

    print("\nRESULT: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
