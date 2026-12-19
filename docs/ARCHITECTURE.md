# Architecture

Splicelet supports multi-source timelines, independent audio/video
editing and automatic crossfades. C++ owns the media backend. Qt Quick/QML
owns the window and navigation controls.

## Media core

`media` uses only the C++ standard library and linked FFmpeg libraries:
libavformat, libavcodec, libavutil, libswscale and libswresample. Preview calls
these libraries directly. Export launches `ffmpeg.exe` as a separate process.
Source inputs are existing local regular files, opened read-only with FFmpeg's
file protocol.

Indexing demuxes the source once, decoding the first video and audio streams.
Increasing video PTS and rational stream time bases define frame positions and
counts. The final interval uses the reported container end if it falls after
the last frame PTS, otherwise it uses decoded timing information.

Audio indexes associate source PTS with decoded sample positions. The indexer
aligns a block to the expected sample cursor if the difference is within one
source time-base tick plus one sample. Larger discontinuities retain their
timestamp-derived positions. The output is packed stereo float PCM at 48 kHz,
with explicit silence for missing intervals. Offline montage rendering opens
a fresh reader and resampler for each retained interval and flushes the
resampler at the end of that interval.

Frames convert on the CPU to RGB24. The controller copies them into QImages
and applies source rotation; QML fits the image using display aspect ratio.
There is no hardware decode or GPU compositor.

## Timeline and source mapping

The Qt-independent model stores ordered clips with stable IDs, project starts and
shared timeline extent. Source clips retain a source index, half-open ranges on
the source grid and trim reserves. A Join groups two or more touching or
partially overlapping consecutive clips from left to right, using the same
nesting as repeated two-clip joins. Children retain their timing and effects.
Join creates one history entry and writes no media.
Each sibling list permits partial overlaps between consecutive clips. Equal
starts, full containment and triple overlaps within a sibling list are rejected.
Linked mode shares one top-level list. Unlink snapshots an independent audio
list with unique IDs, preserving exact ranges and effects. Source grids remain
shared. Audio-only source edits use decoded block anchors.

Source edges and project positions use reduced signed 64-bit rationals with
checked arithmetic and 128-bit intermediate comparisons. Overflow produces an
explicit error. QML and decoder interfaces use floating-point seconds, with
small tolerances when comparing positions near indexed boundaries.

Split selects the right clip and preserves reserves. Trim maps the dragged edge
to the nearest permitted indexed source edge while anchoring the opposite edge.
It retains at least one indexed interval and respects the project bounds.
A partial overlap with the neighbor creates a crossfade. The drag preview and
commit both validate the resulting lane, including the active reader limit.
Compound trims delegate to the edge child and keep internal transitions
intact. A split partitions children at the cut and rejects cuts inside
transitions. Linked trims preview both lanes. Release commits one history entry.
In independent mode, split uses the active lane and trim uses the dragged lane.
A move applies one exact offset to all selected clips and validates both lanes
before committing.

Duplication copies clip trees, including ranges, names, trim reserves and
effects, and assigns fresh IDs recursively. Ctrl-drag applies a shared exact
offset to consecutive selections and validates the whole candidate. Adjacent
duplication can extend either edge of the project. Extending the start shifts
both lanes and the playhead equally. Adding space at the end raises the shared
extent. These edits use the same timeline history as the existing commands.

Delete leaves gaps unless both lanes are empty. Explicit gap removal shifts
clips on the edited lane and can shorten the shared extent, bounded by the
other lane's final clip. Snapshots preserve both lists, link mode, active lane,
selection, IDs and bounds. New edits invalidate Redo. Dirty state ignores
selection and clears when the montage and source library match the saved state
or the initial state of an untitled project. Source IDs index append-only grids
and media indexes. The visible catalog has a separate order. Removal keeps
its grid and index available for history
and preserves the first video canvas. Undo/Redo interleaves catalog removals
with timeline snapshots. Import and row reorder are outside Undo.

