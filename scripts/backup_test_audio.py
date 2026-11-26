#!/usr/bin/env python3
"""Back up and restore SANE's test songs (local/test-audio/) and REAPER's settings as one zip.

The test songs are commercial audio, so they never go in the git repo. Keep the zip on a private
cloud drive instead, and re-create it after saving a baseline, editing a test project, adding a
song or changing REAPER's settings. The full rebuild sequence is .dev/docs/dev-env-restore.md.

  python scripts/backup_test_audio.py create [--out <zip>] [--reaper-dir <dir>]
      Zips local/test-audio/ (projects, baselines, references, stems), leaving out renders/
      (render_check.py regenerates them) and REAPER's peaks/ and Backups/. Also adds REAPER's
      settings: the top-level *.ini files of the REAPER folder, except the license file
      (reaper-reginfo2.ini). Default output: local/sane-test-audio-<date>.zip.

  python scripts/backup_test_audio.py restore <zip> [--dest <dir>] [--force]
                                                 [--reaper-dir <dir>] [--skip-reaper]
      Checks the zip's checksums, then unpacks the songs into <dest>/test-audio/ (default
      <dest>: local/), refusing to overwrite existing songs unless --force. Then copies the
      REAPER settings into the REAPER folder, keeping any file it replaces as
      <name>.before-restore. REAPER must be closed (it rewrites its settings when it exits).

The REAPER folder defaults to the folder of $SANE_REAPER (the reaper.exe the render checks use).
Without it or --reaper-dir, the REAPER part is skipped. Standard library only.
"""

import argparse
import datetime
import os
import pathlib
import subprocess
import sys
import zipfile

REPO = pathlib.Path(__file__).resolve().parent.parent
LOCAL = REPO / "local"
SONGS_ROOT = "test-audio"           # songs inside the zip, and under --dest
SETTINGS_ROOT = "reaper-settings"   # REAPER .ini files inside the zip
# Regenerated on demand: renders by render_check.py, peaks/ and Backups/ by REAPER.
SKIP_DIRS = {"renders", "peaks", "Backups", "__pycache__"}
# Never backed up: REAPER's license key.
SKIP_SETTINGS = {"reaper-reginfo2.ini"}


def human(n):
    for unit in ("B", "KB", "MB", "GB"):
        if n < 1024 or unit == "GB":
            return f"{n:.0f} {unit}" if unit == "B" else f"{n:.1f} {unit}"
        n /= 1024


def default_reaper_dir(explicit):
    if explicit:
        return pathlib.Path(explicit)
    exe = os.environ.get("SANE_REAPER")
    return pathlib.Path(exe).parent if exe else None


def reaper_running():
    """True if a reaper.exe process is running (Windows); False elsewhere or if it can't tell."""
    if os.name != "nt":
        return False
    try:
        out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq reaper.exe", "/NH"], capture_output=True, text=True, check=False).stdout
    except OSError:
        return False
    return "reaper.exe" in out.lower()


def settings_files(reaper_dir):
    return sorted(p for p in reaper_dir.glob("*.ini") if p.is_file() and p.name.lower() not in SKIP_SETTINGS)


def create(out, reaper_dir):
    source = LOCAL / SONGS_ROOT
    if not source.is_dir():
        sys.exit(f"error: {source} doesn't exist; nothing to back up")
    out = out or LOCAL / f"sane-test-audio-{datetime.date.today():%Y-%m-%d}.zip"
    out.parent.mkdir(parents=True, exist_ok=True)

    files = [p for p in sorted(source.rglob("*"))
             if p.is_file() and not (SKIP_DIRS & set(p.relative_to(source).parts))]
    if not files:
        sys.exit(f"error: no files under {source}")

    settings = []
    if reaper_dir is not None:
        if not (reaper_dir / "reaper.exe").exists() and not (reaper_dir / "reaper.ini").exists():
            sys.exit(f"error: {reaper_dir} doesn't look like a REAPER folder (no reaper.exe or reaper.ini)")
        settings = settings_files(reaper_dir)
        if reaper_running():
            print("warning: REAPER is running; it saves its settings when it exits, so these may not be the latest", file=sys.stderr)

    total = 0
    # Deflate at a low level: the audio barely compresses, so higher levels only cost time.
    with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=1) as zf:
        for p in files:
            zf.write(p, (pathlib.PurePosixPath(SONGS_ROOT) / p.relative_to(source).as_posix()).as_posix())
            total += p.stat().st_size
        for p in settings:
            zf.write(p, f"{SETTINGS_ROOT}/{p.name}")
            total += p.stat().st_size

    songs = sorted({p.relative_to(source).parts[0] for p in files})
    print(f"Wrote {out}")
    print(f"  {len(songs)} songs ({', '.join(songs)}), {len(files)} files")
    print("  left out: renders/ (render_check.py regenerates them), REAPER's peaks/ and Backups/")
    if reaper_dir is None:
        print("  REAPER settings: skipped (pass --reaper-dir or set SANE_REAPER)")
    else:
        print(f"  REAPER settings from {reaper_dir}: {', '.join(p.name for p in settings)}")
        print("    (license file reaper-reginfo2.ini left out)")
    print(f"  {human(total)} -> {human(out.stat().st_size)} zipped")
    print("Upload it to the 'SANE test audio' folder on your cloud drive.")


