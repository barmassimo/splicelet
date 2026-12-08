"""Verify transparent joins and clip-wide fades in the native editor."""
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from verify import generate

ROOT = Path(__file__).resolve().parents[1]
SAMPLE_RATE = 48000


def run(command, log):
    result = subprocess.run(command, capture_output=True, timeout=110)
    log.write_bytes(result.stderr)
    if result.returncode:
        raise RuntimeError(f"{command[0]} failed with exit {result.returncode}. See {log}")
    return result.stdout


def sample(pcm, position):
    return struct.unpack_from("<f", pcm, round(position*SAMPLE_RATE)*8)[0]


def pixel(report, position):
    return next(frame["pixel"] for frame in report["frames"]
                if abs(frame["position"]-position) < 1e-8)


def assert_close(actual, expected, tolerance=1e-6):
    assert math.isclose(actual, expected, abs_tol=tolerance, rel_tol=0), (actual, expected)


def assert_pixel(actual, expected, tolerance=1):
    for channel, target in zip(actual, expected, strict=True):
        assert_close(channel, target, tolerance)


def main():
    ffmpeg = Path(os.environ["SPLICELET_FFMPEG"])
    exe = ROOT/"artifacts/build/Release/splicelet.exe"
    output = Path(tempfile.mkdtemp(prefix="join-tests-", dir=ROOT/"artifacts"))
    print("Join evidence:", output, flush=True)

    def fixture(name, color, value, duration):
        path = output/f"{name}.mkv"
        generate(ffmpeg, path, [
            "-f", "lavfi", "-i", f"color={color}:s=96x64:r=10:d={duration}",
            "-f", "lavfi", "-i", f"aevalsrc={value}|{value}:s=48000:d={duration}",
        ], ["-c:v", "ffv1", "-c:a", "pcm_f32le"])
        return path

    first = fixture("first", "red", .25, 4)
    second = fixture("second", "lime", .5, 4)
    third = fixture("third", "blue", .125, 8)
    original_hashes = {path: hashlib.sha256(path.read_bytes()).digest() for path in (first, second, third)}

    def probe(name, operations, exports=(), render=True, source=first):
        destination = output/name
        script = destination.with_suffix(".json")
        script.write_text(json.dumps({"operations": operations, "exports": exports,
                                      "samplePixels": True, "render": render}), encoding="utf-8")
        run([exe, "--edit-probe", source, "--script", script, "--output", destination],
            destination.with_suffix(".log"))
        report = json.loads((destination/"report.json").read_text(encoding="utf-8"))
        assert all(export["state"] == "success" for export in report["exports"]), report["exports"]
        return report, (destination/"audio.f32").read_bytes() if render else b""

    add_second = {"op": "append", "path": str(second)}
    add_third = {"op": "append", "path": str(third)}
    select_pair = [{"op": "select", "index": 0}, {"op": "select", "index": 1, "extend": True}]
    join = {"op": "join"}
    undo = {"op": "undo"}
    redo = {"op": "redo"}
    fade = {"op": "fade", "in": 6}

    original, original_pcm = probe("touching", [add_second], [{"name": "original.mp4"}])
    joined, joined_pcm = probe("joined", [add_second, *select_pair, join, undo, redo],
                              [{"name": "joined.mp4", "selected": True}])
    assert len(joined["states"][-3]["clips"]) == 1
    assert len(joined["states"][-2]["clips"]) == 2
    assert joined["states"][-1] == joined["states"][-3]
    assert joined["states"][-1]["duration"] == 8
    assert joined["frames"] == original["frames"] and joined_pcm == original_pcm
    assert (output/"touching/original.mp4").read_bytes() == (output/"joined/joined.mp4").read_bytes()

    faded, faded_pcm = probe("faded", [add_second, *select_pair, join, fade],
                            [{"name": "faded.mp4", "selected": True}])
    assert [frame["position"] for frame in faded["frames"]] == [frame["position"] for frame in joined["frames"]]
    for position in (0, 2, 4, 5, 6, 7.9):
        gain = min(position/6, 1)
        assert_close(sample(faded_pcm, position), sample(joined_pcm, position)*gain)
        assert_pixel(pixel(faded, position), [round(channel*gain) for channel in pixel(joined, position)])

    audio_only, audio_only_pcm = probe("audio-fade", [
        add_second, *select_pair, join, {"op": "fade", "lane": "audio", "in": 6},
    ])
    assert audio_only["frames"] == joined["frames"] and audio_only_pcm == faded_pcm
    short_audio, short_audio_pcm = probe("one-centisecond-fade", [
        add_second, *select_pair, join, {"op": "fade", "lane": "audio", "in": 0.01},
    ])
    assert short_audio["frames"] == joined["frames"]
    assert_close(sample(short_audio_pcm, 0), 0)
    assert_close(sample(short_audio_pcm, .005), sample(joined_pcm, .005)*.5)
    assert_close(sample(short_audio_pcm, .01), sample(joined_pcm, .01))
    video_only, video_only_pcm = probe("video-fade", [
        add_second, *select_pair, join, {"op": "fade", "lane": "video", "in": 6},
    ])
    assert video_only["frames"] == faded["frames"] and video_only_pcm == joined_pcm

    single_source = [{"op": "split", "position": 4}, *select_pair, join]
    single, _ = probe("single-source", single_source, [{"name": "original.mp4"}], source=third)
    single_audio, _ = probe("single-source-audio", [
        *single_source, {"op": "fade", "lane": "audio", "in": 6},
    ], [{"name": "faded.mp4"}], source=third)
    assert single_audio["frames"] == single["frames"]
    assert single_audio["exports"][0]["command"] == single["exports"][0]["command"]

    both, both_pcm = probe("both-fades", [add_second, *select_pair, join, {"op": "fade", "in": 6, "out": 6}])
    for position in (2, 3, 4, 5, 6, 7.9):
        gain = min(position/6, 1)*min((8-position)/6, 1)
        assert_close(sample(both_pcm, position), sample(joined_pcm, position)*gain)
        assert_pixel(pixel(both, position), [round(channel*gain) for channel in pixel(joined, position)])

    overlap = [add_second, {"op": "move", "index": 1, "position": 2}]
    crossfade, crossfade_pcm = probe("crossfade", overlap, [{"name": "original.mp4"}])
    internal, internal_pcm = probe("internal", [*overlap, *select_pair, join], [{"name": "joined.mp4"}])
    assert internal["frames"] == crossfade["frames"] and internal_pcm == crossfade_pcm
    assert (output/"crossfade/original.mp4").read_bytes() == (output/"internal/joined.mp4").read_bytes()

    four_clips = [*overlap, add_third, {"op": "move", "index": 2, "position": 5},
                  {"op": "append", "path": str(first)}]
    original_four, original_four_pcm = probe("four-clips", four_clips, [{"name": "original.mp4"}])
    direct, direct_pcm = probe("join-four", [
        *four_clips, select_pair[0], {"op": "select", "index": 3, "extend": True}, join, undo, redo,
    ], [{"name": "joined.mp4", "selected": True}])
    repeated, repeated_pcm = probe("join-four-in-pairs", [
        *four_clips, *select_pair, join, *select_pair, join, *select_pair, join,
    ])
    before_join, after_join, undone, redone = direct["states"][-4:]
    assert len(before_join["clips"]) == 4 and len(before_join["selected"]) == 4
    assert len(after_join["clips"]) == 1 and len(after_join["selected"]) == 1
    assert undone["clips"] == before_join["clips"] and undone["selected"] == before_join["selected"]
    assert redone == after_join == repeated["states"][-1]
    assert direct["frames"] == repeated["frames"] == original_four["frames"]
    assert direct_pcm == repeated_pcm == original_four_pcm
    assert (output/"four-clips/original.mp4").read_bytes() == (output/"join-four/joined.mp4").read_bytes()

    skipped, _ = probe("join-skipped-clip", [
        *four_clips, *select_pair, {"op": "select", "index": 3, "toggle": True}, join,
    ], render=False)
    assert skipped["states"][-1] == skipped["states"][-2]
    gapped, _ = probe("join-across-gap", [
        add_second, add_third, {"op": "move", "index": 1, "position": 5},
        select_pair[0], {"op": "select", "index": 2, "extend": True}, join,
    ], render=False)
    assert gapped["states"][-1] == gapped["states"][-2]

    child_fade = {"op": "fade", "out": 3}
    before_join, before_join_pcm = probe("child-fade", [*overlap, child_fade])
    after_join, after_join_pcm = probe("joined-child-fade", [*overlap, child_fade, *select_pair, join])
    assert before_join["frames"] == after_join["frames"] and before_join_pcm == after_join_pcm

    nested_ops = [*overlap, *select_pair, join, add_third,
                  {"op": "move", "index": 1, "position": 1}]
    nested, nested_pcm = probe("nested", nested_ops, [{"name": "window.mp4", "start": 3, "end": 5}])
    assert [(clip["start"], clip["end"]) for clip in nested["states"][-1]["clips"]] == [(0, 6), (1, 9)]
    _, third_pcm = probe("incoming", [], source=third)
    for position in (1, 2, 3, 4, 5, 6):
        gain = (position-1)/5
        outgoing = sample(internal_pcm, position) if position < 6 else 0
        assert_close(sample(nested_pcm, position), outgoing*(1-gain)+sample(third_pcm, position-1)*gain)
        if position < 6:
            incoming = pixel(nested, 6)
            assert_pixel(pixel(nested, position),
                         [round(a*(1-gain)+b*gain) for a,b in zip(pixel(internal, position), incoming, strict=True)])

    def exported_pcm(path):
        return run([ffmpeg, "-v", "error", "-i", path, "-vn", "-f", "f32le", "-"],
                   path.with_suffix(".audio.log"))

    def exported_first_pixel(path):
        raw = run([ffmpeg, "-v", "error", "-i", path, "-an", "-frames:v", "1",
                   "-pix_fmt", "rgb24", "-f", "rawvideo", "-"], path.with_suffix(".video.log"))
        center = (32*96+48)*3
        return raw[center:center+3]

    faded_path = output/"faded/faded.mp4"
    window_path = output/"nested/window.mp4"
    assert_close(sample(exported_pcm(faded_path), 5.5), sample(faded_pcm, 5.5), .03)
    assert_close(sample(exported_pcm(window_path), .5), sample(nested_pcm, 3.5), .03)
    assert_pixel(exported_first_pixel(faded_path), [0, 0, 0], 4)
    assert_pixel(exported_first_pixel(window_path), pixel(nested, 3), 6)
    single_audio_path = output/"single-source-audio/faded.mp4"
    single_path = output/"single-source/original.mp4"
    assert_close(sample(exported_pcm(single_audio_path), 3), sample(exported_pcm(single_path), 3)*.5, .01)
    def video_stream_hash(path):
        return run([ffmpeg, "-v", "error", "-i", path, "-map", "0:v", "-c", "copy",
                    "-f", "streamhash", "pipe:1"], path.with_suffix(".stream.log"))
    assert video_stream_hash(single_path) == video_stream_hash(single_audio_path)


    nested_join, nested_join_pcm = probe("nested-join", [*nested_ops, *select_pair, join])
    assert len(nested_join["states"][-1]["clips"]) == 1
    assert nested_join["frames"] == nested["frames"] and nested_join_pcm == nested_pcm

    edits, _ = probe("edits", [add_second, *select_pair, join,
                              {"op": "trim", "index": 0, "side": "right", "position": 7},
                              {"op": "trim", "index": 0, "side": "right", "position": 8},
                              {"op": "split", "position": 4},
                              {"op": "move", "index": 1, "position": 5},
                              *select_pair, join], render=False)
    states = edits["states"]
    assert states[5]["clips"][0]["end"] == 7
    assert states[6]["clips"][0]["end"] == 8
    assert [(clip["start"], clip["end"]) for clip in states[7]["clips"]] == [(0, 4), (4, 8)]
    assert states[-1] == states[-2] and states[-1]["gaps"] == [[4, 5]]

    blocked, _ = probe("internal-split", [*overlap, *select_pair, join,
                                         {"op": "split", "position": 3}], render=False)
    assert blocked["states"][-1] == blocked["states"][-2]
    moved, moved_pcm = probe("moved", [*overlap, *select_pair, join,
                                      {"op": "move", "index": 0, "position": 1}])
    assert moved["states"][-1]["gaps"] == [[0, 1]]
    assert moved_pcm == bytes(SAMPLE_RATE*8)+internal_pcm

    unlink = {"op": "unlink"}

    def select(index, lane, **options):
        return {"op": "select", "index": index, "lane": lane, **options}

    def move(index, lane, position):
        return {"op": "move", "index": index, "lane": lane, "position": position}

    def bounds(state, name):
        return [(clip["start"], clip["end"]) for clip in state[name]]

    unlinked, unlinked_pcm = probe("unlinked", [add_second, unlink, undo, redo],
                                    [{"name": "unlinked.mp4"}])
    state = unlinked["states"][-1]
    assert bounds(state, "audioClips") == bounds(state, "clips") == [(0, 4), (4, 8)]
    assert not ({c["id"] for c in state["clips"]} & {c["id"] for c in state["audioClips"]})
    assert "audioClips" not in unlinked["states"][-2]
    assert unlinked["frames"] == original["frames"] and unlinked_pcm == original_pcm
    assert (output/"unlinked/unlinked.mp4").read_bytes() == (output/"touching/original.mp4").read_bytes()
    joined_unlinked, joined_unlinked_pcm = probe("unlinked-compound", [*overlap, *select_pair, join, fade, unlink])
    joined_linked, joined_linked_pcm = probe("linked-compound", [*overlap, *select_pair, join, fade])
    assert joined_unlinked["frames"] == joined_linked["frames"] and joined_unlinked_pcm == joined_linked_pcm

    audio_join, audio_join_pcm = probe("audio-join", [
        add_second, unlink, select(0, "audio"), select(1, "audio", extend=True), join,
        {"op": "fade", "lane": "video", "in": 4},
        {"op": "fade", "lane": "audio", "in": 6},
    ])
    states = audio_join["states"]
    assert bounds(states[-1], "audioClips") == [(0, 8)] and bounds(states[-1], "clips") == [(0, 4), (4, 8)]
    assert states[-3] == states[-2] and audio_join["frames"] == original["frames"]
    assert_close(sample(audio_join_pcm, 5), sample(original_pcm, 5)*5/6)

    audio_move, audio_move_pcm = probe("audio-overlap", [
        add_second, unlink, move(1, "audio", 2),
        {"op": "gap", "lane": "audio", "index": 0},
    ], [{"name": "both.mp4"}])
    assert audio_move["states"][-1] == audio_move["states"][-2]
    assert audio_move["states"][-1]["audioGaps"] == [[6, 8]]
    assert audio_move["frames"] == original["frames"]
    assert_close(sample(audio_move_pcm, 3), .375)
    assert_close(sample(audio_move_pcm, 7), 0)
    assert_close(sample(exported_pcm(output/"audio-overlap/both.mp4"), 3), .375, .03)

    video_move, video_move_pcm = probe("video-overlap", [
        add_second, unlink, move(1, "video", 2), select(1, "audio"),
    ], [{"name": "selected.mp4", "selected": True}])
    assert video_move_pcm == original_pcm
    assert_pixel(pixel(video_move, 7), [0, 0, 0])
    selected_pcm = exported_pcm(output/"video-overlap/selected.mp4")
    assert_close(sample(selected_pcm, 1), sample(original_pcm, 5), .03)
    assert len(selected_pcm) // 8 in range(4*SAMPLE_RATE, 4*SAMPLE_RATE+2048)

    for remaining in ("video", "audio"):
        removed = "audio" if remaining == "video" else "video"
        result, pcm = probe("empty-"+removed, [
            unlink, select(0, removed), {"op": "delete"}, select(0, remaining),
        ], [{"name": "selected.mp4", "selected": True}])
        export = output/f"empty-{removed}/selected.mp4"
        assert result["states"][-1]["duration"] == 4
        assert_pixel(exported_first_pixel(export), [0, 0, 0] if removed == "video" else pixel(original, 0), 6)
        assert_close(sample(pcm, 1), 0 if removed == "audio" else .25)
        assert_close(sample(exported_pcm(export), 1), 0 if removed == "audio" else .25, .025)

    mixed, _ = probe("mixed-selection", [
        add_second, unlink, move(0, "audio", 1), select(0, "video"),
        select(0, "audio", toggle=True), move(0, "video", 3), move(0, "video", .5),
        undo, redo, {"op": "delete"},
    ], render=False)
    states = mixed["states"]
    assert states[6] == states[5]
    assert len(states[7]["selected"]) == 2
    assert bounds(states[7], "clips") == [(.5, 4.5), (4, 8)]
    assert bounds(states[7], "audioClips") == [(1.5, 5.5), (4, 8)]
    assert bounds(states[8], "clips") == bounds(states[5], "clips")
    assert bounds(states[9], "audioClips") == bounds(states[7], "audioClips")
    assert bounds(states[10], "clips") == bounds(states[10], "audioClips") == [(4, 8)]

    audio_edits, _ = probe("audio-edits", [
        add_second, unlink, select(0, "audio"), {"op": "split", "position": 2},
        {"op": "trim", "lane": "audio", "index": 1, "side": "right", "position": 3},
        {"op": "gap", "lane": "audio", "index": 0}, add_third,
    ], render=False)
    states = audio_edits["states"]
    assert bounds(states[5], "audioClips") == [(0, 2), (2, 3), (4, 8)]
    assert bounds(states[6], "audioClips") == [(0, 2), (2, 3), (3, 7)]
    assert bounds(states[6], "clips") == [(0, 4), (4, 8)] and states[6]["duration"] == 8
    assert bounds(states[7], "audioClips")[-1] == bounds(states[7], "clips")[-1] == (8, 16)

    assert all(hashlib.sha256(path.read_bytes()).digest() == digest
               for path, digest in original_hashes.items())
    run([exe, "--smoke-test", "--join-smoke", "--muted", "--output", output/"gui", first, third],
        output/"gui.log")
    assert json.loads((output/"gui/report.json").read_text(encoding="utf-8"))["passed"]
    run([exe, "--smoke-test", "--unlink-smoke", "--muted", "--output", output/"unlink-gui", first],
        output/"unlink-gui.log")
    assert json.loads((output/"unlink-gui/report.json").read_text(encoding="utf-8"))["passed"]
    print("Join, independent lanes, nested crossfades, fades, export and GUI PASS", flush=True)


if __name__ == "__main__":
    main()
