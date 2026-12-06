#include "montage.h"

extern "C" {
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <emmintrin.h>
#include <exception>
#include <map>
#include <mutex>
#include <span>
#include <stdexcept>
#include <thread>

namespace montage {
namespace {
constexpr double tolerance = 1e-9;
constexpr int sampleRate = 48000;

std::vector<size_t> partsByStart(const std::vector<edit::Part>& parts, const media::Cancel& cancel,
                                 const auto& include) {
    std::vector<size_t> indices;
    for (size_t i = 0; i < parts.size() && !cancel(); ++i)
        if (include(parts[i])) indices.push_back(i);
    std::ranges::sort(indices,[&](size_t a, size_t b) { return parts[a].start < parts[b].start; });
    return indices;
}

template<typename T>
class Reader {
public:
    using Publish = std::function<bool(T&&)>;

    template<typename Decode>
    Reader(media::Cancel cancel, Decode decode) : worker_([this,cancel,decode](std::stop_token stop) {
        const auto stale = [&] { return stop.stop_requested() || cancel(); };
        try {
            decode(stale, [&](T&& value) {
                std::unique_lock lock(mutex_);
                condition_.wait(lock, [&] { return stale() || !pending_; });
                if (stale()) return false;
                pending_ = std::move(value);
                condition_.notify_all();
                return true;
            });
        } catch (...) {
            std::lock_guard lock(mutex_);
            if (!stale()) error_ = std::current_exception();
        }
        std::lock_guard lock(mutex_);
        finished_ = true;
        condition_.notify_all();
    }) {}

    ~Reader() {
        worker_.request_stop();
        condition_.notify_all();
    }

    std::optional<T> next(const media::Cancel& cancel) {
        std::unique_lock lock(mutex_);
        while (!pending_ && !finished_ && !cancel())
            condition_.wait_for(lock,std::chrono::milliseconds(5));
        if (cancel()) return std::nullopt;
        if (error_) std::rethrow_exception(error_);
        auto result = std::move(pending_);
        pending_.reset();
        condition_.notify_all();
        return result;
    }

private:
    std::mutex mutex_;
    std::condition_variable condition_;
    std::optional<T> pending_;
    std::exception_ptr error_;
    bool finished_ = false;
    std::jthread worker_;
};

size_t rgbBytes(int width, int height) {
    const size_t bytes = size_t(width) * height * 3;
    if (bytes > 512ULL * 1024 * 1024) throw std::runtime_error("Canvas exceeds the frame memory limit.");
    return bytes;
}

class VideoReader {
public:
    VideoReader(const media::Index& source, Canvas canvas, const edit::Part& part,
                double start, double finish, media::Cancel cancel)
        : geometry_(fit(source,canvas)), canvas_(canvas), rotation_(source.rotation),
          reader_(cancel, [&source,part,start,finish](media::Cancel stale, const Reader<media::Frame>::Publish& put) {
              const double offset = part.start.seconds() - part.sourceStart.seconds();
              media::video(source,start-offset,true,stale,[&](media::Frame&& frame) {
                  frame.position += offset;
                  frame.end += offset;
                  return frame.position < finish-tolerance && put(std::move(frame));
              });
          }) {}

    const std::vector<uint8_t>& pixels(double position, const media::Cancel& cancel, bool realtime) {
        if (realtime && position < fittedUntil_ - tolerance) return rgb_;
        if (!lookahead_ && !finished_) advance(cancel);
        std::optional<media::Frame> current;
        while (lookahead_ && lookahead_->position <= position + tolerance) {
            current = std::move(lookahead_);
            if (realtime && position < current->end - tolerance) {
                lookahead_.reset();
                break;
            }
            advance(cancel);
        }
        if (current && !cancel()) {
            fittedUntil_ = current->end;
            rgb_ = fitted(std::move(*current));
        }
        return rgb_;
    }

private:
    void advance(const media::Cancel& cancel) {
        lookahead_ = reader_.next(cancel);
        finished_ = !lookahead_;
    }

    std::vector<uint8_t> fitted(media::Frame frame) {
        if (rotation_) {
            auto rotated = frame.rgb;
            int width = frame.width, height = frame.height;
            if (rotation_ != 180) std::swap(frame.width,frame.height);
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    int rx = rotation_ == 90 ? height-1-y : rotation_ == 180 ? width-1-x : y;
                    int ry = rotation_ == 90 ? x : rotation_ == 180 ? height-1-y : width-1-x;
                    std::copy_n(frame.rgb.data()+(size_t(y)*width+x)*3,3,
                                rotated.data()+(size_t(ry)*frame.width+rx)*3);
                }
            }
            frame.rgb = std::move(rotated);
        }
        const auto [w,h,x,y] = geometry_;
        if (frame.width != w || frame.height != h) {
            constexpr int alignment = 32;
            const int sourceStride = (frame.width*3 + alignment-1) & -alignment;
            const int outputStride = (w*3 + alignment-1) & -alignment;
            std::vector<uint8_t> padded(size_t(sourceStride)*frame.height + alignment);
            std::vector<uint8_t> scaled(size_t(outputStride)*h + alignment);
            for (int row = 0; row < frame.height; ++row)
                std::copy_n(frame.rgb.data()+size_t(row)*frame.width*3,size_t(frame.width)*3,
                            padded.data()+size_t(row)*sourceStride);
            scale_.context = sws_getCachedContext(scale_.context,frame.width,frame.height,AV_PIX_FMT_RGB24,
                                                w,h,AV_PIX_FMT_RGB24,SWS_BILINEAR,nullptr,nullptr,nullptr);
            if (!scale_.context) throw std::runtime_error("Cannot fit video onto the project canvas.");
            const uint8_t* src[] = {padded.data(),nullptr,nullptr,nullptr};
            int srcStride[] = {sourceStride,0,0,0};
            uint8_t* dst[] = {scaled.data(),nullptr,nullptr,nullptr};
            int dstStride[] = {outputStride,0,0,0};
            if (sws_scale(scale_.context,src,srcStride,0,frame.height,dst,dstStride) != h)
                throw std::runtime_error("Failed to scale the source frame.");
            frame.rgb.resize(rgbBytes(w,h));
            for (int row = 0; row < h; ++row)
                std::copy_n(scaled.data()+size_t(row)*outputStride,size_t(w)*3,
                            frame.rgb.data()+size_t(row)*w*3);
        }
        if (w == canvas_.width && h == canvas_.height) return std::move(frame.rgb);
        std::vector<uint8_t> output(rgbBytes(canvas_.width,canvas_.height));
        for (int row = 0; row < h; ++row)
            std::copy_n(frame.rgb.data()+size_t(row)*w*3,size_t(w)*3,
                        output.data()+(size_t(row+y)*canvas_.width+x)*3);
        return output;
    }

    struct Scale {
        SwsContext* context = nullptr;
        ~Scale() { sws_freeContext(context); }
    } scale_;
    Fit geometry_;
    Canvas canvas_;
    int rotation_;
    Reader<media::Frame> reader_;
    std::optional<media::Frame> lookahead_;
    bool finished_ = false;
    double fittedUntil_ = -1.;
    std::vector<uint8_t> rgb_;
};

int64_t samples(double time) {
    return static_cast<int64_t>(std::nearbyint(time*sampleRate));
}

class AudioReader {
public:
    AudioReader(const media::Index& source, const edit::Part& part, int64_t start, int64_t finish, media::Cancel cancel,
                bool preview = false)
        : reader_(cancel, [&source,part,start,finish,preview](media::Cancel stale, const Reader<std::vector<float>>::Publish& put) {
              const double localStart = part.sourceStart.seconds() + double(start-samples(part.start.seconds()))/sampleRate;
              media::audio(source,localStart,stale,put,localStart+double(finish-start)/sampleRate,preview);
          }) {}

    void read(std::vector<float>& output, const media::Cancel& cancel) {
        size_t written = 0;
        std::fill(output.begin(),output.end(),0.f);
        while (written < output.size()) {
            if (offset_ == chunk_.size()) {
                auto chunk = reader_.next(cancel);
                if (!chunk) return;
                chunk_ = std::move(*chunk);
                offset_ = 0;
            }
            auto count = std::min(chunk_.size()-offset_,output.size()-written);
            std::copy_n(chunk_.data()+offset_,count,output.data()+written);
            written += count;
            offset_ += count;
        }
    }

private:
    Reader<std::vector<float>> reader_;
    std::vector<float> chunk_;
    size_t offset_ = 0;
};
bool hasFade(const edit::Fades& fades) {
    return fades.in.num || fades.out.num;
}
bool hasFade(const edit::Part& part, edit::Lane lane) {
    return hasFade(part.fades.forLane(lane)) || std::ranges::any_of(part.parents, [&](const edit::Layer& layer) {
        return hasFade(layer.fades.forLane(lane));
    });
}

bool fadeActive(const edit::Part& part, edit::Time start, edit::Time end) {
    const auto overlapsFade = [&](const edit::Layer& layer) {
        const auto& fade = layer.fades.video;
        return (fade.in.num && start < layer.start+fade.in)
            || (fade.out.num && layer.end-fade.out < end);
    };
    return overlapsFade({part.start,part.end,part.id,part.fades})
        || std::ranges::any_of(part.parents,overlapsFade);
}

struct MixStep {
    enum class Kind { Source, Crossfade, Fade };
    Kind kind;
    size_t slot = 0;
    edit::Time start, end;
    edit::Fades fades;
};

edit::Layer layer(const edit::Part& part, size_t depth) {
    if (depth < part.parents.size()) return part.parents[depth];
    return {part.start,part.end,part.id,part.fades};
}

void mixSteps(const std::vector<edit::Part>& parts, std::span<const size_t> indices,
              size_t slot, size_t depth, edit::Lane lane, std::vector<MixStep>& steps) {
    if (indices.empty()) return;
    const auto first = layer(parts[indices.front()],depth);
    const auto second = std::ranges::find_if(indices, [&](size_t index) {
        return layer(parts[index],depth).id != first.id;
    });
    const auto group = indices.first(second-indices.begin());
    if (depth == parts[indices.front()].parents.size())
        steps.push_back({MixStep::Kind::Source,slot});
    else
        mixSteps(parts,group,slot,depth+1,lane,steps);
    const auto& fade = first.fades.forLane(lane);
    if (hasFade(fade))
        steps.push_back({MixStep::Kind::Fade,0,first.start,first.end,fade});
    if (second == indices.end()) return;

    const auto next = layer(parts[*second],depth);
    mixSteps(parts,indices.subspan(group.size()),slot+group.size(),depth,lane,steps);
    steps.push_back({MixStep::Kind::Crossfade,0,next.start,first.end});
}

std::vector<MixStep> mixSteps(const std::vector<edit::Part>& parts, const Interval& interval, edit::Lane lane) {
    std::vector<MixStep> result;
    mixSteps(parts,std::span(interval.parts).first(interval.count),0,0,lane,result);
    return result;
}

template<typename T>
T fadeGain(T position, T start, T end, T in, T out) {
    const T one = 1;
    const T zero = 0;
    const T rising = in > zero ? std::clamp((position-start)/in,zero,one) : one;
    const T falling = out > zero ? std::clamp((end-position)/out,zero,one) : one;
    return rising*falling;
}

struct Image {
    const std::vector<uint8_t>* source = nullptr;
    std::vector<uint8_t> rendered;

    const std::vector<uint8_t>& pixels() const { return source ? *source : rendered; }
    void makeWritable(size_t bytes) {
        if (source) rendered = *source;
        source = nullptr;
        rendered.resize(bytes);
    }
};

void blendPixels(std::vector<uint8_t>& outgoing, const std::vector<uint8_t>& incoming,
                 float outgoingGain, float incomingGain) {
    const auto zero = _mm_setzero_si128();
    const auto leftGain = _mm_set1_ps(outgoingGain);
    const auto rightGain = _mm_set1_ps(incomingGain);
    const auto unpack = [&](const uint8_t* pixels) {
        return _mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(pixels)),zero);
    };
    const auto mixFour = [&](const __m128i left, const __m128i right) {
        const auto first = _mm_mul_ps(_mm_cvtepi32_ps(left),leftGain);
        const auto second = _mm_mul_ps(_mm_cvtepi32_ps(right),rightGain);
        // Use the same rounding mode as nearbyint, then clamp when packing.
        return _mm_cvtps_epi32(_mm_add_ps(first,second));
    };
    size_t i = 0;
    for (; i+8 <= outgoing.size(); i += 8) {
        const auto left = unpack(outgoing.data()+i);
        const auto right = incoming.empty() ? zero : unpack(incoming.data()+i);
        const auto low = mixFour(_mm_unpacklo_epi16(left,zero),_mm_unpacklo_epi16(right,zero));
        const auto high = mixFour(_mm_unpackhi_epi16(left,zero),_mm_unpackhi_epi16(right,zero));
        const auto packed = _mm_packus_epi16(_mm_packs_epi32(low,high),zero);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(outgoing.data()+i),packed);
    }
    for (; i < outgoing.size(); ++i) {
        const float first = outgoing[i]*outgoingGain;
        const float second = incoming.empty() ? 0.f : incoming[i]*incomingGain;
        outgoing[i] = uint8_t(std::clamp(std::nearbyint(first+second),0.f,255.f));
    }
}

