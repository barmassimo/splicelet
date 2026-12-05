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
   - **Persistent source index cache — pending.** Save media indexes across
     sessions and reuse them when opening projects with unchanged sources.
     Rebuild indexes when a cache entry is missing, invalid or incompatible.
     Verify that cached and freshly built indexes produce the same timing.
3. **Editing commands.** Add duplicate via D and Ctrl-drag, clip names, and
   explicit space at the beginning and end of the project.
4. **Timeline navigation and selection.** Add zoom and fit, panning and
   scrolling during drags, Follow, boundary jumps, a time field, rectangle
   selection and selected duration.
5. **Waveforms and thumbnails.** Start with source waveforms, then add sparse
   thumbnails. Generate previews in the background with a cache and render
   them for the visible timeline range. Preserve vertical waveform zoom.
6. **Export audio normalization.** Measure sample peaks after fades and
   overlaps and apply optional gain with a shared or per-channel target.
   This item can move earlier if export audio becomes a priority.
7. **Playback controls and preferences.** Add the stereo peak meter, mute with
   volume recall, listening gain up to 200%, fullscreen and theme persistence.

Two editing differences need agreement before changing accepted behavior.
Python can create a crossfade by trimming into a neighbor, while the C++ trim
stops at the adjacent clip. In Python, the Properties controls edit the outer
component fades of a joined clip. In C++, they span the entire joined clip.
