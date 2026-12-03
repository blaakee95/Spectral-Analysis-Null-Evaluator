#!/usr/bin/env python3
"""Build the SANE that ships and zip it for testers, on Windows or macOS.

Windows: builds the `vs-ship` preset (Release, no test hooks, not deployed over the dev build in the
user's VST3 folder, with debug symbols) and writes local/release/SANE-<version>-<label>-win64.zip:

  SANE.vst3/              the plugin bundle, without its .pdb
  Read me first.txt       install steps and where to send feedback
  SANE manual.md          docs/manual.md
  LICENSE, THIRD_PARTY_NOTICES.md

and, beside it, SANE-<version>-<label>-win64.pdb.

macOS (GitHub Actions builds it: .github/workflows/mac-build.yml): builds the `mac-ship` preset
(universal arm64 + x86_64, no test hooks, not deployed), signs both bundles ad hoc, and writes
local/release/SANE-<version>-<label>-mac.zip with SANE.component (Audio Unit, for Logic) and
SANE.vst3 in place of the Windows bundle, and a Mac read-me. Beside it,
SANE-<version>-<label>-mac-symbols.zip holds the .dSYM folders.

The symbols turn a tester's crash report into lines of code, and only match this exact build. Keep
them, don't hand them out.

Checks before zipping (any failure: no zip):
  - config.h's PLUG_VERSION_STR and PLUG_VERSION_HEX, and the version in resources/main.rc, match
    project(SANE VERSION ...) in CMakeLists.txt
  - SANE_BUILD_LABEL is set (a beta build must say which one it is)
  - no binary contains the test hook (no "SANE_TAP_DUMP" string)
  - Windows: the .pdb is from this build. macOS: each binary holds both architectures, and the
    signatures verify

Run the release checklist's other checks too (.dev/docs/release-checklist.md); this script doesn't.
To run plugin_check.py on the shipped Windows bundle: python scripts/plugin_check.py --plugin build/vs-ship/out/SANE.vst3

Usage:
  python scripts/make_release.py
  python scripts/make_release.py --no-build        # zip the existing ship build
  python scripts/make_release.py --feedback "..."  # another feedback line than GitHub Issues

Exit code 0 on success, 1 if a check fails, 2 on a setup error. Standard library only.
"""

import argparse
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

from sane_common import REPO, fail_setup

OUT_DIR = REPO / "local" / "release"
MAC = sys.platform == "darwin"
FEEDBACK = ("Report bugs and ask questions at\n"
            "https://github.com/blaakee95/Spectral-Analysis-Null-Evaluator/issues")

README_WIN = """SANE {version} ({label}): Spectral Analysis Null Evaluator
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

README_MAC = """SANE {version} ({label}): Spectral Analysis Null Evaluator
by blaakee95

SANE checks stems against the mix they came from. It is an Audio Unit (for Logic Pro and other
Audio Unit hosts) and a VST3 effect for macOS.

REQUIREMENTS
- macOS 10.15 or later, on an Apple Silicon or Intel Mac
- A DAW that can route a track to a plug-in's sidechain input: Logic Pro (Audio Unit), or any DAW
  that loads VST3 plug-ins

