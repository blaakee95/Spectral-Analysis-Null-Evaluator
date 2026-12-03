# Release checklist

What has to be settled before the **first build leaves the VM** (a GitHub release, a zip for a friend, anything someone could save a project with). Some of these can never change once a public build exists, because hosts store them in saved projects.

## Blockers: permanent once released

**IDs and names settled on 2026-11-28** (the name SANE is final; the vendor is the sole author, blaakee95). Never change them now.

### Plugin and manufacturer IDs (`config.h`)

☑ **Final:** `PLUG_UNIQUE_ID 'Sane'` and `PLUG_MFR_ID 'BE95'`.

- Hosts identify the plugin by them. The VST3 class ID is built from them: `cid = F2AEE70D00DE4F4E4245393553616E65`, whose first 8 bytes are iPlug2's fixed prefix and whose last 8 are `BE95` and `Sane` in ASCII. AU and AAX use the codes directly. (Development builds before 2026-11-28 used the placeholder `'Snfx'`, class ID `…536E667853616E65`; only local test projects ever saved it.)
- If they change after a release, every host treats the new build as a different plugin. Saved projects lose SANE and its settings.
- Each is 4 ASCII characters. Apple reserves all-lowercase manufacturer codes, so the manufacturer code needs at least one uppercase letter. The plugin code only has to be unique within that manufacturer.
- `AAX_TYPE_IDS` (`'SAN1', 'SAN2'`) are placeholders too, and matter only if an AAX build ever ships.

### Vendor and bundle names (`config.h`)

☑ **Final:** `PLUG_MFR "blaakee95"` (hosts show "SANE (blaakee95)"), `BUNDLE_MFR "blaakee95"` and `BUNDLE_DOMAIN "io.github"`, giving macOS bundle IDs like `io.github.blaakee95.vst3.SANE`: a domain the author controls through the GitHub account. Changing them later moves SANE in plugin browsers and, on macOS, makes it a different bundle. The copyright holder (`LICENSE`, `PLUG_COPYRIGHT_STR`, `resources/main.rc`, the `Info.plist` templates) is Blake Edens, the author's name; the vendor name stays blaakee95.

### Audio Unit codes (`resources/SANE-AU-Info.plist.in`)

The macOS Audio Unit is `aufx` / `Sane` / `BE95` (type, subtype, manufacturer), the same codes as `PLUG_UNIQUE_ID` and `PLUG_MFR_ID`, with bundle ID `io.github.blaakee95.audiounit.SANE`. Logic stores them in saved projects, so they're permanent from the first Mac build a tester gets. The plist's version comes from `project(SANE VERSION …)`.

### Parameter IDs (`source/SANE.h`, `EParams`)

iPlug2 uses each parameter's index as its VST3 parameter ID (`kParamDeltaMode` is ID 0, `kParamView` is ID 1, `kParamStereo` is ID 2), and saved state and automation refer to those IDs. After a release, **only append** parameters. Never reorder, remove or change the meaning of one.

### Saved state (`PLUG_DOES_STATE_CHUNKS 0`)

☑ **Decided (2026-11-29): 0.1 saves parameter values only, no chunk.** Nothing else is worth keeping across sessions: snapshots are deliberately memory-only. If a later version needs more state, turn on chunks and write the parameters first (iPlug2's `SerializeParams`, which is all an old project contains), then a block that starts with a version number. A new build then reads an old project as parameters with no block, and every later format change bumps the version.

## Before every release

Every build that leaves the VM, beta builds included.

- [ ] The version is new: bump the patch in `PLUG_VERSION_HEX` / `PLUG_VERSION_STR` (`config.h`), `project(SANE VERSION …)` (`CMakeLists.txt`) and the four version fields in `resources/main.rc` (what Windows shows in the file's properties) for every build that leaves the VM (0.1.0, 0.1.1, …). The editor shows it top right with `SANE_BUILD_LABEL` ("v0.1.0 beta"), so testers' screenshots say which build they ran. Set the label to `""` only for a final release.
- [ ] Unit tests pass, and the render checks (all three in `CLAUDE.md`) print `RESULT: PASS`. These run on the dev build, which has the test hooks they need.
- [ ] `python scripts/make_release.py` prints `RESULT: PASS`. It builds the `vs-ship` preset (Release, `SANE_TEST_HOOKS=OFF`, not deployed over the dev build, with debug symbols), checks that the versions in `config.h` and `resources/main.rc` match `CMakeLists.txt` and that the binary has no test hook, and writes `local/release/SANE-<version>-<label>-win64.zip` (the bundle without its `.pdb`, a read-me with install steps and the feedback line, the manual, `LICENSE` and `THIRD_PARTY_NOTICES.md`), and the debug symbols beside it as `SANE-<version>-<label>-win64.pdb`.
- [ ] `python scripts/plugin_check.py --plugin build/vs-ship/out/SANE.vst3` prints `RESULT: PASS`: the validators on the exact binary that ships.
- [ ] **Mac build:** pushing the `beta-v<version>` tag runs the *Mac build* workflow on GitHub Actions (unit tests on macOS, `make_release.py`, then Apple's `auval` on the Audio Unit). It must pass. Download both artifacts from the run: `SANE-<version>-<label>-mac` (for testers) and `…-mac-symbols` (keep). The Mac build is signed ad hoc, not notarized, so its read-me tells testers how to clear macOS's download block.
- [ ] `THIRD_PARTY_NOTICES.md` covers everything in the build, with the full licence texts. Recheck it whenever iPlug2 or the VST3 SDK is updated: iPlug2 compiles in small pieces under other licences (Destroy FX's AU utilities, for one).
- [ ] Keep `local/release/SANE-<version>-<label>-win64.pdb` (written beside the zip) outside the repo, with the zip: the debug symbols turn a tester's crash report into lines of code, and only match that exact build. Don't hand them out. Tag the commit with the version it ships: `git tag -a beta-v<version>` (`beta-v0.1.0`, `beta-v0.1.1`, …), matching `PLUG_VERSION_STR` and the label in the editor, then `git push origin beta-v<version>`.

## Before the first beta

Not permanent, but worth doing before testers depend on it:

- [x] Load the shipped build once on real hardware, not the VM: the VM draws the editor with Mesa's software OpenGL, so a hardware graphics driver has never run SANE. Check it at 100% and at 150% or more Windows display scaling. Done for 0.1.1: Ableton Live 12 on Windows 10, a 4K monitor at 150%.
- [x] Load it in at least one DAW besides REAPER and route a sidechain there. The render checks only drive REAPER; pluginval loads the plugin like a host but routes nothing. Done for 0.1.1 in Ableton Live 12 on Windows 10; every host tried is listed in [dev-environment.md](dev-environment.md), "Tested hosts": add a row for each new one.
- [x] Decide where users send reports: GitHub Issues, `make_release.py`'s default feedback line from 0.1.2. (The closed beta, 0.1.1, used a private address. Don't put one in a build again: release files and Actions artifacts are public.)
