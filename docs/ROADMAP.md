# Migration roadmap

The C++ prototype already supports split, trim, move, join, fades, automatic
crossfades, independent audio and video lanes, undo/redo and MP4 export of
the full timeline or selection. See the [manual](MANUAL.md) for current behavior.

1. **Sources library and batch import — implemented.** The first source is
   placed automatically. Later sources stay in the library until placed via
   drag, double-click or the append button. Rows can be reordered and unused
   sources can be removed and restored through Undo. Covered by the
   [focused Sources smoke](DEVELOPMENT.md#checks).
2. **Save and open projects — implemented.** Save, Save As, Open, recent
   projects and save/discard/cancel prompts use a native C++ format with the
   `.splicelet` extension. Reopening preserves source identity, gaps, trim
   reserves, compound clips and their fades, and lane modes. The application
   directs users to Python when they open a Python project. See the [focused
   project smoke](DEVELOPMENT.md#checks).
   - **Persistent source index cache — implemented.** Imports and project
     opens reuse indexes for unchanged sources across sessions. A missing,
     invalid or incompatible entry is rebuilt. The project smoke compares
     cached indexes and exact source edges with fresh inspection.
3. **Editing commands — implemented.** Duplicate with D or Ctrl-drag, edit
   clip names in Properties, and add space at the start or end of the project.
   Extending either trim edge into a neighbor can create a crossfade.
4. **Timeline navigation and selection — implemented.** Zoom and fit, panning
   and scrolling during drags, Follow, active-lane boundary jumps, mouse seek
   snapping in linked and independent lanes, time entry, rectangle selection
   and selected length. See the [focused timeline
   navigation smoke](DEVELOPMENT.md#checks).
5. **Waveforms and thumbnails — implemented.** The timeline draws cached source
   waveform peaks and sparse keyframe thumbnails for the visible range. Vertical
   waveform zoom is saved in the project. Covered by the
   [focused timeline visuals smoke](DEVELOPMENT.md#checks).
6. **Export audio normalization — implemented.** Optional sample-peak gain
   measures the rendered export window after fades and overlaps. Stereo channels
   can use a shared gain or be normalized independently. Covered by the
   [focused export comparisons](DEVELOPMENT.md#checks).
7. **Playback controls and full screen — implemented.** The stereo peak meter
   follows the playback device. Mute retains the listening level, and the
   project saves volume from 0% to 200%. F11 or double-clicking the preview
   enters or exits full screen. The transport uses the reference icons and frame
   counter. Paused seeks prepare Play, live seeks let audio resume independently
   of video, and audio reads ahead at cut and crossfade boundaries. Live splits
   and moves keep the playback clock.
   Help includes a scrollable shortcuts reference.
8. **Editor presentation and export flow — implemented.** The reference guides
   the side panel, timeline, transport, status, recent-project entries, About
   dialog and export scope descriptions and filenames. The C++ editor exposes
   Split from the Edit menu, the scissors button and the S shortcut.
9. **Standalone C++ build and portable folder — implemented.** The
   [setup script](DEVELOPMENT.md#local-requirements) provisions the native SDK
   in the C++ workspace from a Windows x64 Conda lock. The
   [packaging script](DEVELOPMENT.md#portable-packaging) creates a portable
   folder with its runtime dependencies for local use.

The C++ port uses a light theme. Python project file compatibility is outside
the scope of the port. The C++ menu stays visible in the editor window.

The Properties fade controls apply to the entire joined clip by design.
