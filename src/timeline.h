#pragma once
#include "media.h"
#include <optional>
#include <set>
#include <span>
#include <variant>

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
    std::string name;
    bool operator==(const Clip&) const = default;
};
struct Layer {
    Time start, end;
    uint64_t id;
    ClipFades fades;
    bool operator==(const Layer&) const = default;
};
struct Part {
    Time start, end, sourceStart, sourceEnd;
    Range range;
    uint64_t id;
    size_t source = 0;
    std::vector<Layer> parents;
    ClipFades fades;
    bool operator==(const Part&) const = default;
};
struct Marker {
    size_t source;
    double position;
    std::string title;
    bool operator==(const Marker&) const = default;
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
    Time leadingShift; // Accumulated origin changes for playhead restoration in this history.
    std::vector<Marker> markers;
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
    Model(double fps, std::vector<std::vector<Time>> grids, std::vector<size_t> sourceOrder, State state);
    const State& state() const { return state_; }
    const std::vector<Time>& edges(const Clip& c) const { return grids_.at(c.source); }
    std::vector<Time> takeGrid() { return std::move(grids_.front()); }
    size_t addSource(std::vector<Time> grid);
    const std::vector<size_t>& sourceOrder() const { return sourceOrder_; }
    Time sourceDuration(size_t source) const { return grids_.at(source).back(); }
    bool reorderSource(size_t source, size_t target);
    bool removeSource(size_t source);
    std::optional<size_t> historySource(bool redo) const;
    bool place(size_t source, std::optional<double> position, Lane lane);
    bool unlink();
    bool move(size_t index, double position, Lane lane = Lane::Video, bool copying = false);
    bool duplicate(double position);
    bool addSpace(Edge side, Time amount);
    bool rename(uint64_t id, std::string name);
    bool setMarker(size_t index, std::optional<Marker> marker);
    Time length(const Clip& c) const;
    Time end(const Clip& c) const { return c.start + length(c); }
    std::vector<Part> parts(Lane lane = Lane::Video) const;
    std::vector<Part> parts(const Clip& clip) const;
    std::vector<std::pair<Time,Time>> gaps(Lane lane = Lane::Video) const;
    void select(size_t index, bool toggle = false, bool extend = false, Lane lane = Lane::Video);
    void selectClips(const std::set<uint64_t>& ids, Lane lane);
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
    void markSaved();
    double snap(double position) const;
    double step(double position, int direction) const;
    double boundary(double position, int direction) const;
    double selectedLength() const;
    std::optional<std::pair<double,double>> selectionWindow() const;
private:
    static void assignIds(Clip&, uint64_t& nextId);
    void extendStart(State&, Time amount) const;
    void appendParts(const Clip&, Time offset, std::vector<Layer>& parents, std::vector<Part>&) const;
    std::optional<std::pair<Clip,Clip>> splitClip(const Clip&, double position, uint64_t& nextId) const;
    std::optional<size_t> firstJoinIndex() const;
    struct TrimLimit { Time time; bool exclusive = false; };
    std::optional<Clip> trimClip(Clip, Edge, double position, TrimLimit minimum, TrimLimit maximum) const;
    void limitFades(Clip&) const;
    Time laneEnd(const State&, Lane) const;
    void restore(State state);
    void remember();
    bool valid(std::span<const Clip> clips, const Clip* original = nullptr,
               const Clip* replacement = nullptr) const;
    struct SourceRemoval { size_t source, row; };
    using HistoryEntry = std::variant<State, SourceRemoval>;
    bool restoreHistory(std::vector<HistoryEntry>& from, std::vector<HistoryEntry>& to, bool redo);
    std::vector<std::vector<Time>> grids_;
    std::vector<size_t> sourceOrder_{0};
    std::vector<size_t> savedSourceOrder_{0};
    State state_, initial_;
    std::vector<HistoryEntry> undo_, redo_;
    double fps_=30;
};
}