Immutable part lists map project time to source time and carry each leaf's
ancestor spans for preview and export. Black gaps use nominal cadence. Occupied
audio-only parts use decoded block edges. Composition uses the union of active
source PTS and holds the last frame at interval boundaries. Video fits the canvas
set by the first video source. Each active subtree is mixed before its clip-wide
fade for the corresponding stream and any crossfade at the parent level. Each blend uses the sibling clips'
full overlap for its linear weights, including during partial export. PCM gain
uses absolute project sample indices. Preview keeps source readers across
overlaps and prebuffers incoming ranges, including at straight cuts. It opens
one future audio reader as soon as a slot is available, even across long clips
and gaps. It opens video readers up to two seconds ahead of the compositor.
Current readers take priority within each lane's limit of eight readers.
Offline export uses fresh readers for each interval.
Both paths bound reader buffers.
Source seeks divide the decimal seconds value by the stream time base and
truncate toward zero to get a PTS. This prevents a seek just below an AAC
packet boundary from rounding up to the next packet.
For long Matroska audio seeks in preview, a separate demuxer can use video
cues to find nearby audio index entries. It supplies them to the normal audio
seek only when they match the indexed audio anchors on both sides. The
auxiliary scan is bounded and cancellable.

## Controller and workers

The Qt controller owns persistent workers for import/index, playback video,
playback audio and timeline visuals, plus one worker while an export is active.
Exact source-edge preparation also
runs on the import worker and is cancellable.
Generation counters invalidate stale imports and playback requests. Queued Qt
callbacks validate their generation before adding a source. The controller
queues batch inputs in order and submits one indexing job at a time. The first
successful import initializes the timeline; later imports register additional
grids independently of clip placement. Cancellation drops queued files and
retains completed imports. Undo of a removal validates the cached file identity
before making the source visible again.

The transport frame counter uses the video lane's retained source-grid entries
and the boundaries of occupied composition intervals. Audio-only source grids
contain decoded block anchors. Empty intervals use the synthetic black-frame
cadence and are represented compactly. The counter updates from the published
frame position and does not participate in editing, decoding or export.

Project files use versioned JSON with exact rational times and a C++ format
identifier. Saves publish atomically. Clip names are optional in version 1.
The import worker stages an open by checking source identities and preparing
grids before validating the timeline.
Only a current, successful open replaces the live state. Removed source slots
retain canvas and timing metadata so they need no media file on reopen. Undo
history starts over when a project is reopened. New project invalidates
playback jobs and clears the timeline, source library and project settings.
Recent projects and persistent media caches survive the reset.

Imports and project opens share a persistent source index cache under
`artifacts/source-index/`. Entries bind a source path, size and modification
time to a cache schema and the linked FFmpeg format, codec and utility versions.
Each entry stores the media metadata, PTS and audio anchors losslessly, with
a checksum and atomic publication. The worker rebuilds the exact source grid
from either cached or freshly inspected data. Missing, unreadable, invalid
or incompatible entries fall back to source inspection.

The index also stores chapter titles and source-relative start times.
Inspection compares chapter timestamps in their own time bases against the
video origin and final frame end, since data tracks may outlast the video.
Preview maps chapter starts through half-open video part ranges, so a split
at a chapter leaves the marker on the right. Audio parts add no markers.
A marker click uses its mapped time directly, bypassing pixel conversion,
boundary snapping and frame snapping. Drags retain normal ruler behavior.

Manual markers belong to timeline state and its undo snapshots. The optional
`timeline.markers` project array stores a source ID, source-relative time in
seconds and title per marker. Only visible catalog sources are serialized.
Preview projects each record onto every matching video part using the same
half-open ranges as chapters. A drag changes the source position once on
release. No marker data enters media indexes or export jobs.

The visuals worker processes one source at a time. It builds source waveform
peak bands from stereo PCM sample anchors and decodes sparse keyframes into
small thumbnails. Removing a source or replacing the project cancels obsolete
requests. Versioned cache files under `artifacts/visuals` bind the source path,
size and modification time to the previews and publish atomically. The GUI
maps visible clip parts to source time using the same exact ranges used by the
timeline. Visuals are independent of playback and export.

Playback requests snapshot the parts for their lane and the shared project
duration. Each decoder has one pending request. Video queues at most six frames; audio
queues at most half a second of stereo PCM, emitted in blocks of at most 4096
frames. Indexes themselves grow with source duration. Seeks replace pending work
without joining a worker on the GUI thread; shutdown requests cancellation,
wakes blocked queues and joins all workers.

