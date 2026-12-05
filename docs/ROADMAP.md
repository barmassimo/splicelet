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
   and scrolling during drags, Follow, active-lane boundary jumps, time entry,
   rectangle selection and selected length. See the [focused timeline
   navigation smoke](DEVELOPMENT.md#checks).
5. **Waveforms and thumbnails — implemented.** The timeline draws cached source
   waveform peaks and sparse keyframe thumbnails for the visible range. Vertical
   waveform zoom is saved in the project. Covered by the
   [focused timeline visuals smoke](DEVELOPMENT.md#checks).
6. **Export audio normalization.** Measure sample peaks after fades and
   overlaps and apply optional gain with a shared or per-channel target.
   This item can move earlier if export audio becomes a priority.
7. **Playback controls and fullscreen.** Add the stereo peak meter, mute with
   volume recall, listening gain up to 200%, and fullscreen.

The C++ port uses a light theme. Python project file compatibility is outside
the scope of the port.

One editing difference needs agreement before changing accepted behavior.
In Python, the Properties controls edit the outer component fades of a joined
clip. In C++, they span the entire joined clip.
