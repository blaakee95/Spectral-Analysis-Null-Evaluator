#!/usr/bin/env python3
"""Build the SANE that ships and zip it for testers.

Builds the `vs-ship` preset (Release, no test hooks, not deployed over the dev build in the user's
VST3 folder, with debug symbols), checks the build is fit to hand out, and writes
local/release/SANE-<version>-<label>-win64.zip holding:

  SANE.vst3/              the plugin bundle, without its .pdb
  Read me first.txt       install steps and where to send feedback
  SANE manual.md          docs/manual.md
  LICENSE, THIRD_PARTY_NOTICES.md

and, beside it, SANE-<version>-<label>-win64.pdb: the debug symbols, which turn a tester's crash
report into lines of code. They only match this exact build. Keep them, don't hand them out.

Checks before zipping (any failure: no zip):
  - config.h's PLUG_VERSION_STR and PLUG_VERSION_HEX match project(SANE VERSION ...) in CMakeLists.txt
  - SANE_BUILD_LABEL is set (a beta build must say which one it is)
  - the binary doesn't contain the test hook (no "SANE_TAP_DUMP" string)

Run the release checklist's other checks too (.dev/docs/release-checklist.md); this script doesn't.
To run plugin_check.py on the shipped bundle: python scripts/plugin_check.py --plugin build/vs-ship/out/SANE.vst3

Usage:
  python scripts/make_release.py --feedback "Email bugs and questions to someone@example.com"
  python scripts/make_release.py --feedback "..." --no-build    # zip the existing vs-ship build

Exit code 0 on success, 1 if a check fails, 2 on a setup error. Standard library only.
"""

import argparse
import pathlib
import re
import shutil
import subprocess
import sys
import zipfile

from sane_common import REPO, fail_setup

SHIP_BUNDLE = REPO / "build" / "vs-ship" / "out" / "SANE.vst3"
OUT_DIR = REPO / "local" / "release"

README = """SANE {version} ({label}): Spectral Analysis Null Evaluator
by blaakee95

SANE checks stems against the mix they came from. It is a VST3 effect for Windows.

REQUIREMENTS
- Windows 10 or 11, 64-bit
- A DAW that loads 64-bit VST3 plug-ins and can route a track to a plug-in's sidechain input
- A graphics driver with OpenGL 2.0 or later (without it, SANE's window stays empty; audio still
  passes through)

INSTALL
1. Close your DAW.
2. Copy the whole "SANE.vst3" folder into
       C:\\Program Files\\Common Files\\VST3
   (Windows asks for administrator permission.) If you can't use that folder, copy it to
       %LOCALAPPDATA%\\Programs\\Common\\VST3
   and make sure your DAW scans that folder too.
3. Start your DAW and let it rescan plug-ins. SANE is listed as "SANE" by "blaakee95".

Then read "SANE manual.md" (any text editor opens it) from "Setting up".

To uninstall, delete the SANE.vst3 folder.

THIS IS A BETA
Please report anything that looks wrong, confusing or crashes. With each report, say:
- your DAW and its version, and Windows 10 or 11
- the sample rate and buffer size
- your Windows display scaling (Settings > System > Display > Scale)
- the version shown at the top right of SANE's window
and attach a screenshot of SANE's window if you can.

{feedback}

SANE is free software under the MIT licence: see LICENSE and THIRD_PARTY_NOTICES.md.
VST is a trademark of Steinberg Media Technologies GmbH.
"""


def check(ok, msg, problems):
    if not ok:
        problems.append(msg)


def config_define(text, name):
    m = re.search(rf'^#define {name} (.+)$', text, re.M)
    return m.group(1).strip() if m else None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--feedback", required=True,
                    help="where testers send reports, as a sentence for the read-me (an email address, a form, a channel)")
    ap.add_argument("--no-build", action="store_true", help="don't configure and build; zip the existing vs-ship build")
    args = ap.parse_args()

    config = (REPO / "config.h").read_text(encoding="utf-8")
    cmake = (REPO / "CMakeLists.txt").read_text(encoding="utf-8")
    version = (config_define(config, "PLUG_VERSION_STR") or "").strip('"')
    version_hex = config_define(config, "PLUG_VERSION_HEX")
    label = (config_define(config, "SANE_BUILD_LABEL") or "").strip('"')
    m = re.search(r"project\(SANE VERSION (\d+)\.(\d+)\.(\d+)", cmake)
    if not (version and version_hex and m):
        fail_setup("couldn't read the version from config.h or CMakeLists.txt")

    problems = []
    major, minor, patch = (int(g) for g in m.groups())
    cmake_version = f"{major}.{minor}.{patch}"
    check(version == cmake_version, f"config.h says {version}, CMakeLists.txt says {cmake_version}", problems)
    check(int(version_hex, 16) == (major << 16) | (minor << 8) | patch,
          f"PLUG_VERSION_HEX {version_hex} doesn't match {cmake_version}", problems)
    check(bool(label), 'SANE_BUILD_LABEL is empty: set it ("beta") for a build that goes to testers', problems)
    if problems:
        for p in problems:
            print(f"FAIL: {p}")
        print("RESULT: FAIL")
        return 1

    if not args.no_build:
        for cmd in (["cmake", "--preset", "vs-ship"],
                    ["cmake", "--build", "--preset", "vs-ship", "--target", "SANE-vst3"]):
            print("+", " ".join(cmd), flush=True)
            if subprocess.run(cmd, cwd=REPO).returncode != 0:
                print("RESULT: FAIL (build)")
                return 1

    binary = SHIP_BUNDLE / "Contents" / "x86_64-win" / "SANE.vst3"
    if not binary.exists():
        fail_setup(f"{binary.relative_to(REPO)} not found; run without --no-build")
    pdb = binary.with_suffix(".pdb")
    check(b"SANE_TAP_DUMP" not in binary.read_bytes(),
          "the binary contains the test hook (SANE_TAP_DUMP): build the vs-ship preset", problems)
    check(pdb.exists() and pdb.stat().st_mtime >= binary.stat().st_mtime - 60,
          f"no debug symbols from this build ({pdb.relative_to(REPO)}): build the vs-ship preset", problems)
    if problems:
        for p in problems:
            print(f"FAIL: {p}")
        print("RESULT: FAIL")
        return 1

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    slug = re.sub(r"[^A-Za-z0-9]+", "", label)
    zip_path = OUT_DIR / f"SANE-{version}-{slug}-win64.zip"
    pdb_path = zip_path.with_suffix(".pdb")
    readme = README.format(version=version, label=label, feedback=args.feedback.strip())
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(SHIP_BUNDLE.rglob("*")):
            if f.is_file() and f.suffix.lower() != ".pdb":
                z.write(f, pathlib.PurePosixPath("SANE.vst3", *f.relative_to(SHIP_BUNDLE).parts))
        z.writestr("Read me first.txt", readme.replace("\n", "\r\n"))
        z.write(REPO / "docs" / "manual.md", "SANE manual.md")
        z.write(REPO / "LICENSE", "LICENSE")
        z.write(REPO / "THIRD_PARTY_NOTICES.md", "THIRD_PARTY_NOTICES.md")
        names = z.namelist()

    shutil.copy2(pdb, pdb_path)

    for n in names:
        print(f"  {n}")
    print(f"wrote {zip_path.relative_to(REPO)}")
    print(f"wrote {pdb_path.relative_to(REPO)} (keep it with the zip; not for testers)")
    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
