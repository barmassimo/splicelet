# Splicelet

A Windows video editor using C++20 and Qt Quick/QML. Import local
media into the Sources library, place sources on the timeline, split, trim and
move clips, and overlap two clips for an automatic audio
and video crossfade. Join clips and apply fades over the whole result. Export
MP4 from linked or independently edited audio and video lanes.

![Splicelet editor showing the Sources panel, video preview, and timeline](docs/splicelet-screenshot.png)

## Build and launch

Requires Visual Studio Community 2026 with x64 C++ and CMake tools. The one-time
[SDK setup](docs/DEVELOPMENT.md#local-requirements) uses an existing Conda
installation to create the project-local Qt/FFmpeg environment. Setup, build,
launch and portable packaging work with the C++ checkout alone.

Double-click [Build Splicelet.cmd](Build%20Splicelet.cmd) to build the
local executable, then double-click `Launch Splicelet.cmd` to open it. Close
Splicelet before rebuilding.

From this directory in PowerShell:

```powershell
powershell -NoProfile -File scripts/prepare-sdk.ps1
powershell -NoProfile -File scripts/build.ps1
& '.\Launch Splicelet.cmd'
```

Use **Ctrl+I** or drop a local media file into the workspace. Preview calls
FFmpeg libraries directly. Export runs FFmpeg to encode H.264 video and AAC
audio when present.

## Portable Windows build

Double-click [Build Splicelet Portable.cmd](Build%20Splicelet%20Portable.cmd).

Open `splicelet.exe` in `artifacts/portable/Splicelet-win-x64/` to start the
editor directly.
Each successful build replaces that folder. Close the portable app before
rebuilding. The folder includes Qt, FFmpeg and the x64 Visual C++ runtime DLLs.
See [portable packaging](docs/DEVELOPMENT.md#portable-packaging).

- [User interactions](docs/MANUAL.md)
- [Architecture](docs/ARCHITECTURE.md)
- [Build, checks and limitations](docs/DEVELOPMENT.md)
- [Pending changes](docs/CHANGELOG.md)

This project uses the original Splicelet license, [GPL-3.0-or-later](LICENSE).
Generated binaries and dependencies are for local development and are not published.
