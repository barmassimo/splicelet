# Changelog

## Unreleased

- **File > New project** (**Ctrl+N**) starts a blank project after prompting
  to save any unsaved changes.

- Sources shows placeholder rows for files being indexed or queued for import.
- A line shows where a dragged source will land in the library.

## 2.1.0 - 2026-12-18

### Added

- Loop the selected time range with **L** or the Loop button. The loop
  follows the selection and includes gaps between selected clips.

- Add green manual markers shared across copies of a video source. Use M
  or the clip menu to add them. Move, rename and delete them on the ruler
  with Undo, Redo and project persistence.
- Show embedded chapter markers on the timeline ruler with source and edited
  times on hover. Click a marker to seek to its exact timeline time.
  Existing source indexes rebuild once on next use.

### Changed

- Join two or more consecutive clips in one undoable operation while
  preserving internal transitions.
- Start a selection rectangle from the ruler, a gap or empty lane space.
  Hold Ctrl to toggle the clips it touches across both lanes.
- During playback, press Ctrl+Left repeatedly to step back through
  successive clip boundaries. Use Alt+wheel to zoom the audio waveform.
- Open the Sources panel by default and simplify the source controls
  and preview layout.
- Show export progress and results separately from editor messages.
  Ask before replacing an existing MP4 and check that the destination
  has not changed before publishing the rendered file.
- Simplify the Windows launch and portable build scripts. Compare
  regressions against a tagged C++ baseline.

### Fixed

- Keep video thumbnails anchored to their clips while scrolling.

## 2.0.0 - 2026-12-06

- Start independent C++ releases. The C++ project's `VERSION` file is the
  source of its application version. Regression comparisons use a tagged C++
  release baseline.

- Provision the native SDK in the C++ checkout from a conda-forge lock with
  SHA-256 hashes. Use the local SDK to build and launch the app and assemble
  the portable Windows x64 folder with its Qt and FFmpeg runtimes. C++ test
  processes use the same local SDK.

### Added

- Separate C++/Qt Quick application for single-source video/audio preview, timeline
  navigation, frame stepping, playback and import cancellation.
- Direct FFmpeg-library indexing/decoding, bounded workers and an audio-device clock.
- Local Visual Studio build/launch scripts and synthetic decoder comparisons
  against the Python implementation during migration.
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
- Full/selection-window MP4 export using FFmpeg, with frozen
  snapshots, cancellation, source protection and destination-race safeguards.
- Differential montage, PCM and decoded-export checks used during migration
  to verify parity with the Python implementation.
- Sources library with ordered batch import, repeatable placement via drag or
  append, independent row ordering, and undoable removal of unused sources.
- Background source waveforms and keyframe thumbnails with a persistent preview
  cache and per-project waveform zoom.
- Optional sample-peak audio normalization in MP4 export, with a shared stereo
  gain or independent channel gains.
- Stereo playback peak meter, mute with volume recall, and per-project listening
  volume up to 200%.
- Full-screen preview with F11 and double-click, and a Help shortcuts dialog.
- Panel, timeline and transport layout, including an indexed
  frame counter, filename-only recent-project entries and scope-specific export
  filenames. Split is available from the Edit menu, the scissors button and S.

### Fixed

- Source seeks truncate the conversion from decimal seconds to stream PTS,
  avoiding an unintended skipped AAC packet after a split near a block boundary.
- Frame-step keys prefer the typed symbol on keyboard layouts where shifted
  `>` reports the same physical key as `<`. Five-second jumps choose the
  nearest indexed position.
- Ruler seeks and clip double-clicks also snap to nearby boundaries while
  audio and video are linked. Alt bypasses snapping.
