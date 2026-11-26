# Splicelet C++ prototype

A Windows prototype of Splicelet using C++20 and Qt Quick/QML. Import one local
source, split clips, delete selections, close gaps, undo/redo and export MP4.
Video and audio stay linked. The Python editor remains the reference application;
trimming, multiple sources, projects and effects are not implemented here.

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
