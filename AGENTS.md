# C++ prototype development

- Keep code, comments, UI and documentation in English.
- Use the Python application as the starting specification for features,
  shortcuts and window/panel organization. Visual styling may differ. Notify
  the user before implementing a functional, shortcut or organizational
  difference from the Python reference.
- Read docs/ARCHITECTURE.md before changing component boundaries or media timing.
- Use the existing reference checkout's dependencies and Visual Studio tools.
  Do not install globally or modify base Conda. Downloads require official SHA-256 verification.
- Keep generated files, logs, fixtures and builds under artifacts/. Preserve original media.
- Keep the media core independent of Qt/QML. Use actual PTS/time bases and audio
  sample anchors; never derive exact cuts or frame counts from duration * fps.
- Preserve worker cancellation, stale-job protection and bounded decoded queues.
- Editing/export must preserve the Python reference's ranges, gap semantics,
  offline resampler lifecycle and encoding settings. Further changes to accepted
  audio/video processing require agreement with the user before implementation.
- Update affected docs in the same task. Keep detailed evidence under artifacts/.
- Use scripts/build.ps1 and scripts/run-tests.ps1. Inspect QML visually and
  distinguish numerical PCM checks from physical-device listening.
- Derive the application version from the reference version source. Never bump it
  without an explicit release request. Keep prototype build identity separate.
- Keep executables, DLLs and environments out of Git and public downloads.
  Standalone distribution and licensing review require a separate request.
