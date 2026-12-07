# C++ prototype development

## Project conventions

- Keep code, comments, UI and documentation in English.
- Use the accepted C++ implementation and project documentation as the working
  specification for features, shortcuts, and window and panel organization.
  Follow the requested behavior when implementing changes.
- Read the relevant sections of [Architecture](docs/ARCHITECTURE.md) before
  changing component boundaries or media timing.
- Use the project-local Conda SDK and the existing Visual Studio tools.
  Do not install globally or modify base Conda. Downloads require verification
  against official SHA-256 hashes. For conda-forge packages, Conda's own check
  against the expected SHA-256 in the project lock satisfies this requirement
  without a separate checksum pass.
- Keep generated files, logs, fixtures and builds under artifacts/.
  Preserve original media.
- Keep executables, DLLs and environments out of Git and public downloads.
  Standalone distribution and licensing review require a separate request.

## Architecture and correctness

- Keep the media core independent of Qt/QML. Use actual PTS/time bases and
  audio sample anchors; never derive exact cuts or frame counts from
  duration * fps.
- Preserve worker cancellation, stale-job protection and bounded decoded queues.
- Editing/export must preserve the accepted C++ ranges, gap semantics,
  offline resampler lifecycle and encoding settings. Further changes to
  accepted audio/video processing require agreement with the user before
  implementation.
- Use the C++ project's `VERSION` file as the application version source.
  Update it only for an explicitly requested C++ release. Keep prototype
  build identity separate.
- Keep the [roadmap](docs/ROADMAP.md) up to date in the same task when features
  are implemented, verified, or reprioritized.

## Development and verification

- Keep investigation, implementation and verification proportional to the
  requested change. Read relevant files only; avoid unrelated investigations
  and refactoring.
- Use scripts/build.ps1 when a build is needed.
- After changes that require a build, rebuild the standard executable used by
  `Launch Splicelet Cpp.cmd` without waiting for a separate request. If the running
  application locks that executable, notify the user immediately and say that
  the standard launcher still opens the previous build. Ask the user to close
  the application so the standard build can be retried. A separate verification
  build does not update the standard launcher.
- For documentation-only changes, review the text, links and commands.
  A build or functional test is unnecessary.
- For visual QML changes, build as needed and inspect the affected layout.
  For changes to menus, shortcuts, focus or dragging, run a focused smoke test when needed.
  Keep media-processing and baseline comparison tests focused on changes that
  can affect their results.
- Run focused tests for changes to logic, timing, media processing or export.
  Select the relevant existing test scripts or native self-test, using the
  project's runtime setup. Preserve the existing correctness requirements.
- Run the full regression suite (scripts/run-tests.ps1)
  only when explicitly requested by the user.
  If focused tests cannot adequately cover a significant
  regression risk, recommend running the full suite
  rather than executing it automatically. Use targeted comparisons with the
  C++ baseline when needed to verify processing behavior or release
  compatibility. See [Development](docs/DEVELOPMENT.md) for test commands and
  coverage.
- Distinguish numerical PCM checks from physical-device listening.
- Keep command output concise. Inspect detailed logs only when diagnosing
  a relevant failure. Collect detailed verification evidence under
  artifacts/ only for significant changes when needed, or when requested.
- Update documentation in the same task when the change affects documented
  behavior, architecture, build procedures or usage.
- Report briefly what was verified and any relevant verification not performed.
  Do not expand the task to fix unrelated failures without user approval.