def restore(zip_path, dest, force, reaper_dir, skip_reaper):
    dest = (dest or LOCAL).resolve()
    try:
        zf = zipfile.ZipFile(zip_path)
    except (OSError, zipfile.BadZipFile) as e:
        sys.exit(f"error: can't open {zip_path}: {e}")

    with zf:
        bad = zf.testzip()  # reads every member and checks its CRC
        if bad is not None:
            sys.exit(f"error: {zip_path} is corrupt (first bad file: {bad}); download it again")

        names = [n for n in zf.namelist() if not n.endswith("/")]
        top = lambda n: pathlib.PurePosixPath(n).parts[0]
        song_names = [n for n in names if top(n) == SONGS_ROOT and len(pathlib.PurePosixPath(n).parts) > 2]
        setting_names = [n for n in names if top(n) == SETTINGS_ROOT and len(pathlib.PurePosixPath(n).parts) == 2]
        if not song_names or len(song_names) + len(setting_names) != len(names):
            sys.exit(f"error: {zip_path} isn't a SANE backup (expected {SONGS_ROOT}/ and optionally {SETTINGS_ROOT}/)")
        songs = sorted({pathlib.PurePosixPath(n).parts[1] for n in song_names})

        # Check everything before changing anything.
        existing = [s for s in songs if (dest / SONGS_ROOT / s).exists()]
        if existing and not force:
            sys.exit("error: these songs already exist in " + str(dest / SONGS_ROOT) + ": " + ", ".join(existing)
                     + "\n  pass --force to overwrite them (their renders/ folders are kept)")
        for n in song_names:
            if dest not in (dest / n).resolve().parents:
                sys.exit(f"error: unsafe path in zip: {n}")

        restore_settings = bool(setting_names) and not skip_reaper and reaper_dir is not None
        if restore_settings:
            reaper_dir = reaper_dir.resolve()
            if not reaper_dir.is_dir():
                sys.exit(f"error: REAPER folder {reaper_dir} doesn't exist; install REAPER first, or pass --skip-reaper")
            if reaper_running():
                sys.exit("error: REAPER is running. Close it first: it rewrites its settings when it exits,"
                         " which would undo the restore. (Or pass --skip-reaper to restore only the songs.)")

        zf.extractall(dest, members=song_names)
        print(f"Restored {len(songs)} songs into {dest / SONGS_ROOT}: {', '.join(songs)}")

        if restore_settings:
            restored, kept = [], []
            for n in setting_names:
                target = reaper_dir / pathlib.PurePosixPath(n).name
                if target.exists():
                    backup = target.with_name(target.name + ".before-restore")
                    backup.write_bytes(target.read_bytes())
                    kept.append(backup.name)
                target.write_bytes(zf.read(n))
                restored.append(target.name)
            print(f"Restored REAPER settings into {reaper_dir}: {', '.join(restored)}")
            if kept:
                print(f"  previous versions kept as: {', '.join(kept)}")
        elif setting_names:
            why = "--skip-reaper" if skip_reaper else "no REAPER folder (pass --reaper-dir or set SANE_REAPER)"
            print(f"REAPER settings in the zip were not restored: {why}")
        else:
            print("This zip has no REAPER settings (made before they were included).")

    print("Check the songs with render_check.py, e.g.:")
    for s in songs:
        rpp = next((dest / SONGS_ROOT / s).glob("*.rpp"), None)
        if rpp:
            print(f'  python scripts/render_check.py "{rpp}"')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    c = sub.add_parser("create", help="zip local/test-audio/ (without renders) and REAPER's settings")
    c.add_argument("--out", type=pathlib.Path, help="zip to write (default: local/sane-test-audio-<date>.zip)")
    c.add_argument("--reaper-dir", help="REAPER folder (default: the folder of $SANE_REAPER)")
    r = sub.add_parser("restore", help="unpack a backup zip")
    r.add_argument("zip", type=pathlib.Path)
    r.add_argument("--dest", type=pathlib.Path, help="folder to restore the songs into (default: local/)")
    r.add_argument("--force", action="store_true", help="overwrite existing song folders")
    r.add_argument("--reaper-dir", help="REAPER folder to restore settings into (default: the folder of $SANE_REAPER)")
    r.add_argument("--skip-reaper", action="store_true", help="restore only the songs")
    args = ap.parse_args()

    if args.command == "create":
        create(args.out, default_reaper_dir(args.reaper_dir))
    else:
        restore(args.zip, args.dest, args.force, default_reaper_dir(args.reaper_dir), args.skip_reaper)


if __name__ == "__main__":
    main()