INSTALL
1. Quit your DAW.
2. In Finder, choose Go > Go to Folder and open
       ~/Library/Audio/Plug-Ins
   Copy "SANE.component" into its "Components" folder, and "SANE.vst3" into its "VST3" folder
   (create a folder if it isn't there). You only need the one your DAW uses; Logic uses
   SANE.component.
3. This beta isn't notarized by Apple, so macOS blocks it until you clear the download flag once.
   Open Terminal (in Applications > Utilities) and paste this line, then press Return:
       xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/SANE.component ~/Library/Audio/Plug-Ins/VST3/SANE.vst3
   (It's fine if it says one of them doesn't exist.)
4. Start your DAW. Logic checks new Audio Units when it starts; SANE is listed under
   Audio Units > blaakee95 > SANE. If Logic reports that it failed validation, open
   Logic Pro > Settings > Plug-in Manager, select SANE and click "Reset & Rescan Selection".

In Logic, insert SANE on the stems' bus, then choose the reference track in the "Side Chain" menu
at the top of SANE's plug-in window. Then read "SANE manual.md" (TextEdit opens it) from
"Setting up".

To uninstall, delete SANE.component and SANE.vst3 from those folders.

THIS IS A BETA
Please report anything that looks wrong, confusing or crashes. With each report, say:
- your DAW and its version, your macOS version and your Mac (Apple Silicon or Intel)
- the sample rate and buffer size
- the version shown at the top right of SANE's window
and attach a screenshot of SANE's window if you can. If your DAW crashes, macOS offers to show a
crash report: please copy it into your message.

{feedback}

SANE is free software under the MIT licence: see LICENSE and THIRD_PARTY_NOTICES.md.
VST is a trademark of Steinberg Media Technologies GmbH.
"""


def check(ok, msg, problems):
    if not ok:
        problems.append(msg)


def report(problems):
    """Prints the problems and returns 1, or returns 0 if there are none."""
    for p in problems:
        print(f"FAIL: {p}")
    if problems:
        print("RESULT: FAIL")
        return 1
    return 0


def config_define(text, name):
    m = re.search(rf'^#define {name} (.+)$', text, re.M)
    return m.group(1).strip() if m else None


def run(cmd, **kwargs):
    print("+", " ".join(str(c) for c in cmd), flush=True)
    return subprocess.run(cmd, cwd=REPO, **kwargs)


def build(preset, targets):
    for cmd in (["cmake", "--preset", preset], ["cmake", "--build", "--preset", preset, "--target", *targets]):
        if run(cmd).returncode != 0:
            return False
    return True


def release_windows(args, stem, readme):
    bundle = REPO / "build" / "vs-ship" / "out" / "SANE.vst3"
    if not args.no_build and not build("vs-ship", ["SANE-vst3"]):
        print("RESULT: FAIL (build)")
        return 1

    binary = bundle / "Contents" / "x86_64-win" / "SANE.vst3"
    if not binary.exists():
        fail_setup(f"{binary.relative_to(REPO)} not found; run without --no-build")
    pdb = binary.with_suffix(".pdb")
    problems = []
    check(b"SANE_TAP_DUMP" not in binary.read_bytes(),
          "the binary contains the test hook (SANE_TAP_DUMP): build the vs-ship preset", problems)
    check(pdb.exists() and pdb.stat().st_mtime >= binary.stat().st_mtime - 60,
          f"no debug symbols from this build ({pdb.relative_to(REPO)}): build the vs-ship preset", problems)
    if report(problems):
        return 1

    zip_path = OUT_DIR / f"{stem}-win64.zip"
    pdb_path = zip_path.with_suffix(".pdb")
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(bundle.rglob("*")):
            if f.is_file() and f.suffix.lower() != ".pdb":
                z.write(f, pathlib.PurePosixPath("SANE.vst3", *f.relative_to(bundle).parts))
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
    return 0


def release_mac(args, stem, readme):
    out = REPO / "build" / "mac-ship" / "out"
    bundles = {"AU": out / "SANE.component", "VST3": out / "SANE.vst3"}
    if not args.no_build and not build("mac-ship", ["SANE-au", "SANE-vst3"]):
        print("RESULT: FAIL (build)")
        return 1

    problems = []
    for fmt, bundle in bundles.items():
        binary = bundle / "Contents" / "MacOS" / "SANE"
        if not binary.exists():
            fail_setup(f"{binary.relative_to(REPO)} not found; run without --no-build")
        check(b"SANE_TAP_DUMP" not in binary.read_bytes(),
              f"the {fmt} binary contains the test hook (SANE_TAP_DUMP): build the mac-ship preset", problems)
        archs = subprocess.run(["lipo", "-archs", str(binary)], capture_output=True, text=True).stdout.split()
        check({"arm64", "x86_64"} <= set(archs), f"the {fmt} binary isn't universal (has: {' '.join(archs) or 'none'})", problems)
    if report(problems):
        return 1

    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        stage, symbols = tmp / "stage", tmp / "symbols"
        stage.mkdir()
        symbols.mkdir()
        for fmt, bundle in bundles.items():
            binary = bundle / "Contents" / "MacOS" / "SANE"
            # Symbols first: dsymutil reads the debug map that signing leaves alone, but do it on the
            # exact binary that ships.
            if run(["dsymutil", binary, "-o", symbols / f"SANE-{fmt}.dSYM"]).returncode != 0:
                problems.append(f"dsymutil failed on the {fmt} binary")
            # Ad hoc: free, no Apple account. Testers clear the quarantine flag once (see the read-me).
            if run(["codesign", "--force", "--deep", "--sign", "-", bundle]).returncode != 0:
                problems.append(f"codesign failed on {bundle.name}")
            elif run(["codesign", "--verify", "--deep", "--strict", bundle]).returncode != 0:
                problems.append(f"the signature of {bundle.name} doesn't verify")
            shutil.copytree(bundle, stage / bundle.name, symlinks=True)
        if report(problems):
            return 1

        (stage / "Read me first.txt").write_text(readme, encoding="utf-8")
        shutil.copy2(REPO / "docs" / "manual.md", stage / "SANE manual.md")
        shutil.copy2(REPO / "LICENSE", stage / "LICENSE")
        shutil.copy2(REPO / "THIRD_PARTY_NOTICES.md", stage / "THIRD_PARTY_NOTICES.md")

        zip_path = OUT_DIR / f"{stem}-mac.zip"
        symbols_path = OUT_DIR / f"{stem}-mac-symbols.zip"
        for path in (zip_path, symbols_path):
            path.unlink(missing_ok=True)
        # ditto keeps the bundles' permissions, symlinks and signatures, as Finder's Compress does.
        for src, dst in ((stage, zip_path), (symbols, symbols_path)):
            if run(["ditto", "-c", "-k", "--norsrc", src, dst]).returncode != 0:
                return report([f"ditto couldn't write {dst.name}"])
        names = sorted(str(p.relative_to(stage)) for p in stage.iterdir())

    for n in names:
        print(f"  {n}")
    print(f"wrote {zip_path.relative_to(REPO)}")
    print(f"wrote {symbols_path.relative_to(REPO)} (keep it with the zip; not for testers)")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--feedback", default=FEEDBACK,
                    help="where users send reports, as a sentence for the read-me (default: GitHub Issues)")
    ap.add_argument("--no-build", action="store_true", help="don't configure and build; zip the existing ship build")
    args = ap.parse_args()

    config = (REPO / "config.h").read_text(encoding="utf-8")
    cmake = (REPO / "CMakeLists.txt").read_text(encoding="utf-8")
    rc = (REPO / "resources" / "main.rc").read_text(encoding="utf-8")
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
    rc_versions = {v.replace(",", ".") for v in re.findall(r"^(?:FILE|PRODUCT)VERSION ([\d,]+)", rc, re.M)}
    rc_versions |= {v + ".0" for v in re.findall(r'"(?:File|Product)Version", "([\d.]+)"', rc)}
    check(rc_versions == {cmake_version + ".0"},
          f"resources/main.rc says {', '.join(sorted(rc_versions)) or 'nothing'}, CMakeLists.txt says {cmake_version}", problems)
    check(bool(label), 'SANE_BUILD_LABEL is empty: set it ("beta") for a build that goes to testers', problems)
    if report(problems):
        return 1

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    stem = f"SANE-{version}-{re.sub(r'[^A-Za-z0-9]+', '', label)}"
    template = README_MAC if MAC else README_WIN
    readme = template.format(version=version, label=label, feedback=args.feedback.strip())
    result = release_mac(args, stem, readme) if MAC else release_windows(args, stem, readme)
    if result == 0:
        print("RESULT: PASS")
    return result


if __name__ == "__main__":
    sys.exit(main())
