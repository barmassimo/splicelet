# Splicelet user manual

The editor keeps **File**, **Edit**, **View** and **Help** visible above the
workspace. The left panel opens on **Sources**, with **Properties** beside it.
The preview has a light background and sits on the right, with the timeline,
playback controls and status below it. When space is tight, the editing and
listening controls wrap below the transport.

## Import and place sources

Use **Ctrl+I**, **File > Import sources…**, the **Sources > Import** button, or
drop local media onto the workspace. Import indexes files in selection or drop
order. Placeholder rows show the file names, with a progress bar for the
current file and **Queued** for the others. The first source is placed automatically; later sources enter the
library. A file drop imports the sources and opens **Sources**. It does not place
clips at the drop position. **Cancel import** stops the current file and clears
the remaining queue. Completed imports stay in the project. A failed file
leaves the timeline intact and the batch continues.

Drag a source row onto the timeline to place a clip. The insertion marker snaps
to nearby clip boundaries. Hold **Alt** to place without snapping. The **+**
button or double-click appends the source. You can place the same source more
than once. Placement adds a clip to both lanes in one Undo step, including in
Unlinked mode, and requires free space or a valid partial overlap on both lanes.

Drag a row to reorder the library independently of the timeline. Point at the
upper or lower half of a row to insert before or after it. The line shows
the final position. Use the row's trash button to remove an unused source from the
project. Any clip or retained trim range on either lane blocks removal.
Undo restores the source to the library. If the file is missing or changed,
Undo reports the problem and keeps the entry available to retry.

The first imported video sets the project canvas. Library reordering and
removal preserve it. Audio-only sources contribute black video, and video
without audio contributes silence.

## Projects

| Action | Control |
|---|---|
| Start a blank project | **File > New project** or **Ctrl+N** |
| Open project | **File > Open project…** or **Ctrl+O** |
| Reopen a recent project | **File > Open recent project**. Hover a filename for its full path. |
| Save project | **File > Save project** or **Ctrl+S** |
| Save under a new name | **File > Save project as…** or **Ctrl+Shift+S** |

The first save asks for a filename. Project files use the `.splicelet`
extension. Opening a project saved in an incompatible format from an earlier
version of Splicelet shows an error. You can also pass a compatible project path
to the launcher in place of a media path.

Projects reference local media by absolute path. Keep the sources at those
locations. If a source is missing or has changed, opening reports the problem
and keeps the current project available. Reopening restores the source order,
canvas, gaps, trim reserves, joined clips, names, fades, and lane modes. Playback
starts paused at the beginning, with a fresh selection and undo history.
Imports and project opens reuse cached indexes for unchanged sources. The
application rebuilds an index when its cache entry is unavailable or invalid.

When starting a new project, opening another project or closing with unsaved
edits, choose **Save**, **Discard**, or **Cancel**. Cancelling the save dialog
or a failed save keeps the current project open. Undo and Redo update the unsaved marker against the
last saved timeline and source library. Export produces a rendered MP4.

## Playback

| Action | Control |
|---|---|
| Play/pause | Space or the play/pause button |
| Loop selected clips | L or the Loop button to the right of Play |
| Previous/next frame; pause | `<` / `>` or transport arrow buttons |
| Seek five seconds backward/forward | Left / Right |
| Previous/next boundary on the active lane | Ctrl+Left / Ctrl+Right |
| Start/end of project | Home / End |
| Seek | Click or drag horizontally on the ruler, or double-click a clip body |
| Add a shared marker | M at the playhead, or right-click a video clip and choose **Add Marker** |
| Seek to a time | Enter seconds or `hh:mm:ss.mmm` in the time field |
| Listening volume | Volume slider, 0–200%, with 100% marked in red |
| Mute and restore listening volume | Speaker button |
| Preview full screen | **F11**, **View > Full screen**, or double-click preview. **Esc** exits. |
| Shortcut reference | **Help > Shortcuts…** |
| Build version | **Help > About…** |

Loop repeats the timeline from the earliest selected start to the latest
selected end, including any gaps between selected clips. If the playhead is
outside that range when you press Play, playback starts at the beginning of
the loop. Changing the selection updates the range. Clearing the selection
or opening a project turns Loop off.

Paused video seeks choose the source frame covering the requested time. Audio-only
frame steps follow decoded block anchors. The transport shows the displayed
frame or block as **Frame N / Total**. Left and Right jump five seconds to
the nearest indexed position and retain the playback state. While paused, the
editor prepares the preview for Play. A seek during Play moves the playhead
immediately and resumes audio as soon as samples from the destination arrive.
The picture updates as decoding catches up. During playback, the editor reads
ahead at cuts and crossfades. A split or move during playback takes effect in the audio as
soon as the device finishes the samples it has already queued.