std::vector<uint8_t> mixImage(const std::vector<MixStep>& steps,
    const std::array<const std::vector<uint8_t>*,edit::maxActiveParts>& inputs, double stamp, size_t bytes) {
    std::array<Image,edit::maxActiveParts> stack;
    size_t count = 0;
    for (const auto& step : steps) {
        if (step.kind == MixStep::Kind::Source) {
            stack[count++] = {inputs[step.slot],{}};
            continue;
        }
        if (step.kind == MixStep::Kind::Fade) {
            auto& image = stack[count-1];
            const auto gain = static_cast<float>(fadeGain(stamp,step.start.seconds(),step.end.seconds(),
                                                         step.fades.in.seconds(),step.fades.out.seconds()));
            if (gain == 1.f) continue;
            image.makeWritable(bytes);
            for (auto& pixel : image.rendered) pixel = uint8_t(std::nearbyint(pixel*gain));
            continue;
        }

        auto& right = stack[--count];
        auto& left = stack[count-1];
        left.makeWritable(bytes);
        const auto& incoming = right.pixels();
        const double length = (step.end-step.start).seconds();
        const float outgoingGain = float((step.end.seconds()-stamp)/length);
        const float incomingGain = float((stamp-step.start.seconds())/length);
        blendPixels(left.rendered,incoming,outgoingGain,incomingGain);
        right = {};
    }
    if (!count) return std::vector<uint8_t>(bytes);
    stack[0].makeWritable(bytes);
    return std::move(stack[0].rendered);
}

