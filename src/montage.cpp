#include "montage.h"
#include <algorithm>
#include <cmath>

namespace montage {
void video(const media::Index& source,const std::vector<edit::Part>& parts,double duration,double position,bool playing,
    media::Cancel cancel,const std::function<bool(media::Frame&&)>& publish,const std::function<double()>& clock) {
    bool stopped=false;
    auto output=[&](media::Frame&& frame) {
        if(cancel() || !publish(std::move(frame)) || !playing) { stopped=true; return false; }
        return true;
    };
    auto black=[&](double start,double end) {
        int64_t n=static_cast<int64_t>(std::ceil((std::max(start,position)-start)*source.fps-.00001));
        for(double stamp=start+n/source.fps;stamp<end-1e-6;stamp=start+(++n)/source.fps) {
            if(cancel()||stopped)return;
            auto finish=std::min(end,start+(n+1)/source.fps);
            if(playing&&clock&&finish<=clock())continue;
            media::Frame f{stamp,finish,source.width,source.height,{}};
            f.rgb.resize(size_t(f.width)*f.height*3,0);
            if(!output(std::move(f)))return;
        }
    };
    double cursor=0;
    for(const auto& part:parts) {
        double start=part.start.seconds(),end=part.end.seconds();
        if(start>cursor+1e-6 && start>position)black(cursor,start);
        if(stopped||cancel())return;
        if(end>position+1e-6) {
            if(!source.video) {
                // Audio-only clips follow decoded sample-block anchors; only
                // empty project gaps use the nominal black-frame cadence.
                double begin=std::max(start,position);
                auto emitBlack=[&](double stamp,double finish) {
                    if(playing&&clock&&finish<=clock())return true;
                    media::Frame frame{stamp,finish,source.width,source.height,{}};
                    frame.rgb.resize(size_t(frame.width)*frame.height*3,0);
                    return output(std::move(frame));
                };
                double held=begin;
                for(size_t i=part.range.first;i<part.range.end;++i) {
                    double stamp=start+double(source.anchors[i].sample-source.anchors.front().sample)/source.audioRate-part.sourceStart.seconds();
                    if(stamp<=begin+1e-9)continue;
                    if(stamp>=end-1e-9)break;
                    if(cancel()||stopped||!emitBlack(held,stamp))break;
                    held=stamp;
                }
                if(!stopped&&!cancel())emitBlack(held,end);
            }
            else {
                double target=part.sourceStart.seconds()+std::max(start,position)-start;
                media::video(source,target,true,cancel,[&](media::Frame&& f) {
                    if(f.position>=part.sourceEnd.seconds()-1e-6)return false;
                    if(f.position<target-1e-6)return true;
                    f.position=start+f.position-part.sourceStart.seconds();
                    f.end=std::min(end,start+f.end-part.sourceStart.seconds());
                    if(playing&&clock&&f.end<=clock())return true;
                    return output(std::move(f));
                },clock?std::function<double()>([&]{return part.sourceStart.seconds()+clock()-start;}):std::function<double()>{});
            }
        }
        if(stopped||cancel())return;
        cursor=end;
    }
    if(cursor<duration-1e-6)black(cursor,duration);
}
void audio(const media::Index& source,const std::vector<edit::Part>& parts,double duration,double position,double end,
    media::Cancel cancel,const std::function<bool(std::vector<float>&&)>& publish) {
    constexpr int rate=48000;
    int64_t cursor=static_cast<int64_t>(std::nearbyint(position*rate));
    int64_t limit=static_cast<int64_t>(std::nearbyint(std::min(duration,end)*rate));
    bool stopped=false;
    auto push=[&](std::vector<float>&& samples) {
        samples.resize(std::min(samples.size(),size_t(std::max<int64_t>(0,limit-cursor))*2));
        auto frames=samples.size()/2;
        if(!samples.empty()&&!publish(std::move(samples))) {stopped=true;return false;}
        cursor+=int64_t(frames);return !cancel();
    };
    auto silence=[&](int64_t until) {
        while(cursor<std::min(until,limit)&&!cancel()&&!stopped)
            if(!push(std::vector<float>(size_t(std::min<int64_t>(4096,std::min(until,limit)-cursor))*2,0)))return;
    };
    for(const auto& part:parts) {
        auto start=static_cast<int64_t>(std::nearbyint(part.start.seconds()*rate));
        auto finish=std::min(limit,static_cast<int64_t>(std::nearbyint(part.end.seconds()*rate)));
        if(finish<=cursor)continue;
        silence(start);
        if(stopped||cancel())return;
        if(cursor>=finish)continue;
        if(!source.audio) {silence(finish);continue;}
        double sourceStart=part.sourceStart.seconds()+double(cursor-start)/rate;
        double sourceEnd=sourceStart+double(finish-cursor)/rate;
        media::audio(source,sourceStart,cancel,[&](std::vector<float>&& samples) {
            samples.resize(std::min(samples.size(),size_t(std::max<int64_t>(0,finish-cursor))*2));
            return push(std::move(samples))&&!stopped&&cursor<finish;
        },sourceEnd);
        silence(finish);
        if(stopped||cancel())return;
    }
    silence(limit);
}
}
