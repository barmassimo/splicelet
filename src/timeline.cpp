#include "timeline.h"
#include <algorithm>
#include <cmath>
#include <intrin.h>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <ranges>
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
Model::Model(double fps, std::vector<std::vector<Time>> grids, std::vector<size_t> sourceOrder, State state)
    : grids_(std::move(grids)), sourceOrder_(std::move(sourceOrder)), state_(std::move(state)), fps_(fps) {
    const auto invalid = [] { throw std::runtime_error("Invalid project timeline."); };
    const std::set<size_t> visible(sourceOrder_.begin(), sourceOrder_.end());
    if (visible.size() != sourceOrder_.size()) invalid();
    for (auto source : visible)
        if (source >= grids_.size() || grids_[source].size() < 2) invalid();
    for (const auto& marker : state_.markers)
        if (!visible.contains(marker.source) || !std::isfinite(marker.position) ||
            marker.position < 0 || marker.position >= sourceDuration(marker.source).seconds()) invalid();
    std::set<uint64_t> ids;
    const auto validateClip = [&](const auto& visit, const Clip& clip) -> void {
        if (clip.start < Time{} || clip.id >= state_.nextId || !ids.insert(clip.id).second) invalid();
        if (clip.children.empty()) {
            if (!visible.contains(clip.source)) invalid();
            const auto validateRange = [&](Range range) {
                if (range.first >= range.end || range.end >= edges(clip).size()) invalid();
            };
            validateRange(clip.range);
            for (auto range : clip.leftReserve) validateRange(range);
            for (auto range : clip.rightReserve) validateRange(range);
            if ((!clip.leftReserve.empty() && clip.leftReserve.front().first > clip.range.first) ||
                (!clip.rightReserve.empty() && clip.rightReserve.back().end < clip.range.end)) invalid();
        } else {
            if (clip.children.front().start != Time{}) invalid();
            for (const auto& child : clip.children) visit(visit,child);
            for (size_t i = 1; i < clip.children.size(); ++i)
                if (end(clip.children[i-1]) < clip.children[i].start) invalid();
            if (!valid(clip.children)) invalid();
        }
        const auto duration = length(clip);
        for (auto lane : {Lane::Video, Lane::Audio}) {
            const auto& fades = clip.fades.forLane(lane);
            if (fades.in < Time{} || duration < fades.in || fades.out < Time{} || duration < fades.out)
                invalid();
        }
    };
    for (auto lane : {Lane::Video, Lane::Audio}) {
        if (lane == Lane::Audio && state_.linked()) break;
        const auto& clips = state_.forLane(lane);
        for (const auto& clip : clips) validateClip(validateClip,clip);
        if (!valid(clips) || state_.extent < laneEnd(state_,lane)) invalid();
    }
    if (state_.nextId == 0 || state_.nextId == UINT64_MAX ||
        (!state_.hasClips() && state_.extent != Time{})) invalid();
    markSaved();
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
std::vector<Part> Model::parts(Lane lane) const {
    std::vector<Part> result;
    std::vector<Layer> parents;
    for (const auto& clip : state_.forLane(lane)) appendParts(clip, {}, parents, result);
    return result;
}
std::vector<Part> Model::parts(const Clip& clip) const {
    std::vector<Part> result;
    std::vector<Layer> parents;
    appendParts(clip, {}, parents, result);
    return result;
}
std::vector<std::pair<Time,Time>> Model::gaps(Lane lane) const {
    std::vector<std::pair<Time,Time>> result;
    Time cursor;
    for (const auto& clip:state_.forLane(lane)) {
        if (cursor<clip.start) result.emplace_back(cursor,clip.start);
        cursor=end(clip);
    }
    if (cursor<state_.extent) result.emplace_back(cursor,state_.extent);
    return result;
}
bool Model::valid(std::span<const Clip> clips, const Clip* original, const Clip* replacement) const {
    const auto candidate = clips | std::views::transform([&](const Clip& clip) -> const Clip& {
        return &clip == original ? *replacement : clip;
    });
    for (size_t i = 1; i < candidate.size(); ++i) {
        if (!(candidate[i-1].start < candidate[i].start) || !(end(candidate[i-1]) < end(candidate[i])))
            return false;
        if (i >= 2 && candidate[i].start < end(candidate[i-2]))
            return false;
    }
    // A nested crossfade can need more readers than the two visible clips.
    if (std::ranges::none_of(candidate, [](const Clip& clip) { return !clip.children.empty(); })) return true;
    std::vector<Part> parts;
    std::vector<Layer> parents;
    for (const auto& clip : candidate) appendParts(clip, {}, parents, parts);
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
Time Model::laneEnd(const State& state, Lane lane) const {
    const auto& clips = state.forLane(lane);
    return clips.empty() ? Time{} : end(clips.back());
}
bool Model::unlink() {
    if (!state_.linked()) return false;
    State candidate = state_;
    candidate.audioClips = candidate.clips;
    for (auto& clip : *candidate.audioClips) {
        const auto old = clip.id;
        assignIds(clip,candidate.nextId);
        if (candidate.active == Lane::Audio && candidate.selected.erase(old))
            candidate.selected.insert(clip.id);
        if (candidate.active == Lane::Audio && candidate.anchor == old)
            candidate.audioAnchor = clip.id;
    }
    if (candidate.active == Lane::Audio) candidate.anchor.reset();
    remember();
    state_ = std::move(candidate);
    return true;
}
size_t Model::addSource(std::vector<Time> grid) {
    const auto source = grids_.size();
    grids_.reserve(source + 1);
    sourceOrder_.push_back(source);
    grids_.push_back(std::move(grid));
    return source;
}
bool Model::reorderSource(size_t source, size_t target) {
    const auto from = std::ranges::find(sourceOrder_,source);
    const auto to = std::ranges::find(sourceOrder_,target);
    if (from == sourceOrder_.end() || to == sourceOrder_.end() || from == to) return false;
    if (from < to) std::rotate(from,from+1,to+1);
    else std::rotate(to,from,from+1);
    return true;
}
bool Model::removeSource(size_t source) {
    const auto entry = std::ranges::find(sourceOrder_,source);
    if (entry == sourceOrder_.end()) return false;
    const auto uses = [source](const auto& self, const Clip& clip) -> bool {
        if (clip.children.empty()) return clip.source == source;
        return std::ranges::any_of(clip.children,[&](const Clip& child) { return self(self,child); });
    };
    for (auto lane : {Lane::Video,Lane::Audio}) {
        if (lane == Lane::Audio && state_.linked()) break;
        if (std::ranges::any_of(state_.forLane(lane),[&](const Clip& clip) { return uses(uses,clip); }))
            return false;
    }
    undo_.emplace_back(SourceRemoval{source,size_t(entry-sourceOrder_.begin())});
    redo_.clear();
    sourceOrder_.erase(entry);
    return true;
}
bool Model::place(size_t source, std::optional<double> position, Lane lane) {
    if (std::ranges::find(sourceOrder_,source) == sourceOrder_.end()) return false;
    Time start = state_.extent;
    if (position) {
        if (!std::isfinite(*position) || *position < 0 || *position > 1e9) return false;
        start = Time(int64_t(std::nearbyint(*position * 1e6)),1000000);
        double closest = 1e-7;
        const auto useExactEdge = [&](Time edge) {
            const double distance = std::abs(*position-edge.seconds());
            if (distance < closest) {
                start = edge;
                closest = distance;
            }
        };
        useExactEdge(state_.extent);
        for (auto side : {Lane::Video,Lane::Audio}) {
            if (side == Lane::Audio && state_.linked()) break;
            for (const auto& clip : state_.forLane(side)) {
                useExactEdge(clip.start);
                useExactEdge(end(clip));
            }
        }
    }
    State candidate = state_;
    candidate.active = lane;
    candidate.anchor.reset();
    candidate.audioAnchor.reset();
    const Range range{0,grids_[source].size()-1};
    for (auto side : {Lane::Video,Lane::Audio}) {
        if (side == Lane::Audio && candidate.linked()) break;
        auto& clips = candidate.forLane(side);
        const auto at = std::ranges::lower_bound(clips,start,std::less<>{},&Clip::start);
        const auto id = candidate.nextId++;
        clips.insert(at,{id,start,range,{},{},source});
        if (!valid(clips)) return false;
        if (candidate.linked() || side == lane) {
            candidate.anchorFor(side) = id;
            candidate.selected = {id};
        }
    }
    candidate.extent = std::max(candidate.extent,start+sourceDuration(source));
    remember();
    state_ = std::move(candidate);
    return true;
}
bool Model::move(size_t index, double position, Lane lane, bool copying) {
    const auto& clips = state_.forLane(lane);
    if (index >= clips.size() || !std::isfinite(position) || position > 1e9) return false;
    const auto& anchor = clips[index];
    const auto anchorId = anchor.id;
    const std::set<uint64_t> moving = state_.selected.contains(anchorId) ? state_.selected
                                                                         : std::set{anchorId};
    Time target(int64_t(std::nearbyint(std::max(0., position) * 1e6)), 1000000);
    const auto lanes = {Lane::Video,Lane::Audio};
    Time earliest = anchor.start;
    std::vector<Time> movingEdges, fixedEdges{{},state_.extent};
    for (auto side : lanes) {
        if (side == Lane::Audio && state_.linked()) break;
        for (const auto& clip : state_.forLane(side)) {
            if (moving.contains(clip.id)) {
                earliest = std::min(earliest,clip.start);
                movingEdges.push_back(clip.start-anchor.start);
                movingEdges.push_back(end(clip)-anchor.start);
            }
            if (copying || !moving.contains(clip.id)) {
                fixedEdges.push_back(clip.start);
                fixedEdges.push_back(end(clip));
            }
        }
    }
    // Recover the exact rational offset when the timeline snapped a group edge.
    double closest = 1e-7;
    for (const auto edge : fixedEdges) {
        for (const auto offset : movingEdges) {
            const double distance = std::abs(position+offset.seconds()-edge.seconds());
            if (distance < closest) {
                target = edge-offset;
                closest = distance;
            }
        }
    }
    const Time delta = std::max(Time{}-earliest,target-anchor.start);
    if (delta == Time{}) return false;

    State candidate = state_;
    candidate.active = lane;
    candidate.selected = moving;
    if (copying) candidate.selected.clear();
    if (copying || !state_.selected.contains(anchorId)) {
        candidate.anchor.reset();
        candidate.audioAnchor.reset();
    }
    if (!copying) candidate.anchorFor(lane) = anchorId;
    for (auto side : lanes) {
        if (side == Lane::Audio && candidate.linked()) break;
        auto& laneClips = candidate.forLane(side);
        const auto first = std::ranges::find_if(laneClips,[&](const Clip& clip) {
            return moving.contains(clip.id);
        });
        if (first == laneClips.end()) continue;
        const auto after = std::find_if(first,laneClips.end(),[&](const Clip& clip) {
            return !moving.contains(clip.id);
        });
        if (std::any_of(after,laneClips.end(),[&](const Clip& clip) { return moving.contains(clip.id); }))
            return false;
        const auto start = first->start + delta;
        const auto finish = end(after[-1]) + delta;
        if (std::ranges::any_of(laneClips,[&](const Clip& clip) {
            return (copying || !moving.contains(clip.id)) && !(clip.start < start) && !(finish < end(clip));
        })) return false;
        if (copying) {
            std::vector<Clip> copies(first,after);
            for (auto& clip : copies) {
                clip.start = clip.start+delta;
                assignIds(clip,candidate.nextId);
                candidate.selected.insert(clip.id);
            }
            candidate.anchorFor(side) = copies.front().id;
            laneClips.insert(laneClips.end(),std::make_move_iterator(copies.begin()),std::make_move_iterator(copies.end()));
        } else {
            for (auto clip = first; clip != after; ++clip) clip->start = clip->start+delta;
        }
        std::ranges::sort(laneClips,[](const Clip& a,const Clip& b) { return a.start < b.start; });
        if (!valid(laneClips)) return false;
    }
    candidate.extent = std::max(laneEnd(candidate,Lane::Video),laneEnd(candidate,Lane::Audio));
    if (copying) candidate.extent = std::max(state_.extent,candidate.extent);
    remember();
    state_ = std::move(candidate);
    return true;
}
void Model::assignIds(Clip& clip, uint64_t& nextId) {
    if (nextId >= UINT64_MAX-1) throw std::overflow_error("No clip IDs are available.");
    clip.id = nextId++;
    for (auto& child : clip.children) assignIds(child,nextId);
}
void Model::extendStart(State& state, Time amount) const {
    for (auto& clip : state.clips) clip.start = clip.start+amount;
    if (state.audioClips)
        for (auto& clip : *state.audioClips) clip.start = clip.start+amount;
    state.extent = state.extent+amount;
    state.leadingShift = state.leadingShift+amount;
}
bool Model::addSpace(Edge side, Time amount) {
    if (!state_.hasClips() || !(Time{} < amount)) return false;
    State candidate = state_;
    if (side == Edge::Left) extendStart(candidate,amount);
    else candidate.extent = candidate.extent+amount;
    remember();
    state_ = std::move(candidate);
    return true;
}
bool Model::duplicate(double position) {
    if (!std::isfinite(position) || state_.selected.size() > 1) return false;
    const auto& clips = state_.forLane(state_.active);
    const auto selected = std::ranges::find_if(clips,[&](const Clip& clip) {
        return state_.selected.empty() ? clip.start.seconds() <= position && position < end(clip).seconds()
                                       : state_.selected.contains(clip.id);
    });
    if (selected == clips.end()) return false;
    const auto index = size_t(selected-clips.begin());
    const Time duration = length(*selected);
    const Time right = end(*selected);
    size_t insertion = index+1;
    Time start = right;
    if (insertion < clips.size() && clips[insertion].start < right+duration) {
        const Time left = selected->start-duration;
        if (index && left < end(clips[index-1])) return false;
        insertion = index;
        start = left;
    }

    State candidate = state_;
    Clip copy = *selected;
    assignIds(copy,candidate.nextId);
    if (start < Time{}) {
        extendStart(candidate,Time{}-start);
        start = {};
    }
    copy.start = start;
    candidate.extent = std::max(candidate.extent,end(copy));
    candidate.selected = {copy.id};
    candidate.anchor.reset();
    candidate.audioAnchor.reset();
    candidate.anchorFor(candidate.active) = copy.id;
    auto& target = candidate.forLane(candidate.active);
    target.insert(target.begin()+insertion,std::move(copy));
    if (!valid(target)) return false;
    remember();
    state_ = std::move(candidate);
    return true;
}
bool Model::rename(uint64_t id, std::string name) {
    for (auto lane : {Lane::Video,Lane::Audio}) {
        if (lane == Lane::Audio && state_.linked()) break;
        auto& clips = state_.forLane(lane);
        const auto clip = std::ranges::find(clips,id,&Clip::id);
        if (clip == clips.end()) continue;
        if (clip->name == name) return false;
        remember();
        clip->name = std::move(name);
        return true;
    }
    return false;
}
bool Model::setMarker(size_t index, std::optional<Marker> marker) {
    auto& markers = state_.markers;
    if (index > markers.size() || (!marker && index == markers.size())) return false;
    if (marker) {
        if (marker->source >= grids_.size() || grids_[marker->source].empty() ||
            !std::isfinite(marker->position) || marker->position < 0 ||
            marker->position >= sourceDuration(marker->source).seconds()) return false;
        if (index < markers.size() && markers[index] == *marker) return false;
        for (size_t i = 0; i < markers.size(); ++i)
            if (i != index && markers[i].source == marker->source &&
                std::abs(markers[i].position - marker->position) < 1e-9) return false;
    }
    remember();
    if (!marker) markers.erase(markers.begin() + index);
    else if (index == markers.size()) markers.push_back(std::move(*marker));
    else markers[index] = std::move(*marker);
    return true;
}
void Model::remember() { undo_.push_back(state_); redo_.clear(); }
void Model::select(size_t index,bool toggle,bool extend,Lane lane) {
    const auto& clips = state_.forLane(lane);
    if (index >= clips.size()) return;
    state_.active = lane;
    auto& anchor = state_.anchorFor(lane);
    const auto id = clips[index].id;
    if (!toggle) {
        const auto other = lane == Lane::Video ? Lane::Audio : Lane::Video;
        if (!state_.linked()) {
            for (const auto& clip : state_.forLane(other)) state_.selected.erase(clip.id);
            state_.anchorFor(other).reset();
        }
    }
    if (extend) {
        auto start = std::ranges::find_if(clips,[&](const Clip& clip) {
            return clip.id == anchor && state_.selected.contains(clip.id);
        });
        if (start == clips.end()) start = std::ranges::find_if(clips,[&](const Clip& clip) {
            return state_.selected.contains(clip.id);
        });
        const auto first = start == clips.end() ? index : size_t(start-clips.begin());
        if (!toggle) state_.selected.clear();
        for (size_t i = std::min(first,index); i <= std::max(first,index); ++i) state_.selected.insert(clips[i].id);
        anchor = clips[first].id;
    } else {
        if (!toggle) state_.selected = {id};
        else if (!state_.selected.erase(id)) state_.selected.insert(id);
        anchor = id;
    }
    if (!state_.linked() && !state_.selected.empty() && std::ranges::none_of(clips,[&](const Clip& clip) {
        return state_.selected.contains(clip.id);
    })) state_.active = lane == Lane::Video ? Lane::Audio : Lane::Video;
}
void Model::selectClips(const std::set<uint64_t>& ids, Lane lane) {
    state_.selected.clear();
    state_.active = lane;
    for (auto side : {Lane::Video, Lane::Audio}) {
        if (side == Lane::Audio && state_.linked()) break;
        auto& anchor = state_.anchorFor(side);
        anchor.reset();
        for (const auto& clip : state_.forLane(side)) {
            if (!ids.contains(clip.id)) continue;
            state_.selected.insert(clip.id);
            if (!anchor) anchor = clip.id;
        }
    }
    if (!state_.linked() && !state_.anchorFor(lane) && !state_.selected.empty())
        state_.active = lane == Lane::Video ? Lane::Audio : Lane::Video;
}
const Clip* Model::singleSelection() const {
    if (state_.selected.size() != 1) return nullptr;
    const auto& clips = state_.forLane(state_.active);
    const auto clip = std::ranges::find(clips,*state_.selected.begin(),&Clip::id);
    return clip == clips.end() ? nullptr : &*clip;
}
std::optional<size_t> Model::firstJoinIndex() const {
    const auto count = std::ssize(state_.selected);
    if (count < 2 || UINT64_MAX - state_.nextId < uint64_t(count)) return std::nullopt;
    const auto& clips = state_.forLane(state_.active);
    const auto first = std::ranges::find_if(clips, [&](const Clip& clip) {
        return state_.selected.contains(clip.id);
    });
    if (clips.end() - first < count) return std::nullopt;
    const auto last = first + count;
    for (auto next = first + 1; next != last; ++next) {
        if (!state_.selected.contains(next->id) || end(*(next - 1)) < next->start)
            return std::nullopt;
    }
    return size_t(first - clips.begin());
}
bool Model::canJoin() const {
    return firstJoinIndex().has_value();
}
bool Model::join() {
    const auto index = firstJoinIndex();
    if (!index) return false;
    State candidate = state_;
    auto& clips = candidate.forLane(candidate.active);
    const auto first = clips.begin() + *index;
    const auto last = first + std::ssize(candidate.selected);
    Clip joined = std::move(*first);
    for (auto next = first + 1; next != last; ++next) {
        // Keep the same nesting as repeated two-clip joins, with a single history entry.
        Clip pair;
        pair.id = candidate.nextId++;
        pair.start = joined.start;
        pair.name = joined.name;
        pair.children.reserve(2);
        joined.start = Time{};
        next->start = next->start - pair.start;
        pair.children.push_back(std::move(joined));
        pair.children.push_back(std::move(*next));
        joined = std::move(pair);
    }
    candidate.selected = {joined.id};
    candidate.anchorFor(candidate.active) = joined.id;
    *first = std::move(joined);
    clips.erase(first + 1, last);
    if (!valid(clips)) return false;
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
    if (!selected || (!state_.linked() && state_.active != lane) || (fadeIn && !std::isfinite(*fadeIn)) || (fadeOut && !std::isfinite(*fadeOut))) return false;
    const auto target = [&](double seconds) {
        const auto duration = length(*selected);
        if (seconds >= duration.seconds()) return duration;
        return std::min(duration, Time(int64_t(std::nearbyint(std::max(0.,seconds)*1e6)),1000000));
    };
    Fades fades = selected->fades.forLane(lane);
    if (fadeIn) fades.in = target(*fadeIn);
    if (fadeOut) fades.out = target(*fadeOut);
    if (selected->fades.forLane(lane) == fades) return false;
    auto& clips = state_.forLane(lane);
    const auto index = selected - clips.data();
    remember();
    clips[index].fades.forLane(lane) = fades;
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
        left.name = right.name = original.name;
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
    const auto& clips = state_.forLane(state_.active);
    for (size_t i = 1; i < clips.size(); ++i) {
        if (position >= clips[i].start.seconds() && position < end(clips[i-1]).seconds())
            return false;
    }
    for (size_t i = 0; i < clips.size(); ++i) {
        const auto& clip = clips[i];
        if (!(clip.start.seconds()<position && position<end(clip).seconds())) continue;
        State candidate = state_;
        auto halves = splitClip(clip, position, candidate.nextId);
        if (!halves) return false;
        auto& edited = candidate.forLane(candidate.active);
        edited[i] = std::move(halves->first);
        edited.insert(edited.begin()+i+1,std::move(halves->second));
        if (!valid(edited)) return false;
        for (const auto& item : clips) candidate.selected.erase(item.id);
        candidate.selected.insert(edited[i+1].id);
        candidate.anchorFor(candidate.active) = edited[i+1].id;
        remember();
        state_ = std::move(candidate);
        return true;
    }
    return false;
}
std::optional<Clip> Model::trimCandidate(size_t index, Edge side, double position, Lane lane) const {
    const auto& clips = state_.forLane(lane);
    if (index >= clips.size() || !std::isfinite(position)) return std::nullopt;
    const auto& clip = clips[index];
    auto candidate = trimClip(clip, side, position, {Time{}}, {Time(INT64_MAX/2)});
    if (!candidate || *candidate == clip) return candidate;
    // Ordering and triple overlaps can only change within two neighbors of the trim.
    const size_t first = index - std::min(index, size_t{2});
    const size_t pastLast = index + std::min(clips.size() - index, size_t{3});
    const auto neighbors = std::span(clips).subspan(first, pastLast - first);
    if (!valid(neighbors, &clip, &*candidate)) return clip;
    return candidate;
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
bool Model::trim(size_t index, Edge side, double position, Lane lane) {
    auto clip = trimCandidate(index,side,position,lane);
    if (!clip || *clip == state_.forLane(lane)[index]) return false;
    State candidate = state_;
    auto& clips = candidate.forLane(lane);
    clips[index] = std::move(*clip);
    candidate.extent = std::max(laneEnd(candidate,Lane::Video),laneEnd(candidate,Lane::Audio));
    candidate.active = lane;
    if (!candidate.linked() && state_.active != lane) {
        const auto other = lane == Lane::Video ? Lane::Audio : Lane::Video;
        for (const auto& item : candidate.forLane(other)) candidate.selected.erase(item.id);
        candidate.anchorFor(other).reset();
    }
    if (!candidate.selected.contains(clips[index].id)) {
        for (const auto& item : clips) candidate.selected.erase(item.id);
        candidate.selected.insert(clips[index].id);
        candidate.anchorFor(lane) = clips[index].id;
    }
    remember();
    state_ = std::move(candidate);
    return true;
}
bool Model::erase() {
    if (state_.selected.empty()) return false;
    remember();
    const auto selected = [&](const Clip& clip) { return state_.selected.contains(clip.id); };
    std::erase_if(state_.clips,selected);
    if (state_.audioClips) std::erase_if(*state_.audioClips,selected);
    state_.selected.clear();
    state_.anchor.reset();
    state_.audioAnchor.reset();
    if (!state_.hasClips()) {
        state_.extent = {};
        state_.leadingShift = {};
    }
    return true;
}
bool Model::removeGap(size_t index, Lane lane) {
    const auto intervals = gaps(lane);
    if (index >= intervals.size()) return false;
    const auto [start,finish] = intervals[index];
    const auto amount = finish-start;
    State candidate = state_;
    for (auto& clip : candidate.forLane(lane)) {
        if (!(clip.start < finish)) clip.start = clip.start-amount;
    }
    const auto other = lane == Lane::Video ? Lane::Audio : Lane::Video;
    candidate.extent = candidate.linked() ? candidate.extent-amount
        : std::max(candidate.extent-amount,laneEnd(candidate,other));
    if (!candidate.linked() && candidate.active != lane) {
        for (const auto& item : candidate.forLane(other)) candidate.selected.erase(item.id);
        candidate.anchorFor(other).reset();
    }
    candidate.active = lane;
    if (candidate.clips == state_.clips && candidate.audioClips == state_.audioClips
        && candidate.extent == state_.extent) return false;
    remember();
    state_ = std::move(candidate);
    return true;
}
void Model::restore(State state) {
    for (auto lane : {Lane::Video,Lane::Audio}) {
        if (lane == Lane::Audio && state.linked()) break;
        const auto& clips = state.forLane(lane);
        const auto selected = std::ranges::find_if(clips,[&](const Clip& clip) {
            return state.selected.contains(clip.id);
        });
        auto& anchor = state.anchorFor(lane);
        if (selected == clips.end()) anchor.reset();
        else anchor = selected->id;
    }
    state_ = std::move(state);
}
std::optional<size_t> Model::historySource(bool redo) const {
    const auto& history = redo ? redo_ : undo_;
    if (!history.empty())
        if (const auto* removal = std::get_if<SourceRemoval>(&history.back())) return removal->source;
    return std::nullopt;
}
bool Model::restoreHistory(std::vector<HistoryEntry>& from, std::vector<HistoryEntry>& to, bool redo) {
    if (from.empty()) return false;
    if (const auto* removal = std::get_if<SourceRemoval>(&from.back())) {
        if (!redo) sourceOrder_.reserve(sourceOrder_.size()+1);
        to.emplace_back(*removal);
        if (redo) std::erase(sourceOrder_,removal->source);
        else sourceOrder_.insert(sourceOrder_.begin()+std::min(removal->row,sourceOrder_.size()),removal->source);
    } else {
        to.emplace_back(state_);
        restore(std::move(std::get<State>(from.back())));
    }
    from.pop_back();
    return true;
}
bool Model::undo() { return restoreHistory(undo_,redo_,false); }
bool Model::redo() { return restoreHistory(redo_,undo_,true); }
bool Model::dirty() const {
    return state_.clips != initial_.clips || state_.audioClips != initial_.audioClips
        || !(state_.extent == initial_.extent)
        || state_.markers != initial_.markers || sourceOrder_ != savedSourceOrder_;
}
void Model::markSaved() {
    auto order = sourceOrder_;
    auto state = state_;
    initial_ = std::move(state);
    savedSourceOrder_ = std::move(order);
}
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
    if (!state_.hasClips()) return 0.;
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
double Model::boundary(double position, int direction) const {
    constexpr double tolerance = 1e-6;
    auto target = direction > 0 ? state_.extent.seconds() : 0.;
    if ((target - position) * direction <= tolerance) return position;
    for (const auto& clip : state_.forLane(state_.active)) {
        for (auto edge : {clip.start.seconds(), end(clip).seconds()}) {
            if ((edge - position) * direction > tolerance && (target - edge) * direction > 0)
                target = edge;
        }
    }
    return target;
}
double Model::selectedLength() const {
    std::vector<std::pair<Time, Time>> intervals;
    for (auto lane : {Lane::Video, Lane::Audio}) {
        if (lane == Lane::Audio && state_.linked()) break;
        for (const auto& clip : state_.forLane(lane))
            if (state_.selected.contains(clip.id)) intervals.emplace_back(clip.start, end(clip));
    }
    std::sort(intervals.begin(), intervals.end());
    double length = 0;
    Time edge;
    for (auto [start, finish] : intervals) {
        if (edge < finish) {
            length += finish.seconds() - std::max(start, edge).seconds();
            edge = finish;
        }
    }
    return length;
}
std::optional<std::pair<double,double>> Model::selectionWindow() const {
    std::optional<std::pair<double,double>> result;
    for (auto lane : {Lane::Video,Lane::Audio}) {
        if (lane == Lane::Audio && state_.linked()) break;
        for (const auto& clip : state_.forLane(lane)) {
            if (!state_.selected.contains(clip.id)) continue;
            const auto start = clip.start.seconds(), finish = end(clip).seconds();
            if (!result) result = {{start,finish}};
            else {
                result->first = std::min(result->first,start);
                result->second = std::max(result->second,finish);
            }
        }
    }
    return result;
}
}
