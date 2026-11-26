# Changelog

## Unreleased

### Added

- Separate C++/Qt Quick prototype for single-source video/audio preview, timeline
  navigation, frame stepping, playback, import cancellation and light/dark appearance.
- Direct FFmpeg-library indexing/decoding, bounded workers and an audio-device clock.
- Local Visual Studio build/launch scripts and synthetic Python/native comparisons.
- Linked single-source splitting, clip selection, deletion with gaps, explicit
  gap removal and atomic Undo/Redo, with montage preview and unsaved-change prompts.
- Full/selection-window MP4 export using the reference FFmpeg pipeline, frozen
  snapshots, cancellation, source protection and destination-race safeguards.
- Differential montage, PCM and decoded-export checks against Python.

### Fixed

- Source seeks reproduce Python's decimal-to-PTS truncation at AAC block edges,
  avoiding an unintended skipped packet after a cut.

No application version increment or published C++ release has been created.
