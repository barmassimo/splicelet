"""Synthetic media fixtures and cases for editing and export tests."""

import os

from verify import generate


def editing_cases(ffmpeg, fixtures):
    video=['-f','lavfi','-i','testsrc2=size=320x180:rate=30:duration=4']
    audio=['-f','lavfi','-i','aevalsrc=0.15*sin(2*PI*440*t)|0.1*sin(2*PI*660*t):s=48000:d=4']
    codec=['-c:v','libx264','-preset','veryfast','-crf','18','-pix_fmt','yuv420p','-g','60','-bf','2','-threads','4']
    av_path=fixtures/'av.mkv';vfr=fixtures/'vfr.mkv';mono=fixtures/'mono.m4a';video_only=fixtures/'video.mkv'
    offset=fixtures/'offset.mkv'
    alternate=fixtures/'alternate.mov'
    ntsc=fixtures/'ntsc.mp4'
    generate(ffmpeg,av_path,video+audio,codec+['-c:a','pcm_s24le'])
    generate(ffmpeg,vfr,video+audio,['-vf',r'setpts=PTS+gte(N\,30)/TB','-fps_mode','passthrough',*codec,'-c:a','pcm_s24le'])
    generate(ffmpeg,mono,['-f','lavfi','-i','sine=frequency=997:sample_rate=44100:duration=4'],['-c:a','aac','-b:a','192k'])
    generate(ffmpeg,video_only,video,codec+['-an'])
    generate(ffmpeg,offset,video+['-f','lavfi','-i','aevalsrc=0.15*sin(2*PI*440*t)|0.1*sin(2*PI*660*t):s=44100:d=4'],
             ['-vf','setpts=PTS+1.375/TB','-af','asetpts=PTS+1.375/TB',*codec,'-c:a','pcm_s24le'])
    generate(ffmpeg,ntsc,['-f','lavfi','-i','testsrc2=size=320x180:rate=30000/1001:duration=4',
                         '-f','lavfi','-i','sine=frequency=997:sample_rate=44100:duration=4'],codec+['-c:a','aac','-b:a','192k'])
    generate(ffmpeg,alternate,['-f','lavfi','-i','testsrc2=size=180x240:rate=25:duration=3',
        '-f','lavfi','-i','sine=frequency=997:sample_rate=44100:duration=3'],
        ['-c:v','mpeg4','-q:v','3','-c:a','pcm_s16le'])
    alias=fixtures/'source-alias.mp4'
    os.link(av_path, alias)
    split=lambda pos:{'op':'split','position':pos}
    trim=lambda index,side,pos:{'op':'trim','index':index,'side':side,'position':pos}
    select=lambda index,**kw:{'op':'select','index':index,**kw}
    delete={'op':'delete'};gap={'op':'gap','index':0};undo={'op':'undo'};redo={'op':'redo'}
    append=lambda path:{'op':'append','path':str(path)}
    move=lambda index,pos:{'op':'move','index':index,'position':pos}
    middle=[split(.7),split(1.6),select(1),delete]
    edge=[split(.5),split(3.5),select(0),delete,select(1),delete]
    cases=[
        ('crossfade',av_path,{'composition':True,
            'operations':[append(alternate),move(1,0),move(1,2.5),undo,redo,split(3)],
            'exports':[{'name':'all.mp4'},{'name':'selected.mp4','selected':True},
                       {'name':'overlap.mp4','start':2.75,'end':3.5},
                       {'name':'outside.mp4','start':.25,'end':2.25}]}),
        ('crossfade-vfr',vfr,{'composition':True,
            'operations':[append(alternate),move(1,3.125),trim(1,'right',5.81)],
            'exports':[{'name':'all.mp4'}]}),
        ('crossfade-trim',av_path,{'composition':True,
            'operations':[split(2),trim(1,'left',1.5),trim(1,'left',0),undo,redo,
                          trim(1,'left',2),split(3),trim(2,'left',2.25),trim(0,'right',2.5),
                          undo,undo,trim(0,'right',2.5),trim(0,'right',4)],
            'exports':[{'name':'all.mp4'},{'name':'overlap.mp4','start':2.1,'end':2.4}]}),
        ('normalize-audio',av_path,{'operations':middle,'render':False,
            'exports':[{'name':'shared.mp4','normalize':True},
                       {'name':'independent.mp4','normalize':True,'independent':True,'level':0},
                       {'name':'attenuated.mp4','normalize':True,'level':-24.5},
                       {'name':'silence.mp4','normalize':True,'independent':True,'start':.9,'end':1.4},
                       {'name':'invalid-level.mp4','normalize':True,'level':1},
                       {'name':'cancel-normalized.mp4','normalize':True,'cancelAt':.01}]}),
        ('normalize-crossfade',av_path,{'composition':True,'render':False,
            'operations':[split(2),trim(0,'right',2.5),select(0),{'op':'fade','lane':'audio','out':1.25},
                          select(1),{'op':'fade','lane':'audio','in':1.25}],
            'exports':[{'name':'overlap.mp4','normalize':True,'level':-3.5,'start':2.1,'end':2.4},
                       {'name':'selected.mp4','normalize':True,'independent':True,'selected':True}]}),
        ('crossfade-invalid-placement',av_path,{'composition':True,'render':False,
            'operations':[append(alternate),move(1,.25),move(1,2.5),append(ntsc),
                          move(2,3),move(2,4.25),split(4.75),undo,redo],
            'exports':[]}),
        ('history',av_path,{'operations':[split(0),split(4),*middle,undo,redo,gap,undo,redo,select(0),select(1,extend=True),delete,undo,redo,undo,split(.3)],'exports':[{'name':'all.mp4'}]}),
        ('internal-gap',av_path,{'operations':middle+[select(1)],'exports':[{'name':'all.mp4'},{'name':'selected.mp4','selected':True}]}),
        ('disjoint-selection',av_path,{'operations':middle+[select(0),select(1,toggle=True)],'exports':[{'name':'selected.mp4','selected':True}]}),
        ('edge-gaps',av_path,{'operations':edge+[select(0)],'exports':[{'name':'all.mp4'},{'name':'selected.mp4','selected':True},{'name':'partial.mp4','start':.6,'end':2.2}]}),
        ('gap-removal',av_path,{'operations':edge+[gap,gap,undo,undo,redo,redo],'exports':[{'name':'all.mp4'}]}),
        ('audio-resampled',mono,{'operations':middle+[select(1)],'exports':[{'name':'all.mp4'},{'name':'selected.mp4','selected':True}]}),
        ('offset-resampled',offset,{'operations':middle,'exports':[{'name':'all.mp4'}]}),
        ('vfr',vfr,{'operations':[split(.7),split(2.4),select(1),delete,gap],'exports':[{'name':'all.mp4'}]}),
        ('trim-vfr',vfr,{'operations':[split(.7),split(2.4),select(1),delete,
            trim(0,'right',1.5),trim(0,'left',.21),undo,redo,trim(0,'left',0),
            trim(1,'right',3.18),undo,redo],'exports':[{'name':'all.mp4'},{'name':'selected.mp4','selected':True}]}),
        ('trim-audio',mono,{'operations':[trim(0,'left',99),undo,
            trim(0,'left',.31),trim(0,'right',2.43),trim(0,'right',3.07),undo,redo,
            trim(0,'left',0)],'exports':[{'name':'all.mp4'}]}),
        ('one-frame',video_only,{'operations':[split(1/30),delete,gap],'exports':[{'name':'all.mp4'}]}),
        ('empty',av_path,{'operations':[delete],'exports':[{'name':'empty.mp4'}]}),
        ('selection-history',av_path,{'operations':[split(1),split(2),select(2),select(0,extend=True),split(.3),undo,select(1,extend=True)],'render':False,'exports':[]}),
        ('export-snapshot',av_path,{'operations':[],'render':False,'exports':[{'name':'frozen.mp4','snapshotEdit':True}]}),
        ('ntsc-resampled',ntsc,{'operations':middle+[select(1)],'exports':[{'name':'all.mp4'},{'name':'selected.mp4','selected':True}]}),
        ('ntsc-one-frame',ntsc,{'operations':[split(1001/30000),delete,gap],'exports':[{'name':'one.mp4'}]}),
        ('safety',av_path,{'operations':[],'render':False,'exports':[
            {'name':'existing.mp4'},{'name':'existing.mp4'},{'name':'alias.mp4','destination':str(alias)},
            {'name':'race.mp4','race':True},{'name':'cancel-pcm.mp4','cancelAt':.01},{'name':'cancel-encode.mp4','cancelAt':.1}]}),
    ]
    return cases, av_path, alternate
