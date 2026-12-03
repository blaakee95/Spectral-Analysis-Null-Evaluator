# Rebuilding the SANE dev environment

This is the **single, ordered procedure** for rebuilding SANE's development environment from a fresh Windows VM: toolchain, code, build, REAPER, the test songs and their checks. Follow the steps in order. Each step says **who** does it, the **command**, **what success looks like**, and when to **stop and ask** the user. The other docs are references for detail; see the [developer docs index](README.md).

**Who:**
- *User*: needs a GUI, an account, the cloud drive, a restart, or a judgement.
- *Agent*: a coding agent (or the user) can do it from a shell.

An agent should not guess at user steps: say what's needed and wait.

**Paths in this VM.** If yours differ, use yours throughout:

| What | Path |
|---|---|
| Repository | `C:\.DEV\repos\Spectral-Analysis-Null-Evaluator` |
| REAPER (portable install) | `C:\.DEV\REAPER` |
| Test songs (git-ignored) | `<repo>\local\test-audio\` |
| Backup zip | the "SANE test audio" folder on the user's cloud drive |

Commands are for **Git Bash**, run from the repository root unless a step says otherwise.

## Before you start

- **This file lives in the repository, which isn't on the VM until step 4.** Steps 1–3 are the user's anyway. Until the clone exists, read this file on GitHub (`.dev/docs/dev-env-restore.md`), or paste it to the agent.
- **A coding agent needs Git for Windows to run at all** (Claude Code uses its Git Bash). So Git is installed by the user in step 2, before the agent starts.
- **Agent shells don't keep state between commands.** Environment variables set with `export` are gone by the next command, and `setx` only affects processes started later. So the commands below pass paths explicitly (`--reaper-dir`, `--reaper`) instead of relying on `SANE_REAPER`. Likewise, programs installed during the session aren't on the agent's `PATH` until the agent is restarted (step 2 handles this).

---

## 1. VM — *User*
Create the Hyper-V VM as described in [dev-environment.md, "One-time VM setup"](dev-environment.md#one-time-vm-setup), steps 1–5 (Hyper-V, Windows 11, VM settings, local account, Enhanced Session). Take a checkpoint (e.g. `fresh-windows`).

**Done when:** you're signed in to the VM over Enhanced Session.

## 2. Toolchain — *User*, then *Agent*
**User:** make sure `winget` works: open a terminal and run `winget --version`. On a fresh evaluation image it may be missing until *App Installer* updates. If so, install or update **App Installer** from the Microsoft Store. Then install Git for Windows, and your coding agent if you use one:

```bat
winget install --id Git.Git --source winget --accept-source-agreements --accept-package-agreements
```

**Agent (or user):** install the rest. The agreement flags matter: without them, winget's first-run prompt fails in a non-interactive shell.

```bash
for id in Kitware.CMake Python.Python.3.12 GitHub.cli Ninja-build.Ninja; do
  winget install --id "$id" --source winget --accept-source-agreements --accept-package-agreements
done
winget install --id Microsoft.VisualStudio.2022.BuildTools --source winget --accept-source-agreements --accept-package-agreements \
  --override "--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

Visual Studio 2022 *Community* with **Desktop development with C++** works instead of the Build Tools. If an install needs elevation or shows a GUI, **stop and ask** the user to run it.

**Stop and ask: restart.** New programs aren't on `PATH` for shells that were already open, including every shell an agent starts. Ask the user to **restart the agent session** (or open a new terminal) before verifying.

**Verify** (each prints a version):

```bash
cmake --version     # 3.25 or newer (CMakePresets.json version 6 needs it)
git --version
python --version    # 3.12 or newer
gh --version
```

If `python` prints nothing or opens the Microsoft Store, Windows' app-execution alias is shadowing the real Python. Use `py -3.12` in place of `python` below, or ask the user to turn the alias off (*Settings → Apps → Advanced app settings → App execution aliases*, both "python" entries).

Then install numpy, used by `scripts/reference_check.py`:

```bash
python -m pip install --user numpy
```

**Done when:** all four print versions and `python -c "import numpy"` succeeds. Take a checkpoint (e.g. `toolchain-clean`).