Paused transport prepares video and PCM at its current position. Play reuses
that work and can start with 20 ms of PCM when the first picture is ready,
or with the remaining PCM at the project end. A seek during Play moves the
playhead to its destination and starts the new decoder jobs while the audio
device discards the old samples. Playback at the destination starts with the
first available PCM block. Video catches up independently. The workers refill
the bounded queues. Playback follows QAudioSink's processed-sample clock. Muted
mode and unavailable audio devices use a monotonic wall clock. An edit that
affects only completed clips while playing a clip keeps the decoder jobs and
queued frames and PCM when the remaining parts and project extent match.
Other edits that keep the transport position keep the clock and any PCM already
submitted to the sink. The replacement mix starts at the next unwritten stereo frame.
Video workers can skip RGB conversion for frames whose indexed display
intervals have ended, while decoding reference frames and retaining the frame
covering a VFR hold. Offline probe decoding does not enable this recovery.
Seeking may require decoding forward from an earlier keyframe before the
requested picture is available.

Loop is a transport mode. It uses the selection window and seeks to its start
after playing the entire window, including gaps. The playback audio job
supplies the window end to the existing mixer so queued samples stop at the
boundary. The video compositor keeps the project extent, and loop seeks use
the usual cancellation and queue handling.

The sink prefers float PCM, with device-bound int16 conversion as a fallback.
Mute and attenuation through 100% use the sink. Higher listening gain scales
and clips only the PCM written to the device. Partial writes preserve any
unfinished sample. The L/R meter measures the acknowledged PCM before listening
gain and consumes bounded peak blocks against the sink's processed-sample clock.
It clears on transport resets. Listening volume is stored in the project and
mute is session-local.

## Export and source protection

An immutable export specification freezes the source catalog, both lane mappings,
shared duration, window and audio normalization options.
Later edits cannot change a running export. A worker prepares stereo 48 kHz float
PCM, then uses QProcess with an argument list, no shell and no extra console.
Export uses the `ffmpeg.exe` next to the portable application. The development
launcher supplies the path through `SPLICELET_FFMPEG`.

Video graphs use source-PTS trims, timestamp offsets, bounded input seeking,
fit geometry, gaps, interleaving and final windowing. The same RGB compositor
used for preview writes a lossless FFV1 intermediate at export for overlaps
and spans with video fades. FFmpeg interleaves those frames with unprocessed portions.
One final encode uses H.264 CRF 18 / veryfast / yuv420p and, when present,
AAC 320 kbit/s. Optional sample-peak normalization measures the stereo PCM as
it is written, after offline fades and overlaps within the export window.
The final FFmpeg command applies a constant shared or per-channel gain before
AAC encoding. The calculation rounds the measured peak level to six decimal
places in dB and formats the resulting gain to six decimal places.

Source paths and aliases are rejected as destinations. A unique
`.video-export-*` directory on the destination volume holds temporary PCM, MP4
and logs. Windows publishes the completed MP4 by moving it into place.
Replacing an existing file requires confirmation and a destination identity
check before rendering and again before publication. Publication without
confirmation cannot replace a destination created during rendering.
Cancellation requests FFmpeg shutdown, then terminate/kill fallback; a finalization
lock orders cancellation against publication. Cleanup validates the temporary name,
canonical parent and absence of reparse points before removal. Export notifications
to QML are throttled to about 10 Hz.

## GUI and build identity

The QML window contains the Sources and Properties tabs, fitted preview, transport, menus and
clip lanes. Clip clicks select without seeking; the ruler navigates and
gap controls close gaps. The timeline viewport maps project seconds into pixels
for the ruler, clip geometry and pointer gestures. Zoom, panning and Follow
are QML view state. Boundary jumps use the active lane's model edges. During
playback, repeated backward jumps within one second use the last jump target
instead of the advancing playback position. The selected length merges
occupied intervals across the selected clips. Model
notifications are separate from transport ticks,
so clip delegates are not rebuilt on every clock update. Modal dialogs gate
transport/edit shortcuts. Full screen moves the fitted preview into the full
window and restores the normal or maximized layout on exit. Help lists the
current shortcuts. Vertical waveform zoom is stored with the project.

The build reads the application version from the C++ project's `VERSION` file.
CMake captures Git identity only if the C++ project has
its own repository metadata. The executable embeds its version label and the
icon rendered from the SVG by a native Qt build tool. The development launcher
uses the local Conda SDK. Packaging gathers the application dependencies from
that SDK, and the portable folder resolves Qt plugins and QML imports relative
to the executable through `qt.conf`.