std::vector<float> mixPcm(const std::vector<MixStep>& steps, std::array<AudioReader*,edit::maxActiveParts> readers,
                          int64_t cursor, size_t frames, const media::Cancel& cancel) {
    std::array<std::vector<float>,edit::maxActiveParts> stack;
    size_t count = 0;
    for (const auto& step : steps) {
        if (step.kind == MixStep::Kind::Source) {
            auto& samples_ = stack[count++];
            samples_.assign(frames*2,0.f);
            if (readers[step.slot]) readers[step.slot]->read(samples_,cancel);
            if (cancel()) return {};
            continue;
        }
        const auto start = samples(step.start.seconds());
        const auto end = samples(step.end.seconds());
        if (step.kind == MixStep::Kind::Fade) {
            auto& output = stack[count-1];
            const auto in = samples((step.start+step.fades.in).seconds())-start;
            const auto out = end-samples((step.end-step.fades.out).seconds());
            for (size_t i = 0; i < frames; ++i) {
                const auto gain = fadeGain(double(cursor+int64_t(i)),double(start),double(end),double(in),double(out));
                output[2*i] = float(output[2*i]*gain);
                output[2*i+1] = float(output[2*i+1]*gain);
            }
            continue;
        }
        const auto& right = stack[--count];
        auto& left = stack[count-1];
        const auto length = std::max<int64_t>(1,end-start);
        for (size_t i = 0; i < frames; ++i) {
            const auto stamp = cursor+int64_t(i);
            const double incoming = double(stamp-start)/length;
            const double outgoing = double(end-stamp)/length;
            for (size_t channel = 0; channel < 2; ++channel) {
                const auto sample = 2*i+channel;
                left[sample] = float(left[sample]*outgoing + right[sample]*incoming);
            }
        }
    }
    if (!count) return std::vector<float>(frames*2);
    return std::move(stack[0]);
}

}

