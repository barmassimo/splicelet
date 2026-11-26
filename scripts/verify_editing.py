"""Differential montage/export checks against the unchanged Python application."""
from __future__ import annotations
import argparse
from fractions import Fraction
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import threading
import time
import traceback
from bisect import bisect_right

ROOT=Path(__file__).resolve().parents[1]

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference',type=Path,default=ROOT.parent/'splicelet')
    parser.add_argument('--case',action='append',help='Run only the named case (repeatable).')
    args=parser.parse_args();reference=args.reference.resolve()
    sys.path[:0]=[str(reference),str(reference/'scripts'),str(ROOT/'scripts')]
    import av
    import numpy as np
    from PySide6.QtCore import QCoreApplication
    import splicelet.source as decoding
    from splicelet.editing import Clips
    from splicelet.tracks import Tracks
    from splicelet.sources import catalog_entry
    from splicelet.exporting import ExportSpec,ExportTask,track_video_graph
    from verify import generate
    app=QCoreApplication.instance() or QCoreApplication([])
    output=ROOT/'artifacts'/('editing-tests-'+time.strftime('%Y%m%d-%H%M%S'))
    output.mkdir(parents=True,exist_ok=False);fixtures=output/'fixtures';fixtures.mkdir()
    exe=ROOT/'artifacts/build/Release/splicelet-cpp.exe';ffmpeg=reference/'.envs/video-tech/Library/bin/ffmpeg.exe'
    video=['-f','lavfi','-i','testsrc2=size=320x180:rate=30:duration=4']
    audio=['-f','lavfi','-i','aevalsrc=0.15*sin(2*PI*440*t)|0.1*sin(2*PI*660*t):s=48000:d=4']
    codec=['-c:v','libx264','-preset','veryfast','-crf','18','-pix_fmt','yuv420p','-g','60','-bf','2','-threads','4']
    av_path=fixtures/'av.mkv';vfr=fixtures/'vfr.mkv';mono=fixtures/'mono.m4a';video_only=fixtures/'video.mkv'
    offset=fixtures/'offset.mkv'
    ntsc=fixtures/'ntsc.mp4'
    generate(ffmpeg,av_path,video+audio,codec+['-c:a','pcm_s24le'])
    generate(ffmpeg,vfr,video+audio,['-vf',r'setpts=PTS+gte(N\,30)/TB','-fps_mode','passthrough',*codec,'-c:a','pcm_s24le'])
    generate(ffmpeg,mono,['-f','lavfi','-i','sine=frequency=997:sample_rate=44100:duration=4'],['-c:a','aac','-b:a','192k'])
    generate(ffmpeg,video_only,video,codec+['-an'])
    generate(ffmpeg,offset,video+['-f','lavfi','-i','aevalsrc=0.15*sin(2*PI*440*t)|0.1*sin(2*PI*660*t):s=44100:d=4'],
             ['-vf','setpts=PTS+1.375/TB','-af','asetpts=PTS+1.375/TB',*codec,'-c:a','pcm_s24le'])
    generate(ffmpeg,ntsc,['-f','lavfi','-i','testsrc2=size=320x180:rate=30000/1001:duration=4',
                         '-f','lavfi','-i','sine=frequency=997:sample_rate=44100:duration=4'],codec+['-c:a','aac','-b:a','192k'])
    alias=fixtures/'source-alias.mp4';os.link(av_path,alias)
    initial_hashes={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in fixtures.iterdir()}
    split=lambda pos:{'op':'split','position':pos}
    select=lambda index,**kw:{'op':'select','index':index,**kw}
    delete={'op':'delete'};gap={'op':'gap','index':0};undo={'op':'undo'};redo={'op':'redo'}
    middle=[split(.7),split(1.6),select(1),delete]
    edge=[split(.5),split(3.5),select(0),delete,select(1),delete]
    cases=[
        ('history',av_path,{'operations':[split(0),split(4),*middle,undo,redo,gap,undo,redo,select(0),select(1,extend=True),delete,undo,redo,undo,split(.3)],'exports':[{'name':'all.mp4'}]}),
        ('internal-gap',av_path,{'operations':middle+[select(1)],'exports':[{'name':'all.mp4'},{'name':'selected.mp4','selected':True}]}),
        ('disjoint-selection',av_path,{'operations':middle+[select(0),select(1,toggle=True)],'exports':[{'name':'selected.mp4','selected':True}]}),
        ('edge-gaps',av_path,{'operations':edge+[select(0)],'exports':[{'name':'all.mp4'},{'name':'selected.mp4','selected':True},{'name':'partial.mp4','start':.6,'end':2.2}]}),
        ('gap-removal',av_path,{'operations':edge+[gap,gap,undo,undo,redo,redo],'exports':[{'name':'all.mp4'}]}),
        ('audio-resampled',mono,{'operations':middle+[select(1)],'exports':[{'name':'all.mp4'},{'name':'selected.mp4','selected':True}]}),
        ('offset-resampled',offset,{'operations':middle,'exports':[{'name':'all.mp4'}]}),
        ('vfr',vfr,{'operations':[split(.7),split(2.4),select(1),delete,gap],'exports':[{'name':'all.mp4'}]}),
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
    report={'passed':True,'cases':{},'limitations':['Synthetic SDR media; no perceptual listening or clean-machine distribution validation.']}
    def snapshot(tracks):
        model=tracks.video
        return {'clips':[{'id':c.uid,'start':float(c.start),'end':float(model.end(c)),'first':c.pieces[0][0],'last':c.pieces[-1][1],
                          'left':[list(r) for r in c.left_reserve],'right':[list(r) for r in c.right_reserve]} for c in model.clips],
                'selected':sorted(model.selected_ids),'gaps':[[float(a),float(b)] for a,b in model.gaps()],
                'duration':float(model.duration),'nextId':max(tracks.video.next_id,tracks.audio.next_id),
                'canUndo':bool(tracks.undo_stack),'canRedo':bool(tracks.redo_stack)}
    def equal(a,b,path=''):
        if isinstance(b,dict):
            for key,value in b.items():equal(a[key],value,path+'/'+key)
        elif isinstance(b,list):
            assert len(a)==len(b),(path,len(a),len(b))
            for i,(x,y) in enumerate(zip(a,b)):equal(x,y,path+f'/{i}')
        elif isinstance(b,float):assert abs(a-b)<1e-9,(path,a,b)
        else:assert a==b,(path,a,b)
    def consume(worker,video=False):
        result=[] if video else bytearray();deadline=time.monotonic()+45
        try:
            while True:
                item=worker.take_video() if video else worker.take_audio(65536)
                if item:
                    if video:
                        _,stamp,image=item;array=np.frombuffer(image.constBits(),dtype=np.uint8).reshape(image.height(),image.bytesPerLine())
                        result.append({'position':stamp,'sha256':hashlib.sha256(array[:,:image.width()*3].tobytes()).hexdigest()})
                    else:result.extend(item)
                queued,_,eof,error=worker.status()
                if error:raise RuntimeError(error)
                if eof and not queued:return result
                if time.monotonic()>deadline:raise TimeoutError('Reference decoder timed out')
                if not item:time.sleep(.001)
        finally:worker.close();worker.thread.join(5)
    def decoded(path):
        with av.open(str(path)) as container:
            frames=[(str(f.pts*f.time_base),hashlib.sha256(f.to_ndarray(format='rgb24').tobytes()).hexdigest()) for f in container.decode(video=0)]
        with av.open(str(path)) as container:
            audio=b''.join(f.to_ndarray().tobytes() for f in container.decode(audio=0)) if container.streams.audio else b''
        return frames,audio
    for name,path,settings in cases:
        if args.case and name not in args.case:continue
        case=output/name;case.mkdir();script=case/'operations.json';script.write_text(json.dumps(settings),encoding='utf-8')
        try:
            result=subprocess.run([str(exe),'--edit-probe',str(path),'--script',str(script),'--output',str(case/'native')],capture_output=True,timeout=120)
            (case/'native.log').write_bytes(result.stdout+result.stderr)
            assert result.returncode==0,result.stderr.decode(errors='replace')
            native=json.loads((case/'native/report.json').read_text())
            decoding.INDEX_DIR=case/'python-index';values={}
            decoding.inspect_and_index(str(path),threading.Event(),lambda kind,data:values.__setitem__(kind,data))
            assert 'error' not in values,values.get('error')
            metadata,index=values['metadata'],values['index'];source,times=catalog_entry(str(path),metadata,index)
            tracks=Tracks(Clips(len(times),times,source.duration));tracks.video.sources=(source,);tracks.audio.sources=(source,)
            states=[snapshot(tracks)]
            for op in settings['operations']:
                kind=op['op']
                if kind=='split':tracks.split_at(op['position'])
                elif kind=='select':tracks.select(op['index'],op.get('toggle',False),op.get('extend',False))
                elif kind=='delete':tracks.delete_selected()
                elif kind=='gap':tracks.remove_gap(op['index'])
                elif kind=='undo':tracks.undo()
                elif kind=='redo':tracks.redo()
                states.append(snapshot(tracks))
            equal(native['states'],states)
            duration=float(tracks.duration);parts=tracks.video.parts()
            schedule=[stamp for stamp,_ in tracks.video.frames(source.fps)]
            for nav in native['navigation']:
                position=nav['position'];current=max(0,bisect_right(schedule,position+1e-6)-1)
                for key,direction in [('previous',-1),('next',1)]:
                    expected=schedule[min(len(schedule)-1,max(0,current+direction))] if schedule else 0.
                    if direction<0 and position>=duration and schedule:expected=schedule[-1]
                    assert abs(nav[key]-expected)<1e-9,('Frame navigation',key,position,nav[key],expected)
            if settings.get('render',True) and duration>0:
                job=decoding.Job(1,str(path),0,source.origin,duration,True,metadata['audio_timeline'],parts=parts,
                                 fps=source.fps,width=source.width,height=source.height,source_times=tuple(map(float,times)),sources=(source,))
                worker=decoding.Decoder('video');worker.request(1,job);equal(native['frames'],consume(worker,True))
                if source.has_video and not metadata['has_audio']:
                    reference_pcm=bytes(round(duration*48000)*8)
                else:
                    worker=decoding.Decoder('audio');worker.request(1,job);reference_pcm=bytes(consume(worker))
                (case/'python.f32').write_bytes(reference_pcm)
                pcm=(case/'native/audio.f32').read_bytes()
                assert pcm==reference_pcm,('PCM differs',len(pcm),len(reference_pcm),float(np.max(np.abs(np.frombuffer(pcm,dtype='<f4')-np.frombuffer(reference_pcm,dtype='<f4')))) if len(pcm)==len(reference_pcm) else None)
            export_results=[]
            for i,options in enumerate(settings.get('exports',[])):
                actual=native['exports'][i]
                expected='cancelled' if 'cancelAt' in options else 'error' if options.get('race') or options.get('destination') or (name=='safety' and i==1) or not parts else 'success'
                assert actual['state']==expected,(options,actual)
                if expected!='success':
                    if 'cancelAt' in options:assert not (case/'native'/options['name']).exists()
                    if options.get('race'):assert (case/'native'/options['name']).read_bytes()==b'racing destination'
                    continue
                if options.get('snapshotEdit'):assert actual['snapshotEdited']
                start,end=0.,duration
                if options.get('selected'):
                    selected=[c for c in tracks.video.clips if c.uid in tracks.video.selected_ids];start=float(min(c.start for c in selected));end=float(max(tracks.video.end(c) for c in selected))
                start=options.get('start',start);end=options.get('end',end)
                spec=ExportSpec(str(path),0,len(index['pts']),index['pts'][0],index['pts'][-1]+1,
                    Fraction(1,source.time_base.denominator),source.origin,metadata['audio_timeline'],parts=parts,
                    timeline_start=start,timeline_end=end,audio_parts=parts,audio_effects=tracks.video.effect_spans(),video_effects=tracks.video.effect_spans(),
                    fps=source.fps,width=source.width,height=source.height,source_pts=tuple(index['pts']),sources=(source,))
                task=ExportTask();python_path=case/('python-'+options['name']);state,message=task._execute(spec,python_path)
                assert state=='success',message
                python_graph=track_video_graph(spec)[1]+'[v]';command=actual['command'];native_graph=command[command.index('-filter_complex')+1]
                assert native_graph==python_graph,('Filter graph differs',native_graph,python_graph)
                assert decoded(case/'native'/options['name'])==decoded(python_path),'Decoded export differs'
                export_results.append(options['name'])
            assert not list((case/'native').glob('.video-export-*')),'Temporary export directory leaked'
            result={'passed':True,'states':len(states),'matchingExports':export_results}
        except Exception:result={'passed':False,'error':traceback.format_exc()}
        report['cases'][name]=result;report['passed'] &= result['passed']
        (output/'report.json').write_text(json.dumps(report,indent=2),encoding='utf-8');print(name,'PASS' if result['passed'] else 'FAIL',flush=True)
    assert all(hashlib.sha256(p.read_bytes()).hexdigest()==initial_hashes[p.name] for p in fixtures.iterdir()),'Source media changed'
    if not args.case:
        gui=subprocess.run([str(exe),'--smoke-test','--edit-smoke','--muted','--output',str(output/'gui'),str(av_path)],capture_output=True,timeout=120)
        (output/'gui.log').write_bytes(gui.stdout+gui.stderr)
        gui_report=output/'gui/report.json'
        report['gui']=json.loads(gui_report.read_text()) if gui_report.exists() else {'passed':False,'error':'GUI did not produce a report'}
        report['passed'] &= gui.returncode==0 and report['gui']['passed']
        (output/'report.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
        print('GUI','PASS' if report['gui']['passed'] else 'FAIL',flush=True)
    print('Report:',output/'report.json',flush=True)
    if not report['passed']:sys.exit(1)

if __name__=='__main__':main()
