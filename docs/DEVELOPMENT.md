# Development

## Local requirements

- Windows x64 and PowerShell.
- Visual Studio Community 2026 with x64 C++ tools and its bundled CMake tools.
- An existing Conda 24.9.0 or later installation and access to conda-forge
  for the one-time SDK setup. A pre-existing compatible SDK also works.

Initialize the SDK from the C++ project root.

```powershell
powershell -NoProfile -File scripts/prepare-sdk.ps1
```

Conda downloads Qt, FFmpeg and their dependencies from the explicit Windows x64
[lock](../scripts/sdk-win-64.lock) and verifies the SHA-256 recorded for each
archive. Setup creates `artifacts/conda/splicelet-cpp`, uses
`artifacts/conda/pkgs` as its package cache and configures the Qt deployment
tools within that environment. Build, launch and packaging use its `Library`
directory directly, without activating Conda or checking out Splicelet Python.

If Conda is installed in a custom location, pass `-CondaPython` with the path
to `python.exe` in its base installation. Setup reuses an environment prepared
for the current lock. If setup reports an incomplete or outdated environment,
move `artifacts/conda/splicelet-cpp` aside before rerunning it. To use an existing
SDK with the same Qt/FFmpeg layout, pass `-DependencyPrefix` with its `Library`
directory to build, launch and packaging.

Double-click [Build Splicelet Cpp.cmd](../Build%20Splicelet%20Cpp.cmd) to update
the executable used by `Launch Splicelet Cpp.cmd`. Close the application before
rebuilding. To build and launch from PowerShell, use the commands below.

```powershell
powershell -NoProfile -File scripts/build.ps1
powershell -NoProfile -File scripts/launch.ps1 -Source '<local media file>'
```

The build script detects Visual Studio with vswhere and configures its x64 CMake
generator in Release mode. Runtime DLL/plugin paths are set within the launched
PowerShell process; no global PATH or base Conda changes are needed. Generated
files stay under `artifacts/`. The missing optional Vulkan-header CMake warning
does not prevent this CPU-preview build.

Output is `artifacts/build/Release/splicelet-cpp.exe`. Use the launch script or
root CMD launcher to provide its DLL paths. CMake renders the original SVG with
Qt at build time and embeds the resulting icon. The C++ project's `VERSION`
file is the source of the application version. Update it for a C++ release
together with the changelog and tag the release commit as `v<version>`. The
Python project maintains its own version.

## Portable packaging

Double-click [Build Splicelet Portable.cmd](../Build%20Splicelet%20Portable.cmd)
and read the output folder in the console. To package from PowerShell, run the
script below.

```powershell
powershell -NoProfile -File scripts/package-portable.ps1
```

The script builds Release and assembles a new folder under `artifacts/portable/`
with the application, Qt libraries, QML imports and plugins, and FFmpeg and its
DLLs from the SDK. It adds the x64 Visual C++ runtime from Visual Studio. Copy
the complete folder and run `splicelet-cpp.exe` directly on Windows x64.
Projects still link to media at its saved path, and preferences and caches use
their usual Windows locations.

