"""Compare the native prototype with the unchanged Python decoder on synthetic media."""
from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import threading
import time
import traceback

ROOT = Path(__file__).resolve().parents[1]


def activate_reference_runtime(reference):
    """Keep the caller's runtime for native probes and configure the Python reference."""
    native_env = os.environ.copy()
    runtime = reference / '.envs/video-tech'
    library = runtime / 'Library'
    plugins = library / 'lib/qt6/plugins'
    os.environ.update({
        'CONDA_PREFIX': str(runtime),
        'PATH': os.pathsep.join(map(str, (runtime, library / 'bin', runtime / 'Scripts',
                                        native_env['PATH']))),
        'QT_PLUGIN_PATH': str(plugins),
        'QT_QPA_PLATFORM_PLUGIN_PATH': str(plugins / 'platforms'),
        'QML_IMPORT_PATH': str(library / 'lib/qt6/qml'),
    })
    return native_env


def python_probe(reference, source, position, output):
    started = time.perf_counter()
    sys.path.insert(0, str(reference))
    import av
    import numpy as np
    import splicelet.source as decoder
    from fractions import Fraction
    decoder.INDEX_DIR = output / 'isolated-index-cache'
    received = {}
    def publish(kind, data):
        if kind == 'error':
            raise RuntimeError(data)
        received[kind] = data
    index_start = time.perf_counter()
    decoder.inspect_and_index(str(source), threading.Event(), publish)
    metadata, index = received['metadata'], received['index']
    index_ms = (time.perf_counter() - index_start) * 1000
    origin = metadata['origin']
    duration = max(0., metadata['duration'] - origin)
    times = [float(pts * Fraction(index['time_base'])) - origin for pts in index['pts']]
    snapped = max((t for t in times if t <= position + 1e-9), default=0.) if metadata['has_video'] else position
    frames = []
    first_ms = None
    video_start = time.perf_counter()
    if metadata['has_video']:
        worker = decoder.Decoder('video')
        worker.request(1, decoder.Job(1, str(source), snapped, origin, duration, True))
        try:
            deadline = time.monotonic() + 30
            while len(frames) < 8:
                result = worker.take_video()
                if result:
                    if first_ms is None:
                        first_ms = (time.perf_counter() - video_start) * 1000
                    _, stamp, image = result
                    data = np.frombuffer(image.constBits(), dtype=np.uint8).reshape(image.height(), image.bytesPerLine())
                    frames.append({'position': stamp, 'sha256': hashlib.sha256(data[:, :image.width()*3].tobytes()).hexdigest()})
                queued, _, eof, error = worker.status()
                if error:
                    raise RuntimeError(error)
                if eof and not queued:
                    break
                if time.monotonic() > deadline:
                    raise TimeoutError('Python video decoder timed out')
                if not result:
                    time.sleep(.001)
        finally:
            worker.close()
            worker.thread.join(5)
            if worker.thread.is_alive():
                raise TimeoutError('Python video decoder did not close')
    audio = bytearray()
    if metadata['has_audio']:
        worker = decoder.Decoder('audio')
        worker.request(1, decoder.Job(1, str(source), position, origin, duration, True, metadata['audio_timeline']))
        try:
            deadline = time.monotonic() + 30
            while len(audio) < 48000 * 8:
                block = worker.take_audio(48000 * 8 - len(audio))
                audio.extend(block)
                queued, _, eof, error = worker.status()
                if error:
                    raise RuntimeError(error)
                if eof and not queued:
                    break
                if time.monotonic() > deadline:
                    raise TimeoutError('Python audio decoder timed out')
                if not block:
                    time.sleep(.001)
        finally:
            worker.close()
            worker.thread.join(5)
            if worker.thread.is_alive():
                raise TimeoutError('Python audio decoder did not close')
    timeline = metadata.get('audio_timeline') or {}
    (output / 'audio.f32').write_bytes(audio)
    report = {'origin': origin, 'duration': duration, 'pts': index['pts'] if metadata['has_video'] else [],
              'anchors': list(zip(timeline.get('pts', []), timeline.get('sample_positions', []))),
              'audioEnd': timeline.get('end_sample', 0), 'frames': frames,
              'indexMs': index_ms, 'firstFrameMs': first_ms, 'engineMs': (time.perf_counter() - started)*1000,
              'ffmpegVersions': av.library_versions}
    (output / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')


class MemoryCounters(ctypes.Structure):
    _fields_ = [('cb', wintypes.DWORD), ('PageFaultCount', wintypes.DWORD)] + [
        (name, ctypes.c_size_t) for name in ('PeakWorkingSetSize', 'WorkingSetSize', 'QuotaPeakPagedPoolUsage',
        'QuotaPagedPoolUsage', 'QuotaPeakNonPagedPoolUsage', 'QuotaNonPagedPoolUsage', 'PagefileUsage', 'PeakPagefileUsage')]


def run_process(command, log, timeout=120, env=None):
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    psapi = ctypes.WinDLL('psapi', use_last_error=True)
    psapi.GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(MemoryCounters), wintypes.DWORD]
    kernel.GetProcessTimes.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)]*4
    started = time.perf_counter()
    with log.open('w', encoding='utf-8') as stream:
        process = subprocess.Popen([str(x) for x in command], stdout=stream,
                                   stderr=subprocess.STDOUT, env=env)
        try:
            process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            raise
        memory = MemoryCounters()
        memory.cb = ctypes.sizeof(memory)
        memory_ok = psapi.GetProcessMemoryInfo(wintypes.HANDLE(int(process._handle)), ctypes.byref(memory), memory.cb)
        created, exited, system, user = (wintypes.FILETIME() for _ in range(4))
        cpu_ok = kernel.GetProcessTimes(wintypes.HANDLE(int(process._handle)), ctypes.byref(created), ctypes.byref(exited), ctypes.byref(system), ctypes.byref(user))
        def ticks(value):
            return (value.dwHighDateTime << 32) | value.dwLowDateTime
        result = {'wallMs': (time.perf_counter()-started)*1000,
                  'peakWorkingSetMiB': memory.PeakWorkingSetSize/1024**2 if memory_ok else None,
                  'cpuMs': (ticks(system)+ticks(user))/10000 if cpu_ok else None}
        if process.returncode:
            raise RuntimeError(f'Process failed ({process.returncode}); see {log}')
        return result