During playback, repeated Ctrl+Left presses less than one second apart
step backward through successive boundaries. A longer pause, a manual seek
or a change of active lane starts the next jump from the current playhead.

Audio plays as stereo at 48 kHz when a compatible output device is available.
`-Muted` disables device output and uses a wall clock.
Full screen shows the preview and keeps the playback shortcuts available.

Ruler seeks and clip double-clicks snap to a clip boundary within 8 pixels,
with audio and video linked or independent. In independent mode, both lanes
provide snap targets. Hold **Alt** to bypass snapping. Keyboard and time-field
seeks follow their own navigation rules.

The L/R meter shows approximate stereo sample peaks from −60 to 0 dBFS after
timeline fades and overlaps, before listening gain. Peak markers hold briefly.
The meter dims at zero volume or while muted, and clears on pause or seek.
It requires an available audio device. Gain above 100% can distort loud material.
Projects save listening volume. Mute is a session setting. Neither changes export.

## Timeline view

| Action | Control |
|---|---|
| Zoom around the pointer | Ctrl+wheel |
| Zoom around the viewport center | Ctrl++ / Ctrl+-, Ctrl+=, or the zoom buttons below the timeline |
| Fit the selection, or the full project when nothing is selected | Z |
| Pan | Mouse wheel, Shift+wheel, two-finger scrolling, or the horizontal scrollbar |
| Enlarge waveform drawing, 1×–256× | Alt+wheel over the audio lane |
| Keep the playhead centered while zoomed | F or **View > Follow** |

Drag near a viewport edge to scroll while moving or trimming a clip, scrubbing,
or drawing a selection rectangle. Follow centers the playhead even near the
project edges and highlights it in orange. Home and End also center it when
zoomed. Manual panning and pressing the ruler or a clip turn Follow off.
Importing media or opening a project resets the timeline view.

Amber triangles on the ruler mark embedded chapters, including OBS markers.
Only chapter starts strictly inside the source video appear. Hover for the
title and time. If the clip has shifted, **Timeline** shows the edited time
and **Source** shows the original time. Markers follow the video when you
trim, move or copy it. Click a triangle to place the playhead at the exact
chapter time, even between frames. Clicking outside a playing loop pauses
playback at the marker. Dragging still works as elsewhere on the ruler.
Markers do not act as snap targets or affect export.

Green triangles are manual markers. Press **M** or choose **Edit > Add Marker**
at the playhead. In an overlap, select the intended video clip first.
Right-click a clip and choose **Add Marker** to use the pointer position.
Click a green triangle to seek, drag it within the clip to move it, or
double-click to rename it. Its right-click menu offers **Rename Marker**
and **Delete Marker**. Amber chapters stay fixed.

Each manual marker belongs to a point in the source video. Adding, renaming,
moving or deleting it updates every copy containing that point. Trimming
hides markers outside the visible range. Extending the clip reveals them
again. Marker edits support Undo and Redo and are saved in the project.
The source file and exported video are unchanged.

The audio lane shows combined stereo source peaks before fades and listening
volume. Waveform zoom changes only the drawing and is saved with the project.
Video thumbnails stay anchored to their clip as the timeline scrolls. They use
sparse keyframes and can repeat when zoomed in. Previews are generated in the
background and cached under `artifacts/visuals`.

## Selection and editing

Audio and video start linked, so timeline edits affect both lanes. Click either
lane's clip to select without moving the playhead; Ctrl+click toggles clips and Shift+click selects a range.
Ctrl+Shift+click adds a range. To select clips with a rectangle, drag from a
gap or from the space between or below the lanes. You can also drag down
from the ruler. The rectangle selects the clips it touches, including clips
on both lanes when unlinked. Hold **Ctrl** when starting the drag to toggle
the touched clips against the original selection.
**Selected length** shows the occupied time of the selection. It excludes gaps
and counts overlaps and linked pairs once.

- **S**, the scissors button, or **Edit > Split** divides before the current source frame/block.
  It becomes the first of the right clip, which is selected. Boundaries and
  empty gaps cannot be split.
- Drag either edge of a clip to trim or extend it. The outline
  shows the resulting interval before you release. Edges align to source frames
  or audio blocks and respect the project start and available source material.
  Hold **Alt** to bypass snapping to the playhead and nearby timeline edges.
- Drag the body of a clip to move it, or extend an edge into a neighboring clip.
  A partial overlap creates a linear crossfade on the edited lanes. Shorten
  either edge back to the overlap boundary to remove the crossfade.
  The highlighted intersection shows the transition. A clip cannot fully contain
  a neighboring clip or overlap two others at the same instant. A transition
  between joined clips can use up to eight simultaneous source ranges.
  Split is available outside transitions.
