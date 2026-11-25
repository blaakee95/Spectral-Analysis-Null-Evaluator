# Development environment

SANE is developed in two places:

| Where | What happens there |
|---|---|
| **WSL (Linux)** | DSP code in `source/dsp/` and its unit tests. No framework, no GUI, fast to iterate. |
| **Windows Hyper-V VM** | Building, debugging and testing the VST3 plugin in a DAW. Isolated from your personal Windows install. |

Code moves between them through GitHub: write and test DSP in WSL, push, then pull in the VM to build and try the plugin.

## Why a VM

A VST3 is a native DLL loaded into the DAW's process with your user's full privileges, and dev builds are buggy by definition. Keeping the toolchain, the DAW and any AI agent working on the plugin inside a VM means:

- a crash or bad build can't touch your real DAW setup, projects or plugin folders;
- build scripts and downloaded SDKs run with access only to the VM;
- an AI coding agent (e.g. Claude Code) running in the VM can only reach the VM's files;
- a checkpoint restores a known-good state in seconds.

## One-time VM setup

Requires Windows 10/11 **Pro, Enterprise or Education** on the host (Hyper-V isn't available on Home).

1. **Enable Hyper-V** (admin PowerShell on the host, then reboot):
   `Enable-WindowsOptionalFeature -Online -FeatureName Microsoft-Hyper-V -All`
   WSL2 already uses the same hypervisor, so they run side by side.
2. **Get Windows 11**: the free 90-day *Windows 11 Enterprise evaluation* ISO from Microsoft's Evaluation Center, or a licensed ISO.
   The evaluation expires after 90 days, and restoring a checkpoint does not reset that clock. Before it runs out, rebuild the VM or activate it with a licence.
3. **Create the VM** in Hyper-V Manager → *New → Virtual Machine*:
   - Generation 2; 8 GB+ RAM (dynamic memory is fine); 100 GB+ disk.
   - Network: *Default Switch*.
   - After creating it, and before first boot, open *Settings*:
     - *Processor*: set **4+ virtual processors**. The wizard doesn't ask and defaults to 1.
     - *Security*: enable **Secure Boot** and the **Trusted Platform Module** (Windows 11 requires both).
4. **Install Windows**, using a **local account** in the VM, not your personal Microsoft account.
5. **Enhanced Session** (*View → Enhanced Session*) gives clipboard sharing and audio playback through the host. Audio latency is high; fine for correctness checks, not for critical listening.
6. **Install the toolchain** inside the VM:
   - Visual Studio 2022 Community with the **Desktop development with C++** workload (includes CMake). Free for individuals and open-source projects.
   - Git for Windows (includes Git Bash, needed for iPlug2's download scripts).
   - Optional: `winget install Ninja-build.Ninja`.
7. **Take a checkpoint** named e.g. `toolchain-clean`.
8. **Install REAPER as a portable install** (installer → *Portable install* → e.g. `C:\dev\reaper`). In *Preferences → Plug-ins → VST*, add the build output folder (see below) as a VST3 path. Take another checkpoint.

## Getting the code into the VM

Clone *inside* the VM, not through a shared folder (shared folders are slow and blur the isolation):

```bat
git clone --recurse-submodules https://github.com/blaakee95/Spectral-Analysis-Null-Effector.git C:\dev\SANE
```

If you cloned without `--recurse-submodules`, `external/iPlug2` will be empty and the build steps below will fail. Fetch it with:

```bat
cd C:\dev\SANE
git submodule update --init
```

The paths in this guide assume `C:\dev\SANE`. If you cloned somewhere else, change them to match.

The repo is private, so the VM needs GitHub credentials. Give it a **fine-grained personal access token scoped to this one repository** (Contents: read/write), not your main login. If the VM is ever compromised, only this repo is exposed, and you can revoke the token on its own.

## Building the plugin (in the VM)

```bash
# Once, from Git Bash: fetch the VST3 SDK (pinned to an MIT-licensed release)
cd /c/dev/SANE/external/iPlug2/Dependencies/IPlug
./download-vst3-sdk.sh v3.8.1_build_84
```

```bat
cd C:\dev\SANE
cmake --preset vs
cmake --build --preset vs-debug --target SANE-vst3 sane_tests
ctest --preset vs-debug
```

Build `sane_tests` along with the plugin. Without it, `ctest` reports "No tests were found". These commands work from any shell (Git Bash, PowerShell or cmd). You don't need a Developer Command Prompt, because the Visual Studio generator finds MSVC by itself.

Output: `build\vs\out\SANE.vst3`. iPlug2 also deploys a copy to `%LOCALAPPDATA%\Programs\Common\VST3` (per-user, no admin rights needed). To debug, open `build\vs\SANE.sln` in Visual Studio, set REAPER as the debug host (`-DIPLUG2_DEBUG_HOST=C:/dev/reaper/reaper.exe` at configure time), and press F5.

## REAPER settings for the VM

Hyper-V has no virtual sound card. The only output is **Remote Audio**, which Enhanced Session redirects to the host over RDP.

- **Audio device** (*Preferences → Audio → Device*): **WASAPI, Shared mode**, output *Remote Audio*. ASIO and exclusive mode don't work in the VM, and ASIO4ALL doesn't help.
  - Buffer **1024–2048 samples**. RDP audio is jittery, and small buffers cause dropouts that look like plugin bugs but aren't.
  - Match the sample rate to the device (usually 48 kHz) so REAPER isn't resampling.
  - For correctness work where you don't need to hear anything, choose **Dummy Audio** instead. It avoids RDP glitches completely, and rendering still works.
- **Anticipative FX** (*Preferences → Audio → Buffering*): turn it **off** while debugging. It runs FX ahead of time on worker threads, which makes breakpoints and timing logs confusing.
- **One plugin path only** (*Preferences → Plug-ins → VST*): add either `build\vs\out` or `%LOCALAPPDATA%\Programs\Common\VST3`, not both. With both, two copies of SANE appear and it's easy to load the old one.
- **Re-scan after each rebuild**: *Re-scan*, or *Clear cache/re-scan* if parameters or channel I/O changed. REAPER caches plugin info, and stale entries cause confusing behaviour.
- **Crash isolation**: on the SANE FX instance, right-click → *Run as → Dedicated process*, so a crash kills only the plugin host, not REAPER. Switch back to in-process when debugging with F5, or Visual Studio's breakpoints won't be hit.

### OpenGL for the plugin UI (Mesa)

Hyper-V's video adapter only provides Windows' software OpenGL 1.1 ("GDI Generic"), and SANE's UI needs OpenGL 2.0. Without a better driver, SANE runs but its window stays empty. To fix that for REAPER only, use Mesa's software OpenGL driver:

1. Download `mesa3d-<version>-release-msvc.7z` from [mesa-dist-win releases](https://github.com/pal1000/mesa-dist-win/releases). Windows 11's built-in `tar -xf` can extract it.
2. Copy `opengl32.dll`, `libgallium_wgl.dll` and `dxil.dll` from its `x64` folder into the REAPER folder, next to `reaper.exe`.

REAPER then gets OpenGL 4.6, rendered on the CPU. Nothing else on the system changes, and deleting the three DLLs undoes it. Don't put Mesa in `System32`: the empty-editor fallback is the behaviour real users without OpenGL 2.0 get, so keep it testable with other hosts.

Save the configured setup as a template project, then take a checkpoint (e.g. `reaper-configured`).

## Testing in REAPER

1. Put the stems on tracks routed to a folder/bus track; insert SANE first on the bus.
2. Put the reference mix on its own track. Set the SANE bus track to 4 channels, add a send from the reference track to that bus on channels 3/4 (SANE's sidechain), and turn off the reference track's master send.
3. **Keep monitoring volume low** while correction features are in development. SANE's output guard replaces NaN/Inf with silence and hard-clips at 0 dBFS, but a dev build can still produce unpleasant (if clipped) noise.

### Test audio

Keep test audio in the VM's clone of the repo, under `local/`. Git ignores that folder, and audio file types are ignored everywhere, so nothing there can be committed. Copy audio into the VM rather than reading it through a shared folder. Suggested layout, one folder per song or test case:

```
local/
  test-audio/
    <song-name>/
      reference/   mix.wav                    (sidechain, channels 3/4)
      stems/       drums.wav, bass.wav, ...    (routed to the SANE bus)
  sessions/        <song-name>.rpp            (REAPER projects with the routing set up)
  renders/         offline renders for null comparisons
```

A song's stems and reference should share a sample rate and length and start at the same sample. Any offset between them shows up as a residual (mostly at high frequencies) that looks like a separation error.

### Render, don't just listen

Live playback in the VM depends on RDP timing, so judge results from offline renders:

1. Render the SANE bus with *File → Render* (offline, full speed) to WAV.
2. To compare two builds, or a render against an expected result, put both on tracks, invert the polarity of one and sum them. The residual is the difference.

Renders don't depend on the VM's audio timing, so you can repeat them and compare across builds.

### Limits of the VM

CPU usage and latency in the VM are not representative of real hardware. Do performance tuning and critical listening with a release build on bare metal.

## Using Claude Code

- **In WSL:** fine for DSP and tests. Turn on its Bash sandbox (`/sandbox`) so commands are limited to the project folder; WSL can otherwise reach your Windows drives under `/mnt/`.
- **In the VM:** install it there for Windows-side work. Its reach is then limited to the VM.

## Checkpoint habits

- Before installing anything new (another DAW, SDK, driver): checkpoint.
- If the VM gets into a strange state: apply the last good checkpoint instead of debugging the environment.
