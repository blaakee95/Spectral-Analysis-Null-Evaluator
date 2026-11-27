# Release checklist

What has to be settled before the **first build leaves the VM** (a GitHub release, a zip for a friend, anything someone could save a project with). Some of these can never change once a public build exists, because hosts store them in saved projects.

## Blockers: permanent once released

**Deferred (2026-11-26) until the product name is final.** The name "SANE" isn't settled, and the IDs, codes and bundle names below are best chosen together with it (the plugin code and bundle name usually derive from the name). Leave the placeholders in place until then. Working preference so far: vendor name "SANE contributors". Open questions for that decision: the 4-character manufacturer and plugin codes, and the macOS bundle domain (a reverse domain the owner controls, such as `io.github.<account>`, rather than `com.SANEcontributors`, which nobody owns).

### Plugin and manufacturer IDs (`config.h`)

`PLUG_UNIQUE_ID 'Sane'` and `PLUG_MFR_ID 'Snfx'` are **placeholders**.

- Hosts identify the plugin by them. The VST3 class ID is built from them: the validator reports `cid = F2AEE70D00DE4F4E536E667853616E65`, whose last 8 bytes are `Snfx` and `Sane` in ASCII. AU and AAX use the codes directly.
- If they change after a release, every host treats the new build as a different plugin. Saved projects lose SANE and its settings.
- Each is 4 ASCII characters. Apple reserves all-lowercase manufacturer codes, so the manufacturer code needs at least one uppercase letter. The plugin code only has to be unique within that manufacturer.
- `AAX_TYPE_IDS` (`'SAN1', 'SAN2'`) are placeholders too, and matter only if an AAX build ever ships.

**To do:** choose the final codes, put them in `config.h`, and remove the PLACEHOLDER comment.

### Vendor and bundle names (`config.h`)

`PLUG_MFR "SANE contributors"`, `BUNDLE_MFR "SANEcontributors"` and `BUNDLE_DOMAIN "com"` give the macOS bundle ID (`com.SANEcontributors.…`) and the vendor name hosts sort by. Changing them later moves SANE in plugin browsers and, on macOS, makes it a different bundle. **To do:** confirm them.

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
