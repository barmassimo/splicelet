# Changelog

## Unreleased

### Added

- Separate C++/Qt Quick prototype for single-source video/audio preview, timeline
  navigation, frame stepping, playback and import cancellation.
- Direct FFmpeg-library indexing/decoding, bounded workers and an audio-device clock.
- Local Visual Studio build/launch scripts and synthetic Python/native comparisons.
- Linked single-source splitting, clip selection, deletion with gaps, explicit
  gap removal and atomic Undo/Redo, with montage preview and unsaved-change prompts.
- Linked clip trimming and extension on indexed source edges, with drag feedback
  and Undo/Redo. Extending either edge into a neighbor creates a crossfade.
- Linked clips from multiple local sources, drag placement and automatic linear
  audio/video crossfades in preview and MP4 export.
- Join touching or overlapping clips as one timeline item, preserving internal
  transitions and allowing clip-wide fades and external crossfades.
- Clip Properties panel with separate audio and video fade-in and fade-out controls.
- Unlink audio for independent clip editing, lane crossfades and gap closure,
  with mixed-lane selection and separate preview/export mappings.
- Full/selection-window MP4 export using the reference FFmpeg pipeline, frozen
  snapshots, cancellation, source protection and destination-race safeguards.
- Differential montage, PCM and decoded-export checks against Python.
- Sources library with ordered batch import, repeatable placement via drag or
  append, independent row ordering, and undoable removal of unused sources.
- Background source waveforms and keyframe thumbnails with a persistent preview
  cache and per-project waveform zoom.
- Optional sample-peak audio normalization in MP4 export, with a shared stereo
  gain or independent channel gains.

### Fixed

- Source seeks reproduce Python's decimal-to-PTS truncation at AAC block edges,
  avoiding an unintended skipped packet after a cut.

No application version increment or published C++ release has been created.
