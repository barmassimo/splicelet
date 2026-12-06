#include "listening_audio.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace listening {
namespace {
constexpr double floorDb = -60.;
constexpr int sampleRate = 48000;
constexpr size_t blockFrames = 1024;
constexpr size_t maxBlocks = 256;

template<typename Sample>
Sample readSample(const char* bytes) {
    Sample value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

double amplitude(const char* bytes, bool int16) {
    const double value = int16 ? readSample<int16_t>(bytes) / 32768. : readSample<float>(bytes);
    return std::isfinite(value) ? std::abs(value) : 0.;
}
}

void boost(std::span<char> pcm, bool int16, double gain) {
    if (gain <= 1.) return;
    const float multiplier = float(gain);
    const size_t sampleBytes = int16 ? sizeof(int16_t) : sizeof(float);
    for (size_t offset = 0; offset + sampleBytes <= pcm.size(); offset += sampleBytes) {
        auto* bytes = pcm.data() + offset;
        if (int16) {
            const auto value = static_cast<int16_t>(
                std::clamp(std::nearbyint(readSample<int16_t>(bytes) * multiplier), -32768.f, 32767.f));
            std::memcpy(bytes, &value, sampleBytes);
        } else {
            const auto input = readSample<float>(bytes);
            const auto value = std::isfinite(input) ? std::clamp(input * multiplier, -1.f, 1.f) : 0.f;
            std::memcpy(bytes, &value, sampleBytes);
        }
    }
}

void Meter::reset() {
    blocks_.clear();
    tailBytes_ = 0;
    frames_ = 0;
    lastTime_ = 0.;
    levels_.fill(floorDb);
    peaks_.fill(floorDb);
    holdUntil_.fill(0.);
}

void Meter::append(std::span<const char> pcm, bool int16) {
    const size_t sampleBytes = int16 ? sizeof(int16_t) : sizeof(float);
    const size_t frameBytes = 2 * sampleBytes;
    Levels amplitudes{};
    size_t count = 0;
    const auto publish = [&] {
        Levels values;
        for (size_t channel = 0; channel < 2; ++channel) {
            const auto peak = amplitudes[channel];
            values[channel] = peak > 0. ? std::clamp(20. * std::log10(peak), floorDb, 0.) : floorDb;
        }
        frames_ += int64_t(count);
        if (blocks_.size() == maxBlocks) blocks_.pop_front();
        blocks_.push_back({frames_, values});
        count = 0;
        amplitudes = {};
    };
    const auto consume = [&](const char* frame) {
        for (size_t channel = 0; channel < 2; ++channel)
            amplitudes[channel] = std::max(amplitudes[channel], amplitude(frame + channel * sampleBytes, int16));
        if (++count == blockFrames) publish();
    };
    if (tailBytes_) {
        const auto copied = std::min(pcm.size(), frameBytes - tailBytes_);
        std::copy_n(pcm.begin(), copied, tail_.begin() + tailBytes_);
        tailBytes_ += copied;
        pcm = pcm.subspan(copied);
        if (tailBytes_ < frameBytes) return;
        consume(tail_.data());
        tailBytes_ = 0;
    }
    while (pcm.size() >= frameBytes) {
        consume(pcm.data());
        pcm = pcm.subspan(frameBytes);
    }
    std::ranges::copy(pcm, tail_.begin());
    tailBytes_ = pcm.size();
    if (count) publish();
}

void Meter::update(double seconds) {
    const auto elapsed = std::max(0., seconds - lastTime_);
    lastTime_ = seconds;
    Levels incoming{floorDb, floorDb};
    while (!blocks_.empty() && blocks_.front().endFrame / double(sampleRate) <= seconds) {
        for (size_t channel = 0; channel < 2; ++channel)
            incoming[channel] = std::max(incoming[channel], blocks_.front().levels[channel]);
        blocks_.pop_front();
    }
    for (size_t channel = 0; channel < 2; ++channel) {
        levels_[channel] = std::max({incoming[channel], levels_[channel] - 36. * elapsed, floorDb});
        if (incoming[channel] >= peaks_[channel] && incoming[channel] > floorDb) {
            peaks_[channel] = incoming[channel];
            holdUntil_[channel] = seconds + .6;
        } else if (seconds > holdUntil_[channel]) {
            peaks_[channel] = std::max({levels_[channel], peaks_[channel] - 24. * elapsed, floorDb});
        }
    }
}
}
