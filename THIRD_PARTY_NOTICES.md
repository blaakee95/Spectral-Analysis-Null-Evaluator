# Third-party notices

SANE's own code is MIT-licensed (see `LICENSE`). Built plugins also contain the following third-party code, each under its own permissive licence. Include this file (or equivalent notices) when distributing binaries.

| Component | Where it comes from | Licence |
|---|---|---|
| iPlug2 | `external/iPlug2` (git submodule) | zlib-style (WDL licence), see `external/iPlug2/LICENSE.txt` |
| WDL (Cockos) | bundled in iPlug2 | zlib-style |
| NanoVG, NanoSVG, STB, glad | bundled in iPlug2 (`Dependencies/IGraphics`) | zlib / MIT / public domain, see each folder |
| Steinberg VST3 SDK (v3.8.1) | downloaded by iPlug2's `download-vst3-sdk.sh` | MIT (VSTGUI: BSD-style; not used by SANE) |
| Roboto font | `resources/fonts/Roboto-Regular.ttf` (copied from iPlug2 examples) | Apache License 2.0 |
| Catch2 (tests only, not in the plugin) | fetched by CMake | Boost Software License 1.0 |

"VST" is a trademark of Steinberg Media Technologies GmbH. The trademark is not covered by the SDK's MIT licence; follow Steinberg's usage guidelines if you use the VST name or logo.
