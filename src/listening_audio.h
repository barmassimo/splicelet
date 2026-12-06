#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>

namespace listening {
using Levels = std::array<double, 2>;

void boost(std::span<char> pcm, bool int16, double gain);

class Meter {
public:
    void reset();
    void append(std::span<const char> pcm, bool int16);
    void update(double seconds);
    const Levels& levels() const { return levels_; }
    const Levels& peaks() const { return peaks_; }
private:
    struct Block { int64_t endFrame; Levels levels; };
    std::deque<Block> blocks_;
    std::array<char, 8> tail_{};
    size_t tailBytes_ = 0;
    int64_t frames_ = 0;
    double lastTime_ = 0.;
    Levels levels_{-60., -60.}, peaks_{-60., -60.}, holdUntil_{};
};
}
