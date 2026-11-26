# Architecture

This is a one-source editing prototype, not a replacement for the complete
Python editor. C++ owns the media backend; Qt Quick/QML owns the window and
navigation controls. It reuses the original icon and QML theme.

## Media core

`media` uses only the C++ standard library and linked FFmpeg libraries:
libavformat, libavcodec, libavutil, libswscale and libswresample. Preview does
not spawn ffmpeg.exe or embed Python. Export separately launches ffmpeg.exe.
Source inputs are existing local regular
files, opened read-only with FFmpeg's file protocol.

Indexing demuxes the source once, decoding the first video and audio streams.
Increasing video PTS and rational stream time bases define frame positions;
the final interval uses the reference editor's container-end convention when
available, otherwise decoded duration information. Counts do not come from FPS.

Audio indexes associate source PTS with decoded sample positions. Rounding
corrections within one source time-base tick follow the Python reader's rules;
larger gaps remain meaningful. The output is packed stereo float PCM at 48 kHz,
with explicit silence for missing intervals. Montage rendering uses a fresh
reader/resampler for each retained interval, matching the reference offline
lifecycle, and flushes when that interval finishes.

Frames convert on the CPU to RGB24. The controller copies them into QImages
and applies source rotation; QML fits the image using display aspect ratio.
There is no hardware decode, GPU compositor or persistent index cache.

## Timeline and source mapping

The Qt-independent edit model stores ordered, non-overlapping clips with stable
IDs, half-open source-index ranges, source reserves, project starts and shared
timeline extent. One clip list represents the globally linked lanes; independent
lanes are not implemented. Audio-only edits use decoded block anchors.

Source edges and project positions use reduced signed 64-bit rationals with
checked arithmetic and 128-bit intermediate comparisons. Overflow is an explicit
error rather than an approximate cut. QML and decoder boundaries use float seconds,
retaining the reference's boundary tolerances.

Split selects the right clip and preserves reserves. Delete leaves gaps unless
no clips remain, which resets the extent to zero. Explicit gap removal shifts
later clips and shortens the extent. Snapshots preserve clips, selection, IDs and
bounds; new edits invalidate Redo. Selection alone does not create an edit. Dirty
state ignores selection and clears when Undo restores the initial montage.

Immutable part lists map project time to source time for preview and export.
Black gaps use nominal cadence; occupied audio-only parts use decoded block edges.
Source seek conversion reproduces Python's decimal-seconds-to-PTS truncation,
avoiding an accidental advance to the following AAC packet at block boundaries.

## Controller and workers

The Qt controller owns three persistent workers: import/index, video and audio,
plus one worker while an export is active. Exact source-edge preparation also
runs on the import worker and is cancellable.
Generation counters invalidate stale imports and playback requests. Queued Qt
callbacks validate their generation before replacing the active source. Failed
or cancelled imports retain the previous valid source.

Playback requests snapshot the parts and project duration. Each decoder has one
pending request. Video queues at most six frames; audio
queues at most half a second of stereo PCM, emitted in blocks of at most 4096
frames. Indexes themselves grow with source duration. Seeks replace pending work
without joining a worker on the GUI thread; shutdown requests cancellation,
wakes blocked queues and joins all workers.

After buffering, playback follows QAudioSink's processed-sample clock. Muted
mode and unavailable audio devices use a monotonic wall clock. Video workers
can skip RGB conversion for frames whose indexed display intervals have ended,
while decoding reference frames and retaining the frame covering a VFR hold.
Offline probe decoding does not enable this recovery behavior.

The sink prefers float PCM, with device-bound int16 conversion as a fallback.
Volume is sink attenuation from 0 to 100%; it does not alter decoded PCM.

## Export and source protection

An immutable export specification freezes source, parts, duration and window;
later edits cannot change a running export. A worker prepares stereo 48 kHz float
PCM, then uses QProcess with an argument list, no shell and no extra console.
The launcher supplies the explicit FFmpeg path; system PATH is not searched.

Video graphs port the reference's source-PTS trims, timestamp offsets, bounded
input seeking, fit geometry, gaps, interleaving and final windowing. One final
encode uses H.264 CRF 18 / veryfast / yuv420p and, when present, AAC 320 kbit/s.
Normalization and effects are not available in this tranche.

Existing destinations, source paths and aliases are rejected. A unique
`.video-export-*` directory on the destination volume holds temporary PCM, MP4
and logs. Windows publication cannot replace a destination created during rendering.
Cancellation requests FFmpeg shutdown, then terminate/kill fallback; a finalization
lock orders cancellation against publication. Cleanup validates the temporary name,
canonical parent and absence of reparse points before removal. Export notifications
to QML are throttled to about 10 Hz.

## GUI and build identity

The QML window contains the source panel, fitted preview, transport, menus and
linked clip lanes. Clip clicks select without seeking; the ruler navigates and
gap controls close gaps. Model notifications are separate from transport ticks,
so clip delegates are not rebuilt on every clock update. Modal dialogs gate
transport/edit shortcuts. Appearance is session-local and separate from the
Python editor's settings.

The build reads the application version from the reference checkout. CMake
captures Git identity only if the C++ project has its own repository metadata;
otherwise it uses the base application version. No reference or enclosing
repository hash is attributed to this prototype. The executable embeds its
version label and application icon. Builds remain dependent on local runtime DLLs.
