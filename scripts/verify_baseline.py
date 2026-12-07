"""Compare the C++ build with a frozen portable on the same fixtures."""
import argparse
from fractions import Fraction
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

from verify import ROOT, decoder_cases
from verify_editing import editing_cases


def checksum(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def checked_run(command, env=None, log=None):
    result = subprocess.run(command, env=env, capture_output=True, timeout=240)
    if log is not None:
        log.write_bytes(result.stdout + result.stderr)
    if result.returncode:
        raise RuntimeError(f'{command[0]} exited with {result.returncode}: '
                           f'{log or result.stderr.decode(errors="replace")}')
    return result.stdout


def integration_fixture(ffmpeg):
    directory = ROOT / 'artifacts/test-fixtures/v1'
    if not directory.resolve().is_relative_to(ROOT):
        raise ValueError(f'Fixture directory is outside the checkout: {directory}')
    directory.mkdir(parents=True, exist_ok=True)
    media = directory / 'integration.mkv'
    manifest = directory / 'manifest.json'
    if media.exists() or manifest.exists():
        if media.is_file() and manifest.is_file():
            saved = json.loads(manifest.read_text(encoding='utf-8'))
            if (saved['version'], saved['bytes'], saved['sha256']) == (1, media.stat().st_size, checksum(media)):
                return media
        raise ValueError(f'Invalid integration fixture or manifest: {directory}')

    with tempfile.TemporaryDirectory(prefix='generate-', dir=directory) as staging:
        candidate = Path(staging) / media.name
        samples = 14253056
        checked_run([ffmpeg, '-hide_banner', '-v', 'error', '-n',
                     '-f', 'lavfi', '-i', 'testsrc2=size=640x360:rate=30:duration=297',
                     '-f', 'lavfi', '-i',
                     'aevalsrc=0.18*sin(2*PI*440*t)+0.035*sin(2*PI*997*t)|0.13*sin(2*PI*660*t):s=48000:d=297',
                     '-map', '0:v:0', '-map', '1:a:0',
                     '-vf', r'setpts=PTS+if(eq(N\,8909)\,3\,0)',
                     '-af', f'atrim=end_sample={samples}',
                     '-c:v', 'libx264', '-preset', 'veryfast', '-crf', '18', '-pix_fmt', 'yuv420p',
                     '-g', '240', '-bf', '2', '-threads', '4', '-fps_mode', 'passthrough',
                     '-c:a', 'pcm_s24le', candidate])
        frames = json.loads(checked_run([
            ffmpeg.with_name('ffprobe.exe'), '-v', 'error', '-show_frames',
            '-show_entries', 'frame=media_type,best_effort_timestamp_time,nb_samples', '-of', 'json', candidate,
        ]))['frames']
        pts = [Fraction(frame['best_effort_timestamp_time']) for frame in frames if frame['media_type'] == 'video']
        audio_samples = sum(frame['nb_samples'] for frame in frames if frame['media_type'] == 'audio')
        require_equal((len(pts), audio_samples), (8910, samples), 'integration fixture frame/sample count')
        if pts[0] != 0 or not all(a < b for a, b in zip(pts, pts[1:])) or not Fraction(13,100) < pts[-1]-pts[-2] < Fraction(14,100):
            raise ValueError('Integration fixture does not meet its timestamp contract.')
        data = {'version': 1, 'bytes': candidate.stat().st_size, 'sha256': checksum(candidate),
                'frames': len(pts), 'audio_samples_per_channel': audio_samples,
                'last_video_pts': str(pts[-1]), 'last_video_interval': str(pts[-1] - pts[-2])}
        candidate_manifest = Path(staging) / manifest.name
        candidate_manifest.write_text(json.dumps(data, indent=2) + '\n', encoding='utf-8')
        candidate.rename(media)
        candidate_manifest.rename(manifest)
    return media


def portable_environment():
    env = {key: value for key, value in os.environ.items()
           if not key.upper().startswith(('CONDA', '_CONDA', 'QT_', 'QML', 'PYTHON', 'SPLICELET_FFMPEG'))}
    windows = Path(os.environ['SystemRoot'])
    env['PATH'] = os.pathsep.join(map(str, (windows / 'System32', windows)))
    return env


def require_equal(actual, expected, label):
    if actual != expected:
        raise AssertionError(f'{label} differs from baseline')


def read_report(directory):
    return json.loads((directory / 'report.json').read_text(encoding='utf-8'))


def compare_pcm(case):
    files = [case / side / 'audio.f32' for side in ('current', 'baseline')]
    require_equal(files[0].exists(), files[1].exists(), 'PCM output presence')
    if files[0].is_file():
        require_equal(checksum(files[0]), checksum(files[1]), 'PCM samples')


def compare_decoder(case):
    actual, expected = (read_report(case / side) for side in ('current', 'baseline'))
    for key in ('origin', 'duration', 'videoTimeBase', 'pts', 'anchors', 'audioRate',
                'audioEnd', 'audioFrames', 'hasVideo', 'hasAudio', 'frames'):
        require_equal(actual[key], expected[key], key)
    compare_pcm(case)


def compare_edit(case, ffmpeg, portable_env):
    actual, expected = (read_report(case / side) for side in ('current', 'baseline'))
    for key in ('states', 'frames', 'navigation'):
        require_equal(actual[key], expected[key], key)
    compare_pcm(case)
    for left, right in zip(actual['exports'], expected['exports'], strict=True):
        name = right['name']
        for key in ('name', 'state', 'snapshotEdited'):
            require_equal(left[key], right[key], f'{name} {key}')
        require_equal(left['command'][1:], right['command'][1:], f'{name} encoder arguments')
    outputs = [sorted(path.name for path in (case / side).glob('*.mp4')) for side in ('current', 'baseline')]
    require_equal(*outputs, 'export output names')
    successful = {item['name'] for item in expected['exports'] if item['state'] == 'success'}
    for name in outputs[0]:
        files = [case / side / name for side in ('current', 'baseline')]
        if name in successful:
            results = [checked_run([ffmpeg, '-v', 'error', '-copyts', '-i', path, '-map', '0:v:0', '-map', '0:a:0?',
                                    '-fps_mode', 'passthrough', '-c:v', 'rawvideo', '-c:a', 'pcm_f32le', '-f', 'framehash', '-'],
                                   env=portable_env) for path in files]
            require_equal(*results, f'{name} decoded timestamps, frames and audio')
        else:
            require_equal(checksum(files[0]), checksum(files[1]), f'{name} preserved destination')
    for side in ('current', 'baseline'):
        if list((case / side).glob('.video-export-*')):
            raise AssertionError(f'{side} leaked temporary export files')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline', required=True, type=Path, help='Frozen portable directory.')
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    baseline = args.baseline.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True)
    decoder_fixtures = output / 'decoder-fixtures'
    decoder_fixtures.mkdir()
    edit_fixtures = output / 'edit-fixtures'
    edit_fixtures.mkdir()
    current_ffmpeg = Path(os.environ['SPLICELET_FFMPEG'])
    fixture = integration_fixture(current_ffmpeg)
    decoder = decoder_cases(current_ffmpeg, decoder_fixtures, fixture)
    editing, av_path, alternate = editing_cases(current_ffmpeg, edit_fixtures)
    sources = {path: checksum(path) for path in (*decoder_fixtures.iterdir(), *edit_fixtures.iterdir(), fixture)}
    current = ROOT / 'artifacts/build/Release/splicelet.exe'
    baseline_exe = baseline / current.name
    if not baseline_exe.is_file():
        baseline_exe = baseline / 'splicelet-cpp.exe'
    portable_env = portable_environment()
    programs = {'current': (current, None), 'baseline': (baseline_exe, portable_env)}
    report = {'baseline': str(baseline), 'passed': True, 'cases': {}}

    def run_case(name, probe, source, options, compare):
        case = output / name
        try:
            for side, (exe, environment) in programs.items():
                checked_run([exe, probe, source, '--output', case / side, *options],
                            env=environment, log=case / f'{side}.log')
            compare(case)
        except (AssertionError, KeyError, RuntimeError, OSError, ValueError, subprocess.TimeoutExpired) as error:
            report['passed'] = False
            report['cases'][name] = {'passed': False, 'error': str(error)}
            print(f'{name} FAIL: {error}', flush=True)
        else:
            report['cases'][name] = {'passed': True}
            print(f'{name} PASS', flush=True)

    for name, source, position in decoder:
        case = output / f'decode-{name}'
        case.mkdir()
        run_case(case.name, '--probe', source, ['--position', str(position)], compare_decoder)
    for name, source, settings in editing:
        case = output / f'edit-{name}'
        case.mkdir()
        script = case / 'operations.json'
        script.write_text(json.dumps(settings), encoding='utf-8')
        run_case(case.name, '--edit-probe', source, ['--script', script],
                 lambda path: compare_edit(path, baseline / 'ffmpeg.exe', portable_env))
    for path, digest in sources.items():
        require_equal(checksum(path), digest, f'{path.name} source bytes')
    for name, switch, media in (('editing-gui', '--edit-smoke', [av_path]),
                                ('crossfade-gui', '--crossfade-smoke', [av_path, alternate])):
        checked_run([current, '--smoke-test', switch, '--muted', '--output', output / name, *media],
                    log=output / f'{name}.log')
        require_equal(read_report(output / name)['passed'], True, name)
        report['cases'][name] = {'passed': True}
    (output / 'report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(f'Baseline comparison report: {output / "report.json"}', flush=True)
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
