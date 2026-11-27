#include "timeline.h"
#include <algorithm>
#include <cmath>
#include <intrin.h>
#include <limits>
#include <map>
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
    auto& edges_ = grids_.emplace_back();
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
Time Model::length(const Clip& clip) const {
    if (!clip.children.empty()) return end(clip.children.back());
    const auto& grid = edges(clip);
    return grid.at(clip.range.end) - grid.at(clip.range.first);
}
void Model::appendParts(const Clip& clip, Time offset, std::vector<Layer>& parents,
                        std::vector<Part>& result) const {
    const Time start = offset + clip.start;
    const Time finish = start + length(clip);
    if (clip.children.empty()) {
        const auto& grid = edges(clip);
        result.push_back({start, finish, grid[clip.range.first], grid[clip.range.end],
                          clip.range, clip.id, clip.source, parents, clip.fades});
        return;
    }
    parents.push_back({start, finish, clip.id, clip.fades});
    for (const auto& child : clip.children) appendParts(child, start, parents, result);
    parents.pop_back();
}
std::vector<Part> Model::parts() const {
    std::vector<Part> result;
    std::vector<Layer> parents;
    for (const auto& clip : state_.clips) appendParts(clip, {}, parents, result);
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
bool Model::valid(const std::vector<Clip>& clips) const {
    for (size_t i = 1; i < clips.size(); ++i) {
        if (!(clips[i-1].start < clips[i].start) || !(end(clips[i-1]) < end(clips[i])))
            return false;
        if (i >= 2 && clips[i].start < end(clips[i-2]))
            return false;
    }
    // A nested crossfade can need more readers than the two visible clips.
    if (std::ranges::none_of(clips, [](const Clip& clip) { return !clip.children.empty(); })) return true;
    std::vector<Part> parts;
    std::vector<Layer> parents;
    for (const auto& clip : clips) appendParts(clip, {}, parents, parts);
    std::map<Time, int> changes;
    for (const auto& part : parts) {
        ++changes[part.start];
        --changes[part.end];
    }
    int active = 0;
    for (const auto& [time, change] : changes) {
        active += change;
        if (active > int(maxActiveParts)) return false;
    }
    return true;
}
void Model::append(std::vector<Time> grid) {
    State candidate = state_;
    const Time finish = candidate.extent + grid.back();
    candidate.clips.push_back({candidate.nextId++, candidate.extent, {0, grid.size()-1}, {}, {}, grids_.size()});
    candidate.extent = finish;
    candidate.anchor = candidate.clips.back().id;
    candidate.selected = {*candidate.anchor};
    grids_.reserve(grids_.size() + 1);
    remember();
    grids_.push_back(std::move(grid));
    state_ = std::move(candidate);
}
bool Model::move(size_t index, double position) {
    if (index >= state_.clips.size() || !std::isfinite(position) || position > 1e9) return false;
    State candidate = state_;
    auto& clip = candidate.clips[index];
    Time target(int64_t(std::nearbyint(std::max(0., position) * 1e6)), 1000000);
    for (const auto& other : state_.clips) {
        if (other.id == clip.id) continue;
        for (auto edge : {other.start, end(other)}) {
            if (std::abs(position - edge.seconds()) < 1e-7) target = edge;
        }
    }
    if (target == clip.start) return false;
    clip.start = target;
    candidate.anchor = clip.id;
    candidate.selected = {clip.id};
    std::sort(candidate.clips.begin(), candidate.clips.end(), [](const Clip& a, const Clip& b) {
        return a.start < b.start;
    });
    if (!valid(candidate.clips)) return false;
    candidate.extent = end(candidate.clips.back());
    remember();
    state_ = std::move(candidate);
    return true;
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
const Clip* Model::singleSelection() const {
    if (state_.selected.size() != 1) return nullptr;
    const auto id = *state_.selected.begin();
    const auto clip = std::ranges::find(state_.clips, id, &Clip::id);
    return clip == state_.clips.end() ? nullptr : &*clip;
}
bool Model::canJoin() const {
    if (state_.selected.size() != 2) return false;
    const auto first = std::ranges::find_if(state_.clips, [&](const Clip& clip) {
        return state_.selected.contains(clip.id);
    });
    if (first == state_.clips.end()) return false;
    const auto second = std::next(first);
    return second != state_.clips.end() && state_.selected.contains(second->id)
        && !(end(*first) < second->start);
}
bool Model::join() {
    if (!canJoin()) return false;
    State candidate = state_;
    const auto first = std::ranges::find_if(candidate.clips, [&](const Clip& clip) {
        return candidate.selected.contains(clip.id);
    });
    const auto second = std::next(first);
    Clip joined;
    joined.id = candidate.nextId++;
    joined.start = first->start;
    joined.children.reserve(2);
    joined.children.push_back(std::move(*first));
    joined.children.push_back(std::move(*second));
    for (auto& child : joined.children) child.start = child.start - joined.start;
    candidate.selected = {joined.id};
    candidate.anchor = joined.id;
    *first = std::move(joined);
    candidate.clips.erase(second);
    if (!valid(candidate.clips)) return false;
    remember();
    state_ = std::move(candidate);
    return true;
}
void Model::limitFades(Clip& clip) const {
    const auto duration = length(clip);
    for (auto lane : {Lane::Video, Lane::Audio}) {
        auto& fades = clip.fades.forLane(lane);
        fades.in = std::min(fades.in, duration);
        fades.out = std::min(fades.out, duration);
    }
}
bool Model::setFades(Lane lane, std::optional<double> fadeIn, std::optional<double> fadeOut) {
    const auto* selected = singleSelection();
    if (!selected || (fadeIn && !std::isfinite(*fadeIn)) || (fadeOut && !std::isfinite(*fadeOut))) return false;
    const auto target = [&](double seconds) {
        const auto duration = length(*selected);
        if (seconds >= duration.seconds()) return duration;
        return std::min(duration, Time(int64_t(std::nearbyint(std::max(0.,seconds)*1e6)),1000000));
    };
    Fades fades = selected->fades.forLane(lane);
    if (fadeIn) fades.in = target(*fadeIn);
    if (fadeOut) fades.out = target(*fadeOut);
    if (selected->fades.forLane(lane) == fades) return false;
    const auto index = selected - state_.clips.data();
    remember();
    state_.clips[index].fades.forLane(lane) = fades;
    return true;
}
std::optional<std::pair<Clip,Clip>> Model::splitClip(const Clip& original, double position,
                                                   uint64_t& nextId) const {
    Clip left, right;
    if (original.children.empty()) {
        left = original;
        right = original;
        const auto& grid = edges(original);
        const double local = grid[original.range.first].seconds()+position-original.start.seconds();
        const auto boundary = std::upper_bound(grid.begin()+original.range.first, grid.begin()+original.range.end,
            local+1e-6, [](double value, Time edge) { return value < edge.seconds(); });
        if (boundary == grid.begin()+original.range.first+1 || boundary == grid.begin()+original.range.first)
            return std::nullopt;
        const auto cut = size_t(boundary-grid.begin()-1);
        left.range.end = cut;
        left.rightReserve.insert(left.rightReserve.begin(), {cut,original.range.end});
        right.range.first = cut;
        right.start = original.start+(grid[cut]-grid[original.range.first]);
        right.leftReserve.push_back({original.range.first,cut});
    } else {
        const double local = position-original.start.seconds();
        left.id = original.id;
        left.start = original.start;
        left.fades = right.fades = original.fades;
        for (size_t i = 0; i < original.children.size(); ++i) {
            const auto& child = original.children[i];
            if (i && local >= child.start.seconds()-1e-9 && local < end(original.children[i-1]).seconds()-1e-9)
                return std::nullopt;
            if (local >= end(child).seconds()-1e-9) {
                left.children.push_back(child);
            } else if (local <= child.start.seconds()+1e-9) {
                right.children.push_back(child);
            } else {
                auto halves = splitClip(child, local, nextId);
                if (!halves || (i && halves->second.start < end(original.children[i-1])))
                    return std::nullopt;
                left.children.push_back(std::move(halves->first));
                right.children.push_back(std::move(halves->second));
            }
        }
        if (left.children.empty() || right.children.empty()) return std::nullopt;
        const auto offset = right.children.front().start;
        right.start = original.start + offset;
        for (auto& child : right.children) child.start = child.start-offset;
    }
    right.id = nextId++;
    for (auto lane : {Lane::Video, Lane::Audio}) {
        left.fades.forLane(lane).out = {};
        right.fades.forLane(lane).in = {};
    }
    limitFades(left);
    limitFades(right);
    return std::pair{std::move(left), std::move(right)};
}
bool Model::split(double position) {
    if (!std::isfinite(position)) return false;
    for (size_t i = 1; i < state_.clips.size(); ++i) {
        if (position >= state_.clips[i].start.seconds() && position < end(state_.clips[i-1]).seconds())
            return false;
    }
    for (size_t i = 0; i < state_.clips.size(); ++i) {
        const auto& clip = state_.clips[i];
        if (!(clip.start.seconds()<position && position<end(clip).seconds())) continue;
        State candidate = state_;
        auto halves = splitClip(clip, position, candidate.nextId);
        if (!halves) return false;
        candidate.clips[i] = std::move(halves->first);
        candidate.clips.insert(candidate.clips.begin()+i+1,std::move(halves->second));
        if (!valid(candidate.clips)) return false;
        candidate.selected = {candidate.clips[i+1].id};
        candidate.anchor = candidate.clips[i+1].id;
        remember();
        state_ = std::move(candidate);
        return true;
    }
    return false;
}
std::optional<Clip> Model::trimCandidate(size_t index, Edge side, double position) const {
    if (index >= state_.clips.size() || !std::isfinite(position)) return std::nullopt;
    const auto& clip = state_.clips[index];
    Time minimum, maximum(INT64_MAX/2);
    if (side == Edge::Left && index && !(clip.start < end(state_.clips[index-1])))
        minimum = end(state_.clips[index-1]);
    if (side == Edge::Right && index+1 < state_.clips.size() && !(state_.clips[index+1].start < end(clip)))
        maximum = state_.clips[index+1].start;
    return trimClip(clip, side, position, {minimum}, {maximum});
}
std::optional<Clip> Model::trimClip(Clip clip, Edge side, double position, TrimLimit minimum, TrimLimit maximum) const {
    const bool left = side == Edge::Left;
    if (!clip.children.empty()) {
        const auto start = clip.start;
        for (auto& child : clip.children) child.start = start + child.start;
        auto& edge = left ? clip.children.front() : clip.children.back();
        // Keep the boundary of the internal transition fixed. Outer trims
        // use the same source grid and reserves as a trim of the edge child.
        if (clip.children.size() > 1) {
            if (left && !(maximum.time < clip.children[1].start))
                maximum = {clip.children[1].start,true};
            const auto precedingEnd = end(clip.children[clip.children.size()-2]);
            if (!left && !(precedingEnd < minimum.time))
                minimum = {precedingEnd,true};
        }
        auto candidate = trimClip(std::move(edge), side, position, minimum, maximum);
        if (!candidate) return std::nullopt;
        edge = std::move(*candidate);
        clip.start = clip.children.front().start;
        for (auto& child : clip.children) child.start = child.start-clip.start;
        limitFades(clip);
        return clip;
    }
    const auto& grid = edges(clip);
    const auto [first,last] = clip.range;
    const Time offset = clip.start-grid[first];
    const auto begin = grid.begin()+(left ? 0 : first+1);
    const auto end = grid.begin()+(left ? last : grid.size());
    const auto allowedFirst = std::partition_point(begin,end,[&](Time edge) {
        const auto time = offset+edge;
        return time < minimum.time || (minimum.exclusive && time == minimum.time);
    });
    const auto allowedEnd = std::partition_point(allowedFirst,end,[&](Time edge) {
        const auto time = offset+edge;
        return time < maximum.time || (!maximum.exclusive && time == maximum.time);
    });
    if (allowedFirst == allowedEnd) return std::nullopt;
    auto boundary = std::lower_bound(allowedFirst,allowedEnd,position,[&](Time t,double target) {
        return (offset+t).seconds()<target;
    });
    if (boundary == allowedEnd) --boundary;
    else if (boundary != allowedFirst &&
        position-(offset+boundary[-1]).seconds() <= (offset+*boundary).seconds()-position) --boundary;
    const auto edge = size_t(boundary-grid.begin());
    if (edge == (left ? first : last)) return clip;

    const size_t earliest = clip.leftReserve.empty() ? first : clip.leftReserve.front().first;
    const size_t latest = clip.rightReserve.empty() ? last : clip.rightReserve.back().end;
    const size_t sourceEnd = grid.size()-1;
    if (left) {
        clip.start = offset+grid[edge];
        clip.range.first = edge;
        clip.leftReserve.clear();
        if (edge != 0) clip.leftReserve.push_back({0,edge});
        if (latest < sourceEnd) clip.rightReserve.push_back({latest,sourceEnd});
    } else {
        clip.range.end = edge;
        clip.rightReserve.clear();
        if (edge < sourceEnd) clip.rightReserve.push_back({edge,sourceEnd});
        if (earliest != 0) clip.leftReserve.insert(clip.leftReserve.begin(),{0,earliest});
    }
    limitFades(clip);
    return clip;
}
bool Model::trim(size_t index, Edge side, double position) {
    auto clip = trimCandidate(index, side, position);
    if (!clip || *clip == state_.clips[index]) return false;

    State candidate = state_;
    candidate.clips[index] = std::move(*clip);
    if (!valid(candidate.clips)) return false;
    candidate.extent = end(candidate.clips.back());
    const auto id = candidate.clips[index].id;
    if (!candidate.selected.contains(id)) {
        candidate.selected = {id};
        candidate.anchor = id;
    }
    remember();
    state_ = std::move(candidate);
    return true;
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
    std::optional<double> occupied;
    const auto pieces = parts();
    for (const auto& part : pieces) {
        if (position < part.start.seconds() || position >= part.end.seconds()) continue;
        const auto& grid = grids_[part.source];
        const double target = part.sourceStart.seconds()+position-part.start.seconds();
        auto it = std::upper_bound(grid.begin()+part.range.first,grid.begin()+part.range.end,target+1e-9,
            [](double value,Time edge) { return value<edge.seconds(); });
        if (it != grid.begin()+part.range.first) --it;
        const double stamp = (part.start+*it-part.sourceStart).seconds();
        occupied = std::max(occupied.value_or(stamp),stamp);
    }
    if (occupied) {
        for (const auto& part : pieces)
            if (part.end.seconds() <= position) *occupied = std::max(*occupied,part.end.seconds());
        return *occupied;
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
    const auto pieces = parts();
    for (const auto& part : pieces) {
        const auto& grid = grids_[part.source];
        const auto first = grid.begin()+part.range.first, last = grid.begin()+part.range.end;
        const double target = part.sourceStart.seconds()+position-part.start.seconds();
        if (direction > 0) {
            const auto it = std::upper_bound(first,last,target+1e-9,
                [](double value,Time edge) { return value < edge.seconds(); });
            if (it != last) choose((part.start+*it-part.sourceStart).seconds());
        } else {
            const auto it = std::lower_bound(first,last,target-1e-9,
                [](Time edge,double value) { return edge.seconds() < value; });
            if (it != first) choose((part.start+it[-1]-part.sourceStart).seconds());
        }
    }
    for(auto [a,b]:gaps()) {
        double start=a.seconds(),finish=b.seconds();
        double last=std::ceil((finish-start)*fps_-.00001)-1;
        double n=direction>0?std::max(0.,std::floor((position-start)*fps_+1e-6)+1):std::min(last,std::ceil((position-start)*fps_-1e-6)-1);
        if(n>=0&&n<=last)choose(start+n/fps_);
    }
    const auto gaps_ = gaps();
    for (const auto& part : pieces) {
        const auto finish = part.end;
        if (finish < state_.extent && std::ranges::none_of(gaps_, [&](const auto& gap) {
            return gap.first == finish;
        })) choose(finish.seconds());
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
