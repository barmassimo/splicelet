"""Synthetic media fixtures for decoder and Join tests."""

from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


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
