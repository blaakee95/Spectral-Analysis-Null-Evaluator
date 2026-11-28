"""Shared by SANE's check scripts: the repo layout, finding sane_analyze, and setup errors.

Standard library only, so the scripts that don't need numpy (render_check, plugin_check) can use it.
Audio helpers that need numpy are in sane_audio.py.
"""

import pathlib
import sys

REPO = pathlib.Path(__file__).resolve().parent.parent

# The Release build: the checks that run the analysis over whole songs need it (Debug is about 25x slower).
RELEASE_ANALYZER = REPO / "build" / "vs" / "Release" / "sane_analyze.exe"
ANALYZER_BUILD_HINT = "cmake --build --preset vs-release --target sane_analyze"


def fail_setup(msg):
    """Exit with status 2: the check couldn't run (as opposed to running and failing)."""
    print(f"setup error: {msg}", file=sys.stderr)
    sys.exit(2)


def find_analyzer(explicit=None):
    """`explicit` if given, else the first sane_analyze found: Release, then Debug, then a Linux build."""
    if explicit:
        return pathlib.Path(explicit)
    for p in (RELEASE_ANALYZER, REPO / "build/vs/Debug/sane_analyze.exe", REPO / "build/tests/sane_analyze"):
        if p.exists():
            return p
    fail_setup(f"sane_analyze not found; build it ({ANALYZER_BUILD_HINT}) or pass --analyze")
