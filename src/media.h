#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace media {
struct Rational { int num = 0, den = 1; bool operator==(const Rational&) const = default; };
struct AudioAnchor { int64_t pts, sample; bool operator==(const AudioAnchor&) const = default; };
struct Chapter {
    double position;
    std::string title;
    bool operator==(const Chapter&) const = default;
};
struct Index {
    std::string path;
    bool video = false, audio = false;
    int width = 640, height = 360, audioRate = 0;
    Rational videoTimeBase, audioTimeBase, aspect{1, 1};
    int rotation = 0;
    int64_t videoOrigin = 0, audioEnd = 0;
    double origin = 0, duration = 0;
    double fps = 30, containerOrigin = 0;
    int64_t containerDuration = 0;
    int64_t videoEndPts = 0;
    std::vector<int64_t> pts;
    std::vector<AudioAnchor> anchors;
    std::vector<Chapter> chapters;
    bool operator==(const Index&) const = default;
};
struct Frame {
    double position = 0, end = 0;
    int width = 0, height = 0;
    std::vector<uint8_t> rgb;
};
using Cancel = std::function<bool()>;
using Progress = std::function<void(double)>;
Index inspect(const std::string& path, Cancel cancelled, Progress progress = {});
void video(const Index& source, double position, bool playing, Cancel cancelled,
           const std::function<bool(Frame&&)>& publish,
           const std::function<double()>& clock = {});
void thumbnails(const Index& source, const Cancel& cancelled,
                const std::function<void(Frame&&)>& publish);
void audio(const Index& source, double position, Cancel cancelled,
           const std::function<bool(std::vector<float>&&)>& publish, double end = -1, bool preview = false);
double framePosition(const Index& source, double position);
int selfTest();
}