Canvas canvas(const Sources& sources) {
    for (const auto& source : sources)
        if (source->video) return {source->width, source->height, source->fps};
    return {640,360,30.};
}
Fit fit(const media::Index& source, Canvas canvas) {
    double width = source.width*double(source.aspect.num)/source.aspect.den;
    double height = source.height;
    if (source.rotation % 180) std::swap(width,height);
    const double scale = std::min(canvas.width/width,canvas.height/height);
    const int w = std::max(1,int(std::nearbyint(width*scale)));
    const int h = std::max(1,int(std::nearbyint(height*scale)));
    return {w,h,(canvas.width-w)/2,(canvas.height-h)/2};
}
bool composed(const std::vector<edit::Part>& parts, edit::Lane lane) {
    edit::Time finish;
    for (const auto& part : parts) {
        if (part.source != 0 || part.start < finish || hasFade(part,lane)) return true;
        finish = part.end;
    }
    return false;
}
std::vector<Interval> intervals(const std::vector<edit::Part>& parts, double duration) {
    struct Events { std::vector<size_t> starts, ends; };
    std::map<edit::Time,Events> events;
    events[{}];
    for (size_t i = 0; i < parts.size(); ++i) {
        events[parts[i].start].starts.push_back(i);
        events[parts[i].end].ends.push_back(i);
    }
    // An export window can end inside a transition. Preserve the natural
    // end of that transition so the gain still uses the whole overlap.
    if (events.rbegin()->first.seconds() < duration-tolerance)
        events[edit::Time(int64_t(std::nearbyint(duration*1e9)),1000000000)];
    std::vector<Interval> result;
    std::set<size_t> active;
    for (auto it = events.begin(); std::next(it) != events.end(); ++it) {
        for (size_t index : it->second.ends) active.erase(index);
        for (size_t index : it->second.starts) active.insert(index);
        if (active.size() > edit::maxActiveParts) throw std::runtime_error("Too many source ranges overlap.");
        Interval interval{it->first,std::next(it)->first};
        interval.count = active.size();
        interval.processed = interval.count > 1 || (interval.count == 1
            && fadeActive(parts[*active.begin()],interval.start,interval.end));
        std::copy(active.begin(),active.end(),interval.parts.begin());
        result.push_back(interval);
    }
    return result;
}

