# Splicelet C++ prototype

A Windows prototype of Splicelet using C++20 and Qt Quick/QML. Import local
media into the Sources library, place sources on the timeline, split, trim and
move clips, and overlap two clips for an automatic audio
and video crossfade. Join clips and apply fades over the whole result. Export
MP4 from linked or independently edited audio and video lanes. The Python
editor remains the reference application.

## Build and launch

Requires Visual Studio Community 2026 with x64 C++ and CMake tools. The one-time
[SDK setup](docs/DEVELOPMENT.md#local-requirements) uses an existing Conda
installation to create the project-local Qt/FFmpeg environment. Setup, build,
launch and portable packaging work with the C++ checkout alone.

Double-click [Build Splicelet Cpp.cmd](Build%20Splicelet%20Cpp.cmd) to build the
local executable, then double-click `Launch Splicelet Cpp.cmd` to open it. Close
Splicelet before rebuilding.

From this directory in PowerShell:

```powershell
powershell -NoProfile -File scripts/prepare-sdk.ps1
powershell -NoProfile -File scripts/build.ps1
& '.\Launch Splicelet Cpp.cmd'
```

Use **Ctrl+I** or drop a local media file into the workspace. Preview calls
FFmpeg libraries directly. Export runs FFmpeg with the reference encoding settings.

## Portable Windows build

Double-click [Build Splicelet Portable.cmd](Build%20Splicelet%20Portable.cmd).

Copy the resulting folder from `artifacts/portable/` and open
`splicelet-cpp.exe` inside it. The folder includes Qt, FFmpeg and the x64
Visual C++ runtime DLLs. See [portable packaging](docs/DEVELOPMENT.md#portable-packaging).

- [User interactions](docs/MANUAL.md)
- [Architecture](docs/ARCHITECTURE.md)
- [Build, checks and limitations](docs/DEVELOPMENT.md)
- [Pending changes](docs/CHANGELOG.md)

This project uses the original Splicelet license, [GPL-3.0-or-later](LICENSE).
Generated binaries and dependencies are for local development and are not published.