- **D** or **Edit > Duplicate** copies the selected clip, or the clip under the
  playhead when the selection is empty. It tries the space on the right first,
  then the left. The first or last clip can extend the corresponding project
  edge. Keep **Ctrl** held when releasing a clip drag to copy at the drop
  position. Ctrl+drag copies consecutive selections together with their gaps.
  The duplicates carry the original names, ranges and fades and become selected.
- Select two or more consecutive clips that touch or partially overlap, then
  press **J** or choose **Edit > Join**. The result is one selectable clip on
  the edited lane and its linked partner, when linked. Join groups the clips
  from left to right and can be undone in one step. Internal crossfades stay
  in the preview and export. You can join the result again, move it, trim its
  outside edges on their source grids, or split it outside transitions,
  including at a touching join. Trimming stops before the edge fragment would
  disappear or change an internal transition.
- With one clip selected, type a name in **Properties** and press Enter or leave
  the field to commit it. Names can have up to 120 characters. Clear the field
  to restore the automatic name. Splits and duplicates inherit the name and a
  join takes the name of its left clip. **Properties** also shows separate **Video** and **Audio**
  fade-in and fade-out controls for its available streams. After unlinking,
  Properties shows controls for the selected lane. The sliders cover
  0–4 seconds in 0.01-second steps. Type another duration up to the full clip
  length and press Enter or leave the field to apply it. Fades default to 0 s (off).
  On a joined clip, the fades span the whole result, including internal splits
  and crossfades. An overlap with another clip uses the entire visible overlap.
  Fade-in and fade-out on the same stream multiply where they overlap.
- **Delete** removes selected clips and leaves their time empty. Other clips
  remain in place. Removing the last clip clears the timeline duration.
- **Edit > Add space at start…** and **Add space at end…** add black video and
  silence to both lanes. Enter a positive duration in seconds using a decimal
  point. Adding space at the start keeps the playhead over the same material.
- Hover a gap and click its trash button to remove it explicitly. Later clips move left
  and the timeline shortens.
- **Ctrl+Z** undoes an edit; **Ctrl+Shift+Z** or **Ctrl+Y** redoes it.

Editing retains the current playback/paused state when clips remain.

## Independent lanes

Choose **Edit > Unlink audio** to separate both lanes across the project.
It requires imported audio and works with any selection. Undo restores the
linked lanes if you undo back through the unlink edit.

Click a clip to choose the active lane. **S** splits that lane; dragging a trim
edge or closing a gap changes only its lane. Gap closure cannot shorten material
on the other lane. Each lane gets its own crossfades. Moves and trims can snap
to edges on either lane. Ctrl+click can select clips across both lanes. Drag a
selected clip to move consecutive selections together with one offset, hold
Ctrl while dragging to duplicate them, or
press **Delete** to remove them. Join operates on a selection in one lane.
Source placement adds matching clips to both lanes.

## Export

**File > Export video…**, or **Ctrl+E**, opens scope options and a native save
dialog. **All** is the default every time. **Selected** uses the outer bounds of
selected clips across both lanes, including gaps and any intervening clips.
The export renders both lanes within that window. At least one clip is required
in either lane. The save dialog suggests `<source>_exported.mp4` for **All**
with one source, `<source>_export.mp4` for **All** with multiple sources, and
`<source>_clip-N.mp4` for **Selected**, using the first selected clip number
on the active lane where available.

**Normalize audio** is off by default. When enabled, **Level** defaults to
**−1 dBFS** and accepts finite values at or below 0 using a decimal point.
It measures sample peaks in the export window after fades and crossfades.
By default both stereo channels receive the same gain. **Normalize stereo channels
independently** can change the stereo balance. Silent channels stay silent.
The level targets PCM sample peaks before AAC encoding. Preview volume and
project data are unaffected.

Export produces a new MP4 using H.264 CRF 18 / veryfast / yuv420p and, when audio
is present, stereo 48 kHz AAC at 320 kbit/s. Missing video becomes black; gaps
contain black/silence. If the destination already exists, confirm the
replacement before exporting. Splicelet renders to a temporary file and
replaces the destination only after a successful render. Original source
files and their aliases are protected.
The output folder must have room for temporary float PCM, lossless video for
processed spans and the rendered MP4.

Export messages, the progress bar, percentage and **Cancel** button appear on
the right below the timeline. The export result replaces the progress
controls when the job ends. Later edits do not affect an export already
started. Closing during export asks for confirmation and cancels the worker.
Cancelling either export dialog creates no export.

## Running the portable build

Open `splicelet.exe` from the generated [portable folder](DEVELOPMENT.md#portable-packaging).
Keep the complete folder together when moving it. Preferences and caches use
the usual Windows locations. Bring the media files separately when moving a
project, and keep them at their saved paths.

## Limits

Use Windows audio settings to select the output device before importing. If an
audio device fails, playback stops with a status message; reimport to reconnect.
Slow media decoding can still cause stutter. The GUI uses Windows Segoe UI and
Consolas; no font files are bundled.