void compositeVideo(const Sources& sources, Canvas output, const std::vector<edit::Part>& parts, double duration,
                    double position, bool playing, media::Cancel cancel,
                    const std::function<bool(media::Frame&&)>& publish, const std::function<double()>& clock,
                    bool processedOnly) {
    const bool realtime = playing && clock && !processedOnly;
    std::map<size_t,std::unique_ptr<VideoReader>> readers;
    const auto upcoming = realtime ? partsByStart(parts,cancel,[&](const edit::Part& part) {
        return sources[part.source]->video && part.end.seconds() > position;
    }) : std::vector<size_t>{};
    size_t pending = 0;
    const auto prefetch = [&](double stamp, double lookahead) {
        while (pending < upcoming.size() && readers.size() < edit::maxActiveParts && !cancel()) {
            const auto index = upcoming[pending];
            const auto& part = parts[index];
            const double start = part.start.seconds();
            if (start > stamp + lookahead + tolerance) break;
            ++pending;
            const double end = std::min(duration,part.end.seconds());
            if (end > stamp + tolerance && end > start + tolerance)
                readers.emplace(index,std::make_unique<VideoReader>(
                    *sources[part.source],output,part,std::max(stamp,start),end,cancel));
        }
    };
    for (const auto& interval : intervals(parts,duration)) {
        if (cancel()) return;
        if (!realtime) readers.clear();
        const double start = interval.start.seconds();
        const double end = std::min(duration,interval.end.seconds());
        double stamp = std::max(position,start);
        if (end <= stamp+tolerance || (processedOnly && !interval.processed)) continue;
        if (realtime) {
            std::erase_if(readers,[&](const auto& entry) { return parts[entry.first].end.seconds() <= stamp+tolerance; });
            // The first picture after a seek only needs the active readers.
            prefetch(stamp,0.);
        }
        const auto steps = mixSteps(parts,interval,edit::Lane::Video);
        std::array<VideoReader*,edit::maxActiveParts> active{};
        std::array<size_t,edit::maxActiveParts> next{};
        auto frameTime = [&](size_t slot, size_t index) {
            const auto& part = parts[interval.parts[slot]];
            const auto& source = *sources[part.source];
            const double local = source.video ?
                double(source.pts[index]-source.videoOrigin)*source.videoTimeBase.num/source.videoTimeBase.den :
                double(source.anchors[index].sample-source.anchors.front().sample)/source.audioRate;
            return part.start.seconds()+local-part.sourceStart.seconds();
        };
        for (size_t i = 0; i < interval.count; ++i) {
            const auto index = interval.parts[i];
            const auto& part = parts[index];
            const auto& source = *sources[part.source];
            size_t lo = part.range.first, hi = part.range.end;
            while (lo < hi) {
                const auto mid = lo+(hi-lo)/2;
                if (frameTime(i,mid) <= stamp+tolerance) lo = mid+1;
                else hi = mid;
            }
            next[i] = lo;
            if (!source.video) continue;
            if (!realtime)
                readers.emplace(index,std::make_unique<VideoReader>(source,output,part,stamp,end,cancel));
            if (cancel()) return;
            active[i] = readers.at(index).get();
        }
        size_t gapFrame = size_t(std::floor((stamp-start)*output.fps+tolerance))+1;
        while (stamp < end-tolerance && !cancel()) {
            double following = end;
            if (!interval.count) following = std::min(end,start+double(gapFrame++)/output.fps);
            for (size_t i = 0; i < interval.count; ++i) {
                const auto& part = parts[interval.parts[i]];
                while (next[i] < part.range.end && frameTime(i,next[i]) <= stamp+tolerance) ++next[i];
                if (next[i] < part.range.end) following = std::min(following,frameTime(i,next[i]));
            }
            if (!clock || !playing || following > clock()) {
                media::Frame frame{stamp,following,output.width,output.height,{}};
                std::array<const std::vector<uint8_t>*,edit::maxActiveParts> pixels{};
                for (size_t i = 0; i < interval.count; ++i)
                    if (active[i]) pixels[i] = &active[i]->pixels(stamp,cancel,realtime);
                if (cancel()) return;
                frame.rgb = mixImage(steps,pixels,stamp,rgbBytes(output.width,output.height));
                if (!publish(std::move(frame)) || !playing) return;
            }
            stamp = following;
            if (realtime && stamp < end-tolerance) prefetch(stamp,2.);
        }
        if (cancel()) return;
    }
}