def generate(ffmpeg, path, inputs, options):
    result = subprocess.run([str(ffmpeg), '-hide_banner', '-v', 'error', '-n', *inputs, *options, str(path)],
                            capture_output=True, timeout=60)
    if result.returncode:
        raise RuntimeError(result.stderr.decode(errors='replace'))


def decoder_cases(ffmpeg, fixtures, fixture):
    video_only = fixtures/'video-only.mkv'
    vfr = fixtures/'vfr-hold.mkv'
    mono = fixtures/'mono-44100.m4a'
    gap = fixtures/'audio-gap.mkv'
    offset = fixtures/'offset-av.mkv'
    video_options = ['-c:v','libx264','-preset','veryfast','-crf','18','-pix_fmt','yuv420p','-g','60','-bf','2','-threads','4']
    generate(ffmpeg, video_only, ['-f','lavfi','-i','testsrc2=size=320x180:rate=30:duration=3'], video_options+['-an'])
    generate(ffmpeg, vfr, ['-f','lavfi','-i','testsrc2=size=320x180:rate=30:duration=3'],
             ['-vf',r'setpts=PTS+gte(N\,30)*2/TB', '-fps_mode','passthrough', *video_options, '-an'])
    generate(ffmpeg, mono, ['-f','lavfi','-i','sine=frequency=997:sample_rate=44100:duration=3'], ['-c:a','aac','-b:a','192k'])
    generate(ffmpeg, gap, ['-f','lavfi','-i','aevalsrc=0.15*sin(2*PI*440*t)|0.1*sin(2*PI*660*t):s=48000:d=3'],
             ['-af',r'asetpts=PTS+gte(T\,1)*0.12/TB','-c:a','pcm_s24le'])
    generate(ffmpeg, offset, ['-f','lavfi','-i','testsrc2=size=320x180:rate=30:duration=3',
                            '-f','lavfi','-i','aevalsrc=0.15*sin(2*PI*440*t)|0.1*sin(2*PI*660*t):s=44100:d=3'],
             ['-vf','setpts=PTS+1.375/TB','-af','asetpts=PTS+1.375/TB', *video_options, '-c:a','pcm_s24le'])
    return [('integration-start',fixture,0.), ('integration-late',fixture,180.), ('integration-tail',fixture,296.8),
             ('video-only',video_only,.7), ('vfr-hold',vfr,2.), ('mono-44100-start',mono,0.),
             ('mono-44100-seek',mono,1.1), ('audio-gap',gap,.8), ('offset-av',offset,1.1)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference', type=Path, default=ROOT.parent/'splicelet')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--python-probe', type=Path)
    parser.add_argument('--position', type=float, default=0.)
    args = parser.parse_args()
    reference = args.reference.resolve()
    if args.python_probe:
        python_probe(reference, args.python_probe, args.position, args.output)
        return
    native_env = activate_reference_runtime(reference)
    output = args.output or ROOT/'artifacts'/('verification-'+time.strftime('%Y%m%d-%H%M%S'))
    output.mkdir(parents=True, exist_ok=False)
    sys.path.insert(0, str(reference/'scripts'))
    import test_fixture
    test_fixture.ROOT = ROOT
    fixture = test_fixture.ensure_fixture()
    ffmpeg = reference/'.envs/video-tech/Library/bin/ffmpeg.exe'
    exe = ROOT/'artifacts/build/Release/splicelet-cpp.exe'
    fixtures = output/'fixtures'
    fixtures.mkdir()
    cases = decoder_cases(ffmpeg, fixtures, fixture)
    report = {'passed': True, 'cases': {}, 'limitations': [
        'Synthetic correctness coverage; not a high-resolution real-footage benchmark.',
        'Measurements cover isolated decoder/index tasks, not complete editor performance.',
        'No perceptual listening, physical-device latency, GPU or clean-machine distribution validation.']}
    import numpy as np
    for name, source, position in cases:
        case = output/name
        case.mkdir()
        python_output = case/'python'
        python_output.mkdir()
        native_output = case/'native'
        try:
            native_metrics = run_process([exe,'--probe',source,'--output',native_output,'--position',position],
                                         case/'native.log', env=native_env)
            python_metrics = run_process([sys.executable,Path(__file__),'--reference',reference,'--python-probe',source,
                                          '--position',position,'--output',python_output], case/'python.log')
            native = json.loads((native_output/'report.json').read_text())
            python = json.loads((python_output/'report.json').read_text())
            native_pcm = np.fromfile(native_output/'audio.f32', dtype='<f4')
            python_pcm = np.fromfile(python_output/'audio.f32', dtype='<f4')
            checks = {
                'pts': [int(x) for x in native['pts']] == python['pts'],
                'audioAnchors': [[int(x) for x in a] for a in native['anchors']] == python['anchors'],
                'audioEnd': int(native['audioEnd']) == python['audioEnd'],
                'origin': abs(native['origin']-python['origin']) < 1e-9,
                'duration': abs(native['duration']-python['duration']) < 1e-9,
                'framePositions': len(native['frames']) == len(python['frames']) and all(abs(a['position']-b['position'])<1e-9 for a,b in zip(native['frames'],python['frames'])),
                'frameRgb': [f['sha256'] for f in native['frames']] == [f['sha256'] for f in python['frames']],
                'pcm': native_pcm.tobytes() == python_pcm.tobytes()}
            same_shape = native_pcm.shape == python_pcm.shape
            result = {'passed': all(checks.values()), 'checks': checks,
                      'native': {**native_metrics, 'indexMs': native['indexMs'], 'firstFrameMs': native['firstFrameMs']},
                      'python': {**python_metrics, 'indexMs': python['indexMs'], 'firstFrameMs': python['firstFrameMs']},
                      'pcmSamplesPerChannel': [len(native_pcm)//2,len(python_pcm)//2],
                      'pcmMaxAbsDifference': float(np.max(np.abs(native_pcm-python_pcm))) if same_shape and len(native_pcm) else None}
        except Exception:
            result = {'passed': False, 'error': traceback.format_exc()}
        report['cases'][name] = result
        report['passed'] &= result['passed']
        (output/'report.json').write_text(json.dumps(report,indent=2), encoding='utf-8')
        print(f"{name}: {'PASS' if result['passed'] else 'FAIL'}", flush=True)
    print(f'Report: {output / "report.json"}', flush=True)
    if not report['passed']:
        sys.exit(1)


if __name__ == '__main__':
    main()
