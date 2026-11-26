#include "timeline.h"
#include <algorithm>
#include <cmath>
#include <intrin.h>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace edit {
namespace {
int64_t multiply(int64_t a, int64_t b) {
    int64_t high = 0;
    int64_t low = _mul128(a,b,&high);
    if (high != (low < 0 ? -1 : 0)) throw std::overflow_error("Timeline time exceeds the supported exact range.");
    return low;
}
int64_t add(int64_t a, int64_t b) {
    if ((b > 0 && a > INT64_MAX-b) || (b < 0 && a < INT64_MIN-b))
        throw std::overflow_error("Timeline time exceeds the supported exact range.");
    return a+b;
}
}
Time::Time(int64_t n, int64_t d) {
    if (d <= 0 || n == INT64_MIN) throw std::overflow_error("Invalid exact timeline time.");
    auto divisor = std::gcd(n,d); num=n/divisor; den=d/divisor;
}
Time Time::operator+(Time b) const {
    auto divisor=std::gcd(den,b.den);
    return Time(add(multiply(num,b.den/divisor),multiply(b.num,den/divisor)),multiply(den,b.den/divisor));
}
Time Time::operator-(Time b) const { return *this + Time(-b.num,b.den); }
Time Time::operator*(int64_t value) const {
    if (value == INT64_MIN) throw std::overflow_error("Invalid timeline multiplier.");
    auto divisor=std::gcd(value,den); return Time(multiply(num,value/divisor),den/divisor);
}
bool Time::operator<(Time b) const {
    int64_t aHigh=0,bHigh=0;
    auto aLow=static_cast<uint64_t>(_mul128(num,b.den,&aHigh));
    auto bLow=static_cast<uint64_t>(_mul128(b.num,den,&bHigh));
    return aHigh != bHigh ? aHigh < bHigh : aLow < bLow;
}
Model::Model(const media::Index& source,media::Cancel cancelled):fps_(source.fps) {
    edges_.reserve((source.video?source.pts.size():source.anchors.size())+1);
    auto checkCancel=[&]{if(cancelled&&cancelled())throw std::runtime_error("Import cancelled.");};
    if (source.video) {
        Time origin=Time(source.videoOrigin,source.videoTimeBase.den)*source.videoTimeBase.num;
        for (auto pts:source.pts) {if(edges_.size()%4096==0)checkCancel();edges_.push_back(Time(pts,source.videoTimeBase.den)*source.videoTimeBase.num-origin);}
        auto absoluteEnd=source.containerDuration > 0 ? Time(source.containerDuration,1000000) : Time{};
        auto last=Time(source.pts.back(),source.videoTimeBase.den)*source.videoTimeBase.num;
        if(!(last<absoluteEnd))absoluteEnd=Time(source.videoEndPts,source.videoTimeBase.den)*source.videoTimeBase.num;
        edges_.push_back(absoluteEnd-origin);
    } else {
        Time origin(source.anchors.front().sample,source.audioRate);
        for (auto anchor:source.anchors) {if(edges_.size()%4096==0)checkCancel();edges_.push_back(Time(anchor.sample,source.audioRate)-origin);}
        edges_.push_back(Time(source.audioEnd,source.audioRate)-origin);
    }
    if (edges_.size()<2) throw std::runtime_error("The source has no editable intervals.");
    for (size_t i=1;i<edges_.size();++i)
        if (!(edges_[i-1]<edges_[i])) throw std::runtime_error("Source edges are not increasing.");
    state_.clips.push_back({0,{}, {0,edges_.size()-1},{},{}});
    state_.selected={0}; state_.anchor=0; state_.extent=edges_.back(); initial_=state_;
}
std::vector<Part> Model::parts() const {
    std::vector<Part> result;
    for (const auto& clip:state_.clips) result.push_back({clip.start,end(clip),edges_[clip.range.first],edges_[clip.range.end],clip.range,clip.id});
    return result;
}
std::vector<std::pair<Time,Time>> Model::gaps() const {
    std::vector<std::pair<Time,Time>> result;
    Time cursor;
    for (const auto& clip:state_.clips) {
        if (cursor<clip.start) result.emplace_back(cursor,clip.start);
        cursor=end(clip);
    }
    if (cursor<state_.extent) result.emplace_back(cursor,state_.extent);
    return result;
}
void Model::remember() { undo_.push_back(state_); redo_.clear(); }
void Model::select(size_t index,bool toggle,bool extend) {
    if (index>=state_.clips.size()) return;
    const auto id=state_.clips[index].id;
    if (extend && !state_.selected.empty()) {
        auto anchor=std::find_if(state_.clips.begin(),state_.clips.end(),[&](const Clip& c){return c.id==state_.anchor;});
        if (anchor==state_.clips.end()) anchor=std::find_if(state_.clips.begin(),state_.clips.end(),[&](const Clip& c){return state_.selected.contains(c.id);});
        auto a=size_t(anchor-state_.clips.begin());
        if (!toggle) state_.selected.clear();
        for (size_t i=std::min(a,index);i<=std::max(a,index);++i) state_.selected.insert(state_.clips[i].id);
        state_.anchor=state_.clips[a].id;
    } else {
        if (!toggle) state_.selected={id};
        else if (state_.selected.contains(id)) state_.selected.erase(id);
        else state_.selected.insert(id);
        state_.anchor=id;
    }
}
bool Model::split(double position) {
    if (!std::isfinite(position)) return false;
    for (size_t i=0;i<state_.clips.size();++i) {
        const auto original=state_.clips[i];
        if (!(original.start.seconds()<position && position<end(original).seconds())) continue;
        const double sourcePosition=edges_[original.range.first].seconds()+position-original.start.seconds();
        auto boundary=std::upper_bound(edges_.begin()+original.range.first,edges_.begin()+original.range.end,
            sourcePosition+1e-6,[](double value,Time edge){return value<edge.seconds();});
        size_t cut=size_t(boundary-edges_.begin()-1);
        if (cut<=original.range.first || cut>=original.range.end) return false;
        Clip left=original,right=original;
        left.range.end=cut; left.rightReserve.insert(left.rightReserve.begin(),{cut,original.range.end});
        right.id=state_.nextId; right.range.first=cut;
        right.start=original.start+(edges_[cut]-edges_[original.range.first]);
        right.leftReserve.push_back({original.range.first,cut});
        remember(); ++state_.nextId;
        state_.clips[i]=std::move(left); state_.clips.insert(state_.clips.begin()+i+1,std::move(right));
        state_.selected={state_.clips[i+1].id}; state_.anchor=state_.clips[i+1].id; return true;
    }
    return false;
}
bool Model::erase() {
    if (state_.selected.empty()) return false;
    remember();
    std::erase_if(state_.clips,[&](const Clip& clip){return state_.selected.contains(clip.id);});
    state_.selected.clear(); state_.anchor.reset();
    if (state_.clips.empty()) state_.extent={};
    return true;
}
bool Model::removeGap(size_t index) {
    auto intervals=gaps(); if(index>=intervals.size()) return false;
    auto [start,finish]=intervals[index]; auto amount=finish-start;
    State candidate=state_;
    for(auto& clip:candidate.clips) if (!(clip.start<finish)) clip.start=clip.start-amount;
    candidate.extent=candidate.extent-amount;
    remember(); state_=std::move(candidate); return true;
}
bool Model::undo() {
    if(undo_.empty())return false;redo_.push_back(state_);state_=undo_.back();undo_.pop_back();
    state_.anchor.reset();for(const auto& c:state_.clips)if(state_.selected.contains(c.id)){state_.anchor=c.id;break;}return true;
}
bool Model::redo() {
    if(redo_.empty())return false;undo_.push_back(state_);state_=redo_.back();redo_.pop_back();
    state_.anchor.reset();for(const auto& c:state_.clips)if(state_.selected.contains(c.id)){state_.anchor=c.id;break;}return true;
}
bool Model::dirty() const { return state_.clips!=initial_.clips || !(state_.extent==initial_.extent); }
double Model::snap(double position) const {
    position=std::clamp(position,0.,state_.extent.seconds());
    for(const auto& clip:state_.clips) {
        if(position<clip.start.seconds() || position>=end(clip).seconds()) continue;
        double target=edges_[clip.range.first].seconds()+position-clip.start.seconds();
        auto it=std::upper_bound(edges_.begin()+clip.range.first,edges_.begin()+clip.range.end,target+1e-9,
            [](double value,Time edge){return value<edge.seconds();});
        if(it!=edges_.begin()+clip.range.first)--it;
        return clip.start.seconds()+(*it-edges_[clip.range.first]).seconds();
    }
    for(auto [a,b]:gaps())if(position>=a.seconds()&&position<b.seconds())
        return a.seconds()+std::max(0.,std::floor((position-a.seconds())*fps_+1e-6))/fps_;
    return position;
}
double Model::step(double position,int direction) const {
    if(state_.clips.empty())return 0.;
    position=snap(position);
    std::optional<double> candidate;
    auto choose=[&](double stamp) {
        if(direction>0) {if(stamp>position+1e-6&&(!candidate||stamp<*candidate))candidate=stamp;}
        else if(stamp<position-1e-6&&(!candidate||stamp>*candidate))candidate=stamp;
    };
    if(direction>0) {
        for(const auto& clip:state_.clips) {
            double target=edges_[clip.range.first].seconds()+position-clip.start.seconds();
            auto it=std::upper_bound(edges_.begin()+clip.range.first,edges_.begin()+clip.range.end,target+1e-9,
                [](double value,Time edge){return value<edge.seconds();});
            if(it!=edges_.begin()+clip.range.end)choose((clip.start+*it-edges_[clip.range.first]).seconds());
        }
    } else for(auto c=state_.clips.rbegin();c!=state_.clips.rend();++c) {
        double target=edges_[c->range.first].seconds()+position-c->start.seconds();
        auto it=std::lower_bound(edges_.begin()+c->range.first,edges_.begin()+c->range.end,target-1e-9,
            [](Time edge,double value){return edge.seconds()<value;});
        if(it!=edges_.begin()+c->range.first)choose((c->start+*--it-edges_[c->range.first]).seconds());
    }
    for(auto [a,b]:gaps()) {
        double start=a.seconds(),finish=b.seconds();
        double last=std::ceil((finish-start)*fps_-.00001)-1;
        double n=direction>0?std::max(0.,std::floor((position-start)*fps_+1e-6)+1):std::min(last,std::ceil((position-start)*fps_-1e-6)-1);
        if(n>=0&&n<=last)choose(start+n/fps_);
    }
    if(candidate)return *candidate;
    return direction>0?step(state_.extent.seconds(),-1):0.;
}
std::optional<std::pair<double,double>> Model::selectionWindow() const {
    std::optional<std::pair<double,double>> result;
    for(const auto& clip:state_.clips) if(state_.selected.contains(clip.id)) {
        if(!result)result={{clip.start.seconds(),end(clip).seconds()}};
        else result->second=end(clip).seconds();
    }
    return result;
}
}