void compositeAudio(const Sources& sources, const std::vector<edit::Part>& parts, double duration, double position,
                    double end, media::Cancel cancel, const std::function<bool(std::vector<float>&&)>& publish,
                    bool continuous) {
    std::map<size_t,std::unique_ptr<AudioReader>> readers;
    int64_t cursor = samples(position);
    const int64_t limit = samples(std::min(duration,end));
    const auto upcoming = continuous ? partsByStart(parts,cancel,[&](const edit::Part& part) {
        return sources[part.source]->audio && samples(part.end.seconds()) > cursor &&
            samples(part.start.seconds()) < limit;
    }) : std::vector<size_t>{};
    size_t next = 0;
    auto prefetch = [&] {
        // Like the reference player, prepare the next part as soon as a slot
        // is free, even across a long clip or gap. A time-based lead cannot
        // cover an expensive source seek. Keep only one future reader, with
        // one waiting PCM block; current parts always take priority.
        if (std::ranges::any_of(readers,[&](const auto& entry) {
            return samples(parts[entry.first].start.seconds()) > cursor;
        })) return;
        while (next < upcoming.size() && readers.size() < edit::maxActiveParts && !cancel()) {
            const auto index = upcoming[next];
            const auto& part = parts[index];
            const auto start = samples(part.start.seconds());
            ++next;
            const auto begin = std::max(cursor,start);
            const auto stop = std::min(limit,samples(part.end.seconds()));
            if (begin < stop)
                readers.emplace(index,std::make_unique<AudioReader>(*sources[part.source],part,begin,stop,cancel,true));
            if (start > cursor) break;
        }
    };
    const auto startupEnd = cursor + (continuous ? previewAudioStartFrames : 0);
    if (cancel()) return;
    for (const auto& interval : intervals(parts,duration)) {
        const int64_t finish = std::min(samples(interval.end.seconds()),limit);
        if (finish <= cursor) continue;
        if (cancel()) return;
        // Offline processing starts a fresh resampler at each composition
        // interval. Playback keeps a clip reader across its transition edges.
        if (continuous) {
            std::erase_if(readers,[&](const auto& entry) { return samples(parts[entry.first].end.seconds()) <= cursor; });
            prefetch();
        } else {
            readers.clear();
        }
        const auto steps = mixSteps(parts,interval,edit::Lane::Audio);
        std::array<AudioReader*,edit::maxActiveParts> active{};
        for (size_t i = 0; i < interval.count; ++i) {
            const auto index = interval.parts[i];
            const auto& part = parts[index];
            const auto& source = *sources[part.source];
            if (!source.audio) continue;
            if (!continuous)
                readers.emplace(index,std::make_unique<AudioReader>(source,part,cursor,finish,cancel));
            if (cancel()) return;
            active[i] = readers.at(index).get();
        }
        while (cursor < finish && !cancel()) {
            const auto blockEnd = cursor < startupEnd ? std::min(finish,startupEnd) : finish;
            const auto count = std::min<int64_t>(4096,blockEnd-cursor);
            auto block = mixPcm(steps,active,cursor,size_t(count),cancel);
            if (cancel() || !publish(std::move(block))) return;
            cursor += count;
            if (continuous && cursor < finish) prefetch();
        }
        if (cursor >= limit) return;
    }
}
}
