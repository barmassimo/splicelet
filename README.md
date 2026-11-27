# Splicelet C++ prototype

A Windows prototype of Splicelet using C++20 and Qt Quick/QML. Import local
media into the Sources library, place sources on the timeline, split, trim and
move clips, and overlap two clips for an automatic audio
and video crossfade. Join clips and apply fades over the whole result. Export
MP4 from linked or independently edited audio and video lanes. The Python
editor remains the reference application.

## Build and launch

Requires Visual Studio Community 2026 with x64 C++ and CMake tools, plus the
existing Splicelet project-local `.envs/video-tech` environment. By default,
the Python checkout is the sibling directory `../splicelet`.

From this directory in PowerShell:

```powershell
powershell -NoProfile -File scripts/build.ps1
& '.\Launch Splicelet Cpp.cmd'
```

Use **Ctrl+I** or drop a local media file into the workspace. No Python
interpreter is used by the application. Preview calls FFmpeg libraries directly;
export runs the existing FFmpeg executable with the reference encoding settings.
This development build still loads Qt/FFmpeg DLLs from the reference environment;
it is not a standalone portable distribution.

- [User interactions](docs/MANUAL.md)
- [Architecture](docs/ARCHITECTURE.md)
- [Build, checks and limitations](docs/DEVELOPMENT.md)
- [Pending changes](docs/CHANGELOG.md)

This project uses the original Splicelet license, [GPL-3.0-or-later](LICENSE).
Generated binaries and dependencies are for local development and are not published.
