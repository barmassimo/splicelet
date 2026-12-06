#pragma once
#include "timeline.h"
#include <array>
#include <memory>

namespace montage {
using Sources = std::vector<std::shared_ptr<const media::Index>>;
inline constexpr int previewAudioStartFrames = 960; // 20 ms at 48 kHz
struct Canvas { int width, height; double fps; };
struct Fit { int width, height, x, y; };
struct Interval {
    edit::Time start, end;
    std::array<size_t,edit::maxActiveParts> parts{};
    size_t count = 0;
    bool processed = false;
};
Canvas canvas(const Sources& sources);
Fit fit(const media::Index& source, Canvas canvas);
std::vector<Interval> intervals(const std::vector<edit::Part>& parts, double duration);
bool composed(const std::vector<edit::Part>& parts, edit::Lane lane);
void compositeVideo(const Sources&, Canvas, const std::vector<edit::Part>&, double duration, double position,
    bool playing, media::Cancel, const std::function<bool(media::Frame&&)>&,
    const std::function<double()>& clock={}, bool processedOnly=false);
void compositeAudio(const Sources&, const std::vector<edit::Part>&, double duration, double position, double end,
    media::Cancel, const std::function<bool(std::vector<float>&&)>&, bool continuous=false);

void video(const media::Index&,const std::vector<edit::Part>&,double duration,double position,bool playing,
    media::Cancel,const std::function<bool(media::Frame&&)>&,const std::function<double()>& clock={});
void audio(const media::Index&,const std::vector<edit::Part>&,double duration,double position,double end,
    media::Cancel,const std::function<bool(std::vector<float>&&)>&);
}
