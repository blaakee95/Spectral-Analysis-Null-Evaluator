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

☑ **Final:** `PLUG_MFR "blaakee95"` (hosts show "SANE (blaakee95)"), `BUNDLE_MFR "blaakee95"` and `BUNDLE_DOMAIN "io.github"`, giving macOS bundle IDs like `io.github.blaakee95.vst3.SANE`: a domain the author controls through the GitHub account. Changing them later moves SANE in plugin browsers and, on macOS, makes it a different bundle. The copyright holder (`LICENSE`, `PLUG_COPYRIGHT_STR`, `resources/main.rc`) is blaakee95 too.

### Parameter IDs (`source/SANE.h`, `EParams`)

iPlug2 uses each parameter's index as its VST3 parameter ID (`kParamDeltaMode` is ID 0, `kParamView` is ID 1, `kParamStereo` is ID 2), and saved state and automation refer to those IDs. After a release, **only append** parameters. Never reorder, remove or change the meaning of one.

### Saved state (`PLUG_DOES_STATE_CHUNKS 0`)

State is currently the parameter values only. If SANE later saves more (a chunk), the chunk needs a version number from the start, so newer builds can read older projects. Decide before the first release whether 0.1 needs chunks.

## Before every release

- [ ] `PLUG_VERSION_HEX` / `PLUG_VERSION_STR` in `config.h` match `project(SANE VERSION …)` in `CMakeLists.txt`.
- [ ] Release build **without the test hooks**: configure with `-DSANE_TEST_HOOKS=OFF` (the dev default is ON, which compiles in the `SANE_TAP_DUMP` file writer), then `cmake --build --preset vs-release --target SANE-vst3`.
- [ ] Unit tests pass.
- [ ] `python scripts/plugin_check.py` prints `RESULT: PASS` (pluginval at strictness 10 plus Steinberg's VST3 validator).
- [ ] Both render checks print `RESULT: PASS` (see `CLAUDE.md`).
- [ ] `THIRD_PARTY_NOTICES.md` covers everything in the build.
