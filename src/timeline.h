#pragma once
#include "media.h"
#include <optional>
#include <set>

namespace edit {
struct Time {
    int64_t num = 0, den = 1;
    Time() = default;
    Time(int64_t numerator, int64_t denominator = 1);
    double seconds() const { return double(num) / double(den); }
    Time operator+(Time other) const;
    Time operator-(Time other) const;
    Time operator*(int64_t factor) const;
    bool operator==(const Time&) const = default;
    bool operator<(Time other) const;
};
enum class Edge { Left, Right };
enum class Lane { Video, Audio };
struct Range { size_t first = 0, end = 0; bool operator==(const Range&) const = default; };
struct Fades {
    Time in, out;
    bool operator==(const Fades&) const = default;
};
struct ClipFades {
    Fades video, audio;
    Fades& forLane(Lane lane) { return lane == Lane::Video ? video : audio; }
    const Fades& forLane(Lane lane) const { return lane == Lane::Video ? video : audio; }
    bool operator==(const ClipFades&) const = default;
};
inline constexpr size_t maxActiveParts = 8;

struct Clip {
    uint64_t id = 0;
    Time start;
    Range range;
    std::vector<Range> leftReserve, rightReserve;
    size_t source = 0;
    std::vector<Clip> children; // Starts relative to this clip.
    ClipFades fades;
    bool operator==(const Clip&) const = default;
};
struct Layer {
    Time start, end;
    uint64_t id;
    ClipFades fades;
};
struct Part {
    Time start, end, sourceStart, sourceEnd;
    Range range;
    uint64_t id;
    size_t source = 0;
    std::vector<Layer> parents;
    ClipFades fades;
};
struct State {
    std::vector<Clip> clips;
    std::set<uint64_t> selected;
    std::optional<uint64_t> anchor;
    Time extent;
    uint64_t nextId = 1;
    std::optional<std::vector<Clip>> audioClips;
    Lane active = Lane::Video;
    std::optional<uint64_t> audioAnchor;
    bool linked() const { return !audioClips; }
    const std::vector<Clip>& forLane(Lane lane) const {
        return audioClips && lane == Lane::Audio ? *audioClips : clips;
    }
    std::vector<Clip>& forLane(Lane lane) {
        return audioClips && lane == Lane::Audio ? *audioClips : clips;
    }
    std::optional<uint64_t>& anchorFor(Lane lane) {
        return audioClips && lane == Lane::Audio ? audioAnchor : anchor;
    }
    bool hasClips() const { return !clips.empty() || (audioClips && !audioClips->empty()); }
};
class Model {
public:
    explicit Model(const media::Index&,media::Cancel cancelled={});
    const State& state() const { return state_; }
    const std::vector<Time>& edges(const Clip& c) const { return grids_.at(c.source); }
    std::vector<Time> takeGrid() { return std::move(grids_.front()); }
    void append(std::vector<Time> grid);
    bool unlink();
    bool move(size_t index, double position, Lane lane = Lane::Video);
    Time length(const Clip& c) const;
    Time end(const Clip& c) const { return c.start + length(c); }
    std::vector<Part> parts(Lane lane = Lane::Video) const;
    std::vector<std::pair<Time,Time>> gaps(Lane lane = Lane::Video) const;
    void select(size_t index, bool toggle = false, bool extend = false, Lane lane = Lane::Video);
    bool split(double position);
    bool canJoin() const;
    bool join();
    const Clip* singleSelection() const;
    bool setFades(Lane lane, std::optional<double> fadeIn, std::optional<double> fadeOut);
    std::optional<Clip> trimCandidate(size_t index, Edge side, double position, Lane lane = Lane::Video) const;
    bool trim(size_t index, Edge side, double position, Lane lane = Lane::Video);
    bool erase();
    bool removeGap(size_t index, Lane lane = Lane::Video);
    bool undo();
    bool redo();
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    bool dirty() const;
    double snap(double position) const;
    double step(double position, int direction) const;
    std::optional<std::pair<double,double>> selectionWindow() const;
private:
    void appendParts(const Clip&, Time offset, std::vector<Layer>& parents, std::vector<Part>&) const;
    std::optional<std::pair<Clip,Clip>> splitClip(const Clip&, double position, uint64_t& nextId) const;
    struct TrimLimit { Time time; bool exclusive = false; };
    std::optional<Clip> trimClip(Clip, Edge, double position, TrimLimit minimum, TrimLimit maximum) const;
    void limitFades(Clip&) const;
    Time laneEnd(const State&, Lane) const;
    void restore(State state);
    void remember();
    bool valid(const std::vector<Clip>& clips) const;
    std::vector<std::vector<Time>> grids_;
    State state_, initial_;
    std::vector<State> undo_, redo_;
    double fps_=30;
};
}
