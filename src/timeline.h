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
struct Range { size_t first = 0, end = 0; bool operator==(const Range&) const = default; };
struct Clip {
    uint64_t id = 0;
    Time start;
    Range range;
    std::vector<Range> leftReserve, rightReserve;
    bool operator==(const Clip&) const = default;
};
struct Part {
    Time start, end, sourceStart, sourceEnd;
    Range range;
    uint64_t id;
};
struct State {
    std::vector<Clip> clips;
    std::set<uint64_t> selected;
    std::optional<uint64_t> anchor;
    Time extent;
    uint64_t nextId = 1;
};
class Model {
public:
    explicit Model(const media::Index&,media::Cancel cancelled={});
    const State& state() const { return state_; }
    const std::vector<Time>& edges() const { return edges_; }
    Time length(const Clip& c) const { return edges_.at(c.range.end) - edges_.at(c.range.first); }
    Time end(const Clip& c) const { return c.start + length(c); }
    std::vector<Part> parts() const;
    std::vector<std::pair<Time,Time>> gaps() const;
    void select(size_t index, bool toggle = false, bool extend = false);
    bool split(double position);
    bool erase();
    bool removeGap(size_t index);
    bool undo();
    bool redo();
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    bool dirty() const;
    double snap(double position) const;
    double step(double position, int direction) const;
    std::optional<std::pair<double,double>> selectionWindow() const;
private:
    void remember();
    std::vector<Time> edges_;
    State state_, initial_;
    std::vector<State> undo_, redo_;
    double fps_=30;
};
}