The generated folder is for local use. See [distribution limits](#limits-and-distribution)
before publishing binaries.

## Checks

For clip-boundary playback investigations, check device starvation as well as
clock/frame cadence over the complete reported region. Clock advancement alone
does not establish audible continuity. Test that the next audio reader starts
before the first block is consumed, including when its clip is several seconds
away; also verify overlap/cut/gap PCM and cancellation. Numerical PCM and muted
device checks do not replace physical-device listening.

For a native self-test with the C++ SDK:

```powershell
. .\scripts\runtime.ps1
& .\artifacts\build\Release\splicelet-cpp.exe --self-test
```

The full suite compares the current C++ build with a frozen portable release.
It selects the highest versioned `vX.Y.Z-test-baseline` tag reachable from
`HEAD`. Prepare the portable once, then run the suite explicitly.

```powershell
powershell -NoProfile -File scripts/prepare-test-baseline.ps1
powershell -NoProfile -File scripts/run-tests.ps1
```

Pass `-BaselineTag v2.0.0-test-baseline` to either command to select a
specific tag. Preparation builds the tagged source and its locked SDK in
`artifacts/`. It reuses the local SDK when the lock matches. To freeze an
existing clean portable built at the tagged commit, pass its directory as
`-PortablePath`. The frozen portable and SHA-256 manifest are stored under
`artifacts/test-baselines/<tag>/`. The runner verifies them before the
comparison.

The comparison uses identical synthetic input for both versions and checks
decoder timestamps, frames and PCM, edit states, navigation and decoded
MP4 outputs. The current build runs the native self-test, Join and GUI
smoke checks. The C++ Conda environment provides the test interpreter. The
portable runs with its bundled Qt and FFmpeg.

### Historical comparison with Python

Run `scripts/run-tests.ps1 -PythonReference` to compare the two implementations.
The checkout defaults to `../splicelet`. Specify `-ReferenceRoot` to select
another checkout. Its `video-tech` environment supplies the Python editor and
its FFmpeg, while the C++ executable uses its local SDK.

This runs native sample-rounding/irregular-PTS/exact-time checks, then compares C++ and the
unchanged Python decoder in isolated subprocesses. It verifies the reference
integration fixture's manifest and generates additional short synthetic media
under a unique `artifacts/verification-*` directory. No private recording is needed.
FFmpeg is invoked as a process for fixture generation and application export.

Comparisons cover beginning/late/tail seeks, video-only sources, VFR holds,
mono 44.1 kHz AAC, a nonzero timestamp origin with resampling, and audio gaps.
They compare complete PTS/anchor indexes, origin/duration, the first eight
decoded RGB frames and up to one second of float PCM at each requested position.
Exact equality is required; there is no tolerance masking PCM or pixel differences.

Each case records index time, first-frame latency, subprocess wall/CPU time and
peak working set. Index caches are isolated, so Python does not reuse an old
index. C++ indexes both streams in one pass; Python follows its existing
multi-pass/cache-writing implementation. These are comparisons of the current
implementations, not a measurement of the language alone. They are single-run,
low-resolution synthetic measurements, not an editor-wide performance claim.

`scripts/verify_editing.py` adds isolated `artifacts/editing-tests-*` evidence:
model states after every operation, reserves/IDs/history, linked selection, leading/
internal/trailing gaps, empty timelines, VFR, 29.97 fps and resampled/audio-only material.
Trim comparisons cover both edges, VFR, resampled audio, retained source ranges
and Undo/Redo. The `crossfade-trim` case verifies creating and removing overlaps
by trimming, rejected containment and triple overlaps, and full and partial export.
Crossfade comparisons use sources with different dimensions,
cadences and sample rates and exercise whole, selected and partial exports. Frame navigation is compared against the Python timeline
schedule, including gaps.
It compares full short-montage RGB schedules and PCM, exact video filter strings,
and decoded MP4 PTS/pixels/audio against the unchanged Python exporter. Cases also
cover one-frame/partial/selected exports, a frozen snapshot during edits, existing
destinations and hardlink aliases, destination races, cancellation during PCM and
encoding, source integrity and temporary cleanup. The filesystem must support
hardlinks. The differential suite covers the common editing behavior. The C++ Join suite
checks compound effects separately.

The first baseline, `v2.0.0-test-baseline`, points to the 2.0.0 release commit.
The complete qualification suite passed against Python commit
`b808ce259ca12395039e862ac3f2f443923b28bb` with the compact Join smoke test
corrected to scroll its controls into view. Promote future baselines by
qualifying the candidate with the full suite and creating a new annotated
versioned tag that records the comparison reference. Keep earlier tags at
their original commits.

For a focused comparison, configure the C++ SDK and invoke the comparison
with the reference checkout's Python interpreter.

```powershell
$ReferenceRoot = (Resolve-Path '../splicelet').Path
. .\scripts\runtime.ps1
& (Join-Path $ReferenceRoot '.envs\video-tech\python.exe') scripts/verify_editing.py --reference $ReferenceRoot --case audio-resampled
```

Use `--case normalize-audio --case normalize-crossfade` to compare decoded AAC
against Python for shared and independent gain, attenuation, silence, selected
and partial windows, fades and overlaps. These cases also check an invalid level
and cancellation while preparing normalized PCM.

Omit `--case` to run all montage cases and the editing-window smoke. The editing
smoke uses generated short media and actual QML mouse/key events for splitting,
selection, Delete, Undo/Redo, gap closure and trim. It checks a black gap,
exercises scope and normalization controls, exports the montage and cancels the
unsaved-close dialog. Evidence is
in the comparison folder's `gui/` subdirectory. Native save-dialog interaction and
subjective listening still need manual verification.

Run the focused timeline navigation smoke with a short local video with audio
that is at least two seconds long:

```powershell
. .\scripts\runtime.ps1
$navigationOutput = Join-Path $SpliceletCppRoot ('artifacts/navigation-smoke-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
& .\artifacts\build\Release\splicelet-cpp.exe --navigation-smoke --muted --output $navigationOutput '<local video>'
```

It exercises **Edit > Split**, boundary shortcuts, ruler snapping and Alt bypass
with linked and independent lanes, time entry and focus, wheel zoom and pan,
Follow, Fit, the scrollbar, rectangle selection across independent lanes,
selected length and edge scrolling in the QML window. The output folder holds
an isolated cache and timeline screenshots, including fractional playhead
positions at two zoom levels.

Run the focused timeline visuals smoke with a short local video with audible audio:

```powershell
. .\scripts\runtime.ps1
$visualsOutput = Join-Path $SpliceletCppRoot ('artifacts/visuals-smoke-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
& .\artifacts\build\Release\splicelet-cpp.exe --visuals-smoke --muted --output $visualsOutput '<local video>'
```

It checks waveform peaks, thumbnail rendering, Shift+wheel, project persistence
and reuse of the preview cache. The output folder includes a timeline screenshot.

Run the focused playback controls smoke with a short local video with audible stereo audio:

```powershell
. .\scripts\runtime.ps1
$playbackOutput = Join-Path $SpliceletCppRoot ('artifacts/playback-controls-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
& .\artifacts\build\Release\splicelet-cpp.exe --playback-controls-smoke --muted --output $playbackOutput '<local video>'
```

It checks the frame counter, typed frame-step symbols, volume save/reopen,
mute recall, full screen and restored window state, playback shortcuts in full
screen, and shortcut dialog focus. A fixture longer than three seconds also
exercises a split and an overlapping move during playback and plays across
both types of edit point. A fixture longer than six seconds checks prepared
Play and seeks during playback using the arrow keys, a ruler click and a clip
double-click. It reports startup and the time until the clock advances after
each seek. Omit `--muted` to
exercise the device-clock meter if an audio device is available. The smoke mutes
listening before playback. The native self-test checks both PCM formats, partial
sample writes and peak hold without an audio device.

`scripts/verify_join.py` adds `artifacts/join-tests-*` evidence. It compares preview
RGB, offline PCM and MP4 before and after a bare Join. It checks a six-second fade
across a seam, an external crossfade through an internal one, partial export,
movement, trim, split and Undo/Redo. The QML smoke exercises the Join shortcut
and separate audio and video fade fields in Properties. It also checks Unlink
and lane-specific split in QML, equivalent playback/MP4 immediately after
unlinking, mixed-lane moves and Undo, independent crossfades, and export with
one empty lane. The maintained suite writes generated fixture media and caches to
the C++ checkout.

The final muted smoke uses the actual QML window and checks source import,
navigation, play/pause, rapid seeks, end-of-source, cancellation, keyboard
shortcuts and a compact layout. Reports and screenshots are written to a
unique `artifacts/smoke-*` folder. Run it independently with:

```powershell
powershell -NoProfile -File scripts/launch.ps1 -Source '<local media file>' -Muted -SmokeTest
```

Omit `-Muted` for an optional physical-device smoke. An automated device test or
PCM comparison does not establish listening quality, perceived sync or hardware
latency. Inspect the screenshots after QML changes and listen on the actual device.
Use sources at least three seconds long for the scripted transport sequence.
FFmpeg can log seek/keyframe or read-interruption diagnostics during these probes.
The numerical comparison results determine whether fixture decoding matches.

For a focused Sources smoke, pass three distinct short local media files with
audio on the first and enough duration on the second to overlap its end. Use
a fresh output directory:

```powershell
. .\scripts\runtime.ps1
$sourcesSmokeOutput = Join-Path $SpliceletCppRoot ('artifacts/sources-smoke-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
& .\artifacts\build\Release\splicelet-cpp.exe --smoke-test --sources-smoke --muted --output $sourcesSmokeOutput '<first media>' '<second media>' '<third media>'
```

The Sources smoke exercises batch cancellation, file drop with an unreadable
file, catalog reorder, placement on independent lanes, append, removal and
retryable Undo. Its output includes Sources panel screenshots and a copy of
the third file used to test restore.

For a focused project smoke, pass three local media files. The first needs
video, and the second needs audio and video and at least three seconds of media.

```powershell
. .\scripts\runtime.ps1
$projectSmokeOutput = Join-Path $SpliceletCppRoot ('artifacts/project-smoke-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
& .\artifacts\build\Release\splicelet-cpp.exe --project-smoke --muted --output $projectSmokeOutput '<first media>' '<second media>' '<third media>'
```

The project smoke checks the save/reopen round trip, recent projects, saved-state
tracking, shortcuts, unsaved prompts, and opening cancellation. It compares
cached and freshly inspected indexes and exact source grids, then checks reuse
and rebuilding an invalid entry during project open. It also exercises clip
name focus and persistence, D, Ctrl-drag, and the leading/trailing space dialog.
The Ctrl-drag check presses and releases Ctrl while the pointer is stationary
outside the original clip and verifies the move and copy cursors.
The native self-test checks adjacent and mixed-lane duplication, compound IDs
and Undo. The project smoke also checks
that a Python project, a malformed timeline and a missing source leave the
current project intact. The smoke isolates recent-project settings and puts
the project files, cache and timeline screenshot in its output folder.

## Limits and distribution

No full-editor, high-resolution, sustained playback, HDR/color-management or
clean-machine distribution equivalence has been established. Projects created
by the Python application require that application. Exact-time overflow is
reported rather than silently rounded; arbitrary-precision Python timing equivalence outside the tested range
has not been established. Windows x64 MSVC intrinsics implement checked wide
intermediates; ARM and other compiler targets are not supported.

The root license is inherited from Splicelet. Qt, FFmpeg and their dependencies
retain their own terms. Reusing the current environment does not resolve the
reference project's pending binary-distribution licensing questions. Keep
executables, DLLs, environments, logs and fixtures out of public source downloads.
