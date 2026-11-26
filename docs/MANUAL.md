# Editing prototype

Import one local video/audio file with **Ctrl+I**, **Import media**, or a file
drop. A new successful import replaces the preview source. Indexing is
cancellable; failed or cancelled imports retain the previous source.

| Action | Control |
|---|---|
| Play/pause | Space or Play/Pause |
| Previous/next frame; pause | `<` / `>` or transport arrow buttons |
| Seek five seconds backward/forward | Left / Right |
| Start/end of source | Home/End or the beginning button |
| Seek | Click or drag on the ruler |
| Listening volume | Volume slider, 0–100% |
| Appearance | Light/Dark button |
| Build version | About |

Paused video seeks choose the source frame covering the requested time. Audio-only
frame steps follow decoded block anchors. Audio plays as stereo at 48 kHz when a compatible output
device is available. `-Muted` disables device output and uses a wall clock. Pause
and seek restart decoding; changing the source never writes to the original file.

## Selection and editing

Audio and video stay linked. Click either lane's clip to select without moving
the playhead; Ctrl+click toggles clips and Shift+click selects a range.
Ctrl+Shift+click adds a range. Click or drag the ruler to seek.

- **C**, or **Edit > Split**, divides before the current source frame/block.
  It becomes the first of the right clip, which is selected. Boundaries and
  empty gaps cannot be split.
- **Delete** removes selected clips and leaves their time empty. Other clips
  remain in place. Removing the last clip clears the timeline duration.
- Hover a gap and click **×** to remove it explicitly. Later clips move left
  and the timeline shortens.
- **Ctrl+Z** undoes an edit; **Ctrl+Shift+Z** or **Ctrl+Y** redoes it.

Editing retains the current playback/paused state when clips remain. Changes
are session-only: importing another source or closing prompts before discarding
edits. Undo back to the initial montage clears the unsaved marker. Export does
not save an editable project.

## Export

**File > Export video…**, or **Ctrl+E**, opens scope options and a native save
dialog. **All** is the default every time. **Selected** uses the outer bounds of
selected clips, including gaps and any intervening clips. At least one clip is
required. The suggested name is `<source>_exported.mp4`.

Export produces a new MP4 using H.264 CRF 18 / veryfast / yuv420p and, when audio
is present, stereo 48 kHz AAC at 320 kbit/s. Missing video becomes black; gaps
contain black/silence. Existing destinations and source aliases are rejected.
The output folder must have room for temporary float PCM and the rendered MP4.

Progress and **Cancel export** appear below the timeline. Later edits do not
affect an export already started. Closing during export asks for confirmation
and cancels the worker. Cancelling either export dialog creates no export.

## Limits

There is no trimming, moving, joining, duplication, independent lanes, multiple
sources, waveform/thumbnail generation, effects, normalization or project
loading/saving yet. Theme and volume reset on restart. Use the existing launcher;
a standalone portable distribution is not part of this tranche.

Use Windows audio settings to select the output device before importing. If an
audio device fails, playback stops with a status message; reimport to reconnect.
Slow media decoding can still cause stutter. The GUI uses Windows Segoe UI and
Consolas; no font files are bundled.