## 3. GitHub access — *User*
Cloning is open to anyone, but pushing needs a sign-in. Create a **fine-grained personal access token scoped to this one repository** (Contents: read/write), not your main login. See [dev-environment.md, "Getting the code into the VM"](dev-environment.md#getting-the-code-into-the-vm) for why. Then in the VM:

```bash
gh auth login     # GitHub.com → HTTPS → "Authenticate Git with your GitHub credentials": Yes → Paste an authentication token
git config --global user.name  "<your name>"
git config --global user.email "<your email>"
```

Choose **HTTPS** and answer **Yes** to authenticating Git, or the clone in step 4 fails. Without the name and email, commits fail later.

**Verify:** `gh auth status` shows you logged in to github.com, and `git config user.name` prints your name.

## 4. Clone — *Agent*
```bash
mkdir -p /c/.DEV/repos && cd /c/.DEV/repos
gh repo clone blaakee95/Spectral-Analysis-Null-Evaluator -- --recurse-submodules
cd Spectral-Analysis-Null-Evaluator
```

**Done when:** `external/iPlug2/iPlug2.cmake` exists. If `external/iPlug2` is empty, run `git submodule update --init`. From here on, this file is also at `.dev/docs/dev-env-restore.md` in the clone.

## 5. VST3 SDK — *Agent*
```bash
(cd external/iPlug2/Dependencies/IPlug && ./download-vst3-sdk.sh v3.8.1_build_84)
```

**Done when:** `external/iPlug2/Dependencies/IPlug/VST3_SDK/pluginterfaces/` exists. The folder itself exists from the clone (it holds a placeholder README), so check for `pluginterfaces/`. Afterwards `git status` shows `external/iPlug2` as modified. That's expected: the SDK files are untracked inside the submodule.

## 6. Build and test — *Agent*
```bash
cmake --preset vs
cmake --build --preset vs-release --target SANE-vst3 sane_analyze
cmake --build --preset vs-debug --target sane_tests
./build/vs/tests/Debug/sane_tests.exe
```

- The **Release** plugin is the one used in REAPER. Debug and Release write to the same place, so a later Debug build of `SANE-vst3` replaces it (fine for debugging; rebuild Release afterwards, because Debug captures are slow).
- The build also copies the plugin to `$LOCALAPPDATA/Programs/Common/VST3`, which is where REAPER finds it.
- If the plugin build fails at the end with `MSB3073`, REAPER is running and has the plugin locked: **stop and ask** the user to close REAPER, then build again.

**Done when:** the test run prints `All tests passed`, and `ls "$LOCALAPPDATA/Programs/Common/VST3/SANE.vst3"` lists it.

## 7. REAPER — *User*
Download REAPER (64-bit Windows) from reaper.fm and run the installer. Choose **Portable install** into `C:\.DEV\REAPER`. On the last page, **untick "Run REAPER"**. If it does start, just close it: REAPER only has to be closed while step 9 restores its settings, and the restore script checks that.

**Done when:** `C:\.DEV\REAPER\reaper.exe` exists.

## 8. Mesa OpenGL — *Agent*
SANE's editor needs OpenGL 2.0, which the VM's display adapter lacks. Mesa's software driver, placed next to REAPER only, provides it. See [dev-environment.md, "OpenGL for the plugin UI (Mesa)"](dev-environment.md#opengl-for-the-plugin-ui-mesa) for why it must not go in System32.

```bash
mkdir -p local/mesa && cd local/mesa
gh release download 26.3.1 --repo pal1000/mesa-dist-win --pattern "mesa3d-*-release-msvc.7z" --skip-existing
/c/Windows/System32/tar.exe -xf mesa3d-*-release-msvc.7z   # Windows' tar reads .7z; Git Bash's own tar can't
cp x64/opengl32.dll x64/libgallium_wgl.dll x64/dxil.dll /c/.DEV/REAPER/
cd ../..
```

26.3.1 is the version tested here. A newer release should work too (drop the tag to take the latest).

**Done when:** those three DLLs are in `C:\.DEV\REAPER\`. `local/` is git-ignored, so the download stays out of the repo.

## 9. Restore the test songs and REAPER settings
**User:** download the latest `sane-test-audio-<date>.zip` from the "SANE test audio" folder on the cloud drive, and tell the agent where it is. *An agent can't reach the cloud drive: **stop and ask** for the path.*

**Agent:** with REAPER closed:

```bash
python scripts/backup_test_audio.py restore "<path to the zip>" --reaper-dir "C:/.DEV/REAPER"
```

`restore` checks the zip's checksums. It unpacks the songs into `local/test-audio/`, then copies REAPER's settings into `C:\.DEV\REAPER`, keeping any file it replaces as `<name>.before-restore`. The settings are every top-level `.ini` file REAPER had:
- `reaper.ini` (preferences, plugin paths, audio device);
- the plugin scan cache;
- window positions and a few small lists.

The REAPER license isn't included; the user re-enters it in REAPER if they have one.

**User (optional):** `setx SANE_REAPER "C:\.DEV\REAPER\reaper.exe"`, so terminals opened later find REAPER without `--reaper`.

**Done when:** it prints `Restored 2 songs` (or however many the backup has) and `Restored REAPER settings into C:\.DEV\REAPER`. If it says the zip is corrupt, ask the user to download it again. If it says REAPER is running, ask them to close it.

## 10. First REAPER launch — *User*
Once, before any headless render:

1. Start REAPER. Dismiss any first-run, update or evaluation dialogs (enter the license if you have one). The restored audio device is WASAPI *Remote Audio*. If REAPER complains about the audio device, you're probably not connected over Enhanced Session: either connect, or pick *Dummy Audio* in *Preferences → Audio → Device* (renders still work).
2. Check SANE is in the FX browser under VST3. If not: *Options → Preferences → Plug-ins → VST → Re-scan*.
3. Open `local\test-audio\hangar-18\Hangar 18.rpp`, open SANE on the "STEM SUM" track and press play. The editor should draw: a gray reference spectrum, a yellow stems line, and the tabs and capture bar.
4. Close REAPER, and don't save the project if asked.

The headless render checks start REAPER themselves, and would hang on a dialog an agent can't see. A blank editor means Mesa is missing (step 8).

**Done when:** the user confirms SANE loaded and its editor drew.

## 11. Render checks — *Agent*
```bash
python scripts/render_check.py "local/test-audio/love-come-down/Love Come Down.rpp" --reaper "C:/.DEV/REAPER/reaper.exe" --timeout 180
python scripts/render_check.py "local/test-audio/hangar-18/Hangar 18.rpp" --reaper "C:/.DEV/REAPER/reaper.exe" --timeout 180
python scripts/render_check.py "local/test-audio/hangar-18-48k/Hangar 18 48k.rpp" --reaper "C:/.DEV/REAPER/reaper.exe" --timeout 180
```

Each render takes 5–20 s, so a 180 s timeout per render is generous. The default of 900 s would make an agent wait 15 minutes to find out a dialog is open.

**Done when:** both print `IDENTICAL` for passthrough, `matches baseline`, and `RESULT: PASS`. What the figures mean: [dev-environment.md, "Test songs"](dev-environment.md#test-songs).

If something goes wrong:
- **Timed out:** REAPER is probably showing a dialog. Go back to step 10.
- **Pin map or routing error:** the restored project doesn't match what the script expects. **Stop and ask**; don't edit the project to make it pass.
- **Baseline differences:** the build or the audio differs from when the baseline was saved. **Stop and report** the differences; never re-save the baseline to make it pass.

## 12. Finished
The environment is rebuilt when:
- [ ] `sane_tests` prints `All tests passed` (step 6)
- [ ] The three Mesa DLLs are next to `reaper.exe` (step 8)
- [ ] The restore printed both the songs and REAPER's settings (step 9)
- [ ] SANE loads in REAPER and its editor draws (step 10)
- [ ] All three render checks print `RESULT: PASS` (step 11)

Take a checkpoint (e.g. `sane-dev-ready`).

---

## Keeping this runbook true
- **This is a living document.** When the setup changes (a new tool, path, build step, REAPER setting or test song), update the step here in the same commit, and update the reference doc too.
- **Re-create the backup** after saving a baseline, editing a test project, adding a song or changing REAPER's settings, then upload it:
  `python scripts/backup_test_audio.py create --reaper-dir "C:/.DEV/REAPER"`.
- **What the backup deliberately leaves out:** renders (regenerated), REAPER's peak caches and project backups (regenerated), the REAPER license (secret), the Mesa DLLs (step 8 downloads them), and the REAPER program itself (step 7).
- **Test it occasionally** by asking a fresh agent (no prior context) to walk this file read-only and report every step it would have to guess at. That's how the shell-state, PATH, winget and Python-alias pitfalls above were found.
