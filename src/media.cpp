#include "media.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <iostream>
#include <iterator>
#include <filesystem>
#include <charconv>
#include <string_view>
#include <intrin.h>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/display.h>
#include <libavutil/mathematics.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace media {
namespace {
void check(int result, const char* operation) {
    if (result >= 0) return;
    char message[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(result, message, sizeof(message));
    throw std::runtime_error(std::string(operation) + ": " + message);
}
int64_t roundEven(long double value) {
    // Round ties to the even integer, including for negative sample positions.
    if (!std::isfinite(value) || value < static_cast<long double>(INT64_MIN) + 1 ||
        value > static_cast<long double>(INT64_MAX) - 1)
        throw std::runtime_error("Sample position exceeds the supported range.");
    const auto lower = static_cast<int64_t>(std::floor(value));
    const auto delta = value - lower;
    return lower + (delta > .5L || (delta == .5L && lower % 2 != 0));
}
double seconds(int64_t pts, AVRational tb) { return pts * av_q2d(tb); }
AVRational rational(Rational r) { return {r.num, r.den}; }
int64_t decimalTimestamp(double value,AVRational base) {
    // Match int(Fraction(str(seconds)) / time_base). A floating division can
    // round a value just below a packet boundary up to the following packet.
    if(!std::isfinite(value)||base.num<=0||base.den<=0)throw std::runtime_error("Invalid seek time.");
    bool negative=value<0;char text[64];auto converted=std::to_chars(text,text+sizeof(text),std::abs(value));
    if(converted.ec!=std::errc{})throw std::runtime_error("Cannot represent seek time.");
    uint64_t mantissa=0;int decimals=0,exponent=0;bool afterPoint=false;const char* p=text;
    for(;p<converted.ptr&&*p!='e'&&*p!='E';++p) {
        if(*p=='.'){afterPoint=true;continue;}
        mantissa=mantissa*10+unsigned(*p-'0');if(afterPoint)++decimals;
    }
    if(p<converted.ptr){++p;bool minus=*p=='-';if(*p=='-'||*p=='+')++p;for(;p<converted.ptr;++p)exponent=exponent*10+(*p-'0');if(minus)exponent=-exponent;}
    exponent-=decimals;
    uint64_t high=0,low=_umul128(mantissa,uint64_t(base.den),&high);
    while(exponent>0) {
        uint64_t carry=0;low=_umul128(low,10,&carry);
        if(high>(UINT64_MAX-carry)/10)throw std::overflow_error("Seek time exceeds the supported range.");
        high=high*10+carry;--exponent;
    }
    auto divide=[&](uint64_t divisor) {
        uint64_t remainder=high%divisor;high/=divisor;
        low=_udiv128(remainder,low,divisor,&remainder);
    };
    divide(uint64_t(base.num));
    while(exponent<0){divide(10);++exponent;}
    if(high||low>uint64_t(INT64_MAX))throw std::overflow_error("Seek time exceeds the supported range.");
    return negative?-int64_t(low):int64_t(low);
}
struct Input {
    AVFormatContext* ctx = nullptr;
    Cancel cancel;
    Input(const std::string& path, Cancel c) : cancel(std::move(c)) {
        if (!std::filesystem::is_regular_file(std::filesystem::path(std::u8string(path.begin(), path.end()))))
            throw std::runtime_error("Choose an existing local media file.");
        ctx = avformat_alloc_context();
        if (!ctx) throw std::bad_alloc();
        ctx->interrupt_callback = {[](void* opaque) -> int {
            return static_cast<Input*>(opaque)->cancel() ? 1 : 0;
        }, this};
        try {
            AVDictionary* options = nullptr;
            av_dict_set(&options, "protocol_whitelist", "file", 0);
            const int opened = avformat_open_input(&ctx, path.c_str(), nullptr, &options);
            av_dict_free(&options);
            check(opened, "Open source");
            check(avformat_find_stream_info(ctx, nullptr), "Read streams");
        } catch (...) { avformat_close_input(&ctx); throw; }
    }
    ~Input() { avformat_close_input(&ctx); }
    Input(const Input&) = delete;
};
struct Reader {
    AVCodecContext* ctx = nullptr;
    int stream = -1;
    Reader(AVFormatContext* input, AVMediaType type, bool keyframesOnly = false) {
        for (unsigned i = 0; i < input->nb_streams; ++i)
            if (input->streams[i]->codecpar->codec_type == type) { stream = static_cast<int>(i); break; }
        if (stream < 0) return;
        const auto* codec = avcodec_find_decoder(input->streams[stream]->codecpar->codec_id);
        if (!codec) throw std::runtime_error("No decoder is available for this source.");
        ctx = avcodec_alloc_context3(codec);
        if (!ctx) throw std::bad_alloc();
        try {
            check(avcodec_parameters_to_context(ctx, input->streams[stream]->codecpar), "Decoder parameters");
            ctx->thread_count = keyframesOnly ? 1 : 4;
            if (keyframesOnly) ctx->skip_frame = AVDISCARD_NONKEY;
            ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
            ctx->pkt_timebase = input->streams[stream]->time_base;
            check(avcodec_open2(ctx, codec, nullptr), "Open decoder");
        } catch (...) { avcodec_free_context(&ctx); throw; }
    }
    ~Reader() { avcodec_free_context(&ctx); }
    Reader(const Reader&) = delete;
};
struct FrameOwner {
    AVFrame* p = av_frame_alloc();
    FrameOwner() { if (!p) throw std::bad_alloc(); }
    ~FrameOwner() { av_frame_free(&p); }
};
struct PacketOwner {
    AVPacket* p = av_packet_alloc();
    PacketOwner() { if (!p) throw std::bad_alloc(); }
    ~PacketOwner() { av_packet_free(&p); }
};
void receive(Reader& reader, const std::function<void(AVFrame*)>& consume) {
    FrameOwner frame;
    while (true) {
        const int result = avcodec_receive_frame(reader.ctx, frame.p);
        if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) return;
        check(result, "Decode frame");
        consume(frame.p);
        av_frame_unref(frame.p);
    }
}
void send(Reader& reader, AVPacket* packet, const std::function<void(AVFrame*)>& consume) {
    int result = avcodec_send_packet(reader.ctx, packet);
    if (result == AVERROR(EAGAIN)) {
        receive(reader, consume);
        result = avcodec_send_packet(reader.ctx, packet);
    }
    check(result, "Send packet");
    receive(reader, consume);
}
void decode(Input& input, Reader& reader, const std::function<void(AVFrame*)>& consume) {
    PacketOwner packet;
    int result = 0;
    while (!input.cancel() && (result = av_read_frame(input.ctx, packet.p)) >= 0) {
        if (packet.p->stream_index == reader.stream) send(reader, packet.p, consume);
        av_packet_unref(packet.p);
    }
    if (input.cancel()) return;
    if (result != AVERROR_EOF) check(result, "Read packet");
    send(reader, nullptr, consume);
}
void seek(Input& input, Reader& reader, int64_t pts) {
    check(av_seek_frame(input.ctx, reader.stream, std::max<int64_t>(0, pts), AVSEEK_FLAG_BACKWARD), "Seek");
    avcodec_flush_buffers(reader.ctx);
}

void prepareMatroskaAudioSeek(Input& input, int audio, const Index& source, int64_t target) {
    if (!source.video || std::string_view(input.ctx->iformat->name) != "matroska,webm") return;
    auto* audioStream = input.ctx->streams[audio];
    const auto audioBase = audioStream->time_base;
    const auto entries = avformat_index_get_entries_count(audioStream);
    const auto* last = entries > 0 ? avformat_index_get_entry(audioStream,entries-1) : nullptr;
    // Let short seeks use FFmpeg's normal index scan.
    constexpr double minimumScanSeconds = 30.;
    if (seconds(target,audioBase) <= (last ? seconds(last->timestamp,audioBase) : 0.) + minimumScanSeconds)
        return;
    const auto next = std::upper_bound(source.anchors.begin(),source.anchors.end(),target,
        [](int64_t pts, const AudioAnchor& anchor) { return pts < anchor.pts; });
    if (next == source.anchors.begin() || next == source.anchors.end()) return;

    try {
        // Use the video cues to find nearby audio index entries. A separate
        // demuxer keeps the original audio seek's packet filtering intact.
        Input scan(source.path,input.cancel);
        if (!scan.ctx->pb || unsigned(audio) >= scan.ctx->nb_streams) return;
        auto* const io = scan.ctx->pb;
        const auto initialBytes = io->bytes_read;
        constexpr int64_t maxScanBytes = 16 * 1024 * 1024;
        scan.cancel = [&input,io,initialBytes] {
            return input.cancel() || io->bytes_read-initialBytes >= maxScanBytes;
        };
        int video = -1;
        for (unsigned i = 0; i < scan.ctx->nb_streams; ++i) {
            const auto* stream = scan.ctx->streams[i];
            if (stream->codecpar->codec_type == AVMEDIA_TYPE_VIDEO &&
                !(stream->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
                video = int(i);
                break;
            }
        }
        if (video < 0) return;
        const auto videoBase = scan.ctx->streams[video]->time_base;
        const auto lead = av_rescale_q(250000,AV_TIME_BASE_Q,videoBase);
        const auto hint = av_rescale_q_rnd(target,audioBase,videoBase,AV_ROUND_DOWN);
        if (av_seek_frame(scan.ctx,video,std::max<int64_t>(0,hint-lead),AVSEEK_FLAG_BACKWARD) < 0) return;

        auto* indexedAudio = scan.ctx->streams[audio];
        if (indexedAudio->codecpar->codec_type != AVMEDIA_TYPE_AUDIO ||
            av_cmp_q(indexedAudio->time_base,audioBase) != 0) return;
        PacketOwner packet;
        if (!packet.p) return;
        const AVIndexEntry* following = nullptr;
        while (!scan.cancel()) {
            following = avformat_index_get_entry_from_timestamp(indexedAudio,next->pts,0);
            if (following || av_read_frame(scan.ctx,packet.p) < 0) break;
            av_packet_unref(packet.p);
        }
        const auto* preceding = avformat_index_get_entry_from_timestamp(indexedAudio,target,AVSEEK_FLAG_BACKWARD);
        if (!preceding || !following || preceding->timestamp != std::prev(next)->pts || following->timestamp != next->pts)
            return;
        if (av_add_index_entry(audioStream,preceding->pos,preceding->timestamp,preceding->size,
                               preceding->min_distance,preceding->flags) >= 0)
            av_add_index_entry(audioStream,following->pos,following->timestamp,following->size,
                               following->min_distance,following->flags);
    } catch (const std::runtime_error&) {
        // Keep the regular demuxer seek if the optional preparation fails.
    }
}
struct Stop {};
}

Index inspect(const std::string& path, Cancel cancelled, Progress progress) {
    Input input(path, cancelled);
    Reader vr(input.ctx, AVMEDIA_TYPE_VIDEO), ar(input.ctx, AVMEDIA_TYPE_AUDIO);
    if (!vr.ctx && !ar.ctx) throw std::runtime_error("The file has no video or audio stream.");
    Index result;
    result.path = path;
    result.video = vr.ctx != nullptr;
    result.audio = ar.ctx != nullptr;
    if (vr.ctx) {
        const auto* stream = input.ctx->streams[vr.stream];
        result.width = vr.ctx->width; result.height = vr.ctx->height;
        result.videoTimeBase = {stream->time_base.num, stream->time_base.den};
        const auto sar = stream->sample_aspect_ratio;
        if (sar.num > 0 && sar.den > 0) result.aspect = {sar.num, sar.den};
        for (int i = 0; i < stream->codecpar->nb_coded_side_data; ++i) {
            const auto& side = stream->codecpar->coded_side_data[i];
            if (side.type == AV_PKT_DATA_DISPLAYMATRIX && side.size >= 9 * sizeof(int32_t)) {
                const double angle = -av_display_rotation_get(reinterpret_cast<const int32_t*>(side.data));
                if (std::isfinite(angle)) result.rotation = (static_cast<int>(std::lround(angle / 90)) * 90 % 360 + 360) % 360;
            }
        }
        result.videoOrigin = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
        if(stream->avg_frame_rate.num>0) result.fps=av_q2d(stream->avg_frame_rate);
        result.origin = seconds(result.videoOrigin, stream->time_base);
    }
    if (ar.ctx) {
        const auto tb = input.ctx->streams[ar.stream]->time_base;
        result.audioTimeBase = {tb.num, tb.den};
        result.audioRate = ar.ctx->sample_rate;
        if (result.audioRate <= 0) throw std::runtime_error("Invalid audio sample rate.");
    }
    bool haveCursor = false;
    int64_t cursor = 0;
    int64_t lastVideoDuration = 0;
    const double reportedEnd = input.ctx->duration == AV_NOPTS_VALUE ? 0 : input.ctx->duration / double(AV_TIME_BASE);
    result.containerDuration=input.ctx->duration==AV_NOPTS_VALUE?0:input.ctx->duration;
    result.containerOrigin=input.ctx->start_time==AV_NOPTS_VALUE?0:input.ctx->start_time/double(AV_TIME_BASE);
    auto videoFrame = [&](AVFrame* frame) {
        if (cancelled()) return;
        if (frame->pts == AV_NOPTS_VALUE) throw std::runtime_error("Video without timestamps is unsupported.");
        if (!result.pts.empty() && frame->pts <= result.pts.back())
            throw std::runtime_error("Video timestamps are not increasing.");
        result.pts.push_back(frame->pts);
        lastVideoDuration = frame->duration;
        if (progress && result.pts.size() % 60 == 0 && reportedEnd > 0)
            progress(std::clamp(seconds(frame->pts, rational(result.videoTimeBase)) / reportedEnd, 0., .99));
    };
    auto audioFrame = [&](AVFrame* frame) {
        if (cancelled()) return;
        if (frame->pts == AV_NOPTS_VALUE || frame->sample_rate != result.audioRate)
            throw std::runtime_error("Audio without timestamps or with variable sample rate is unsupported.");
        const auto tb = rational(result.audioTimeBase);
        const long double raw = static_cast<long double>(frame->pts) * tb.num * result.audioRate / tb.den;
        const long double tolerance = static_cast<long double>(tb.num) * result.audioRate / tb.den + 1;
        int64_t begin = roundEven(raw);
        if (haveCursor && std::abs(raw - cursor) <= tolerance) begin = cursor;
        if (!result.anchors.empty() && (frame->pts <= result.anchors.back().pts || begin <= result.anchors.back().sample))
            throw std::runtime_error("Audio sample anchors are not increasing.");
        result.anchors.push_back({frame->pts, begin});
        cursor = begin + frame->nb_samples;
        haveCursor = true;
        if (!vr.ctx && progress && result.anchors.size() % 100 == 0 && reportedEnd > 0)
            progress(std::clamp(double(cursor) / result.audioRate / reportedEnd, 0., .99));
    };
    PacketOwner packet;
    int readResult = 0;
    while (!cancelled() && (readResult = av_read_frame(input.ctx, packet.p)) >= 0) {
        if (packet.p->stream_index == vr.stream) send(vr, packet.p, videoFrame);
        if (packet.p->stream_index == ar.stream) send(ar, packet.p, audioFrame);
        av_packet_unref(packet.p);
    }
    if (cancelled()) return {};
    if (readResult != AVERROR_EOF) check(readResult, "Index packets");
    if (vr.ctx) send(vr, nullptr, videoFrame);
    if (ar.ctx) send(ar, nullptr, audioFrame);
    if (vr.ctx && result.pts.empty()) throw std::runtime_error("No decodable video frames.");
    if (ar.ctx && result.anchors.empty()) throw std::runtime_error("No decodable audio samples.");
    result.audioEnd = cursor;
    if (!vr.ctx) {
        result.origin = double(result.anchors.front().sample) / result.audioRate;
        result.duration = double(cursor) / result.audioRate - result.origin;
    } else {
        // Match the current editor's container-end convention. No duration*fps counts.
        double end = reportedEnd;
        const auto tb = rational(result.videoTimeBase);
        if(lastVideoDuration<=0&&result.pts.size()>1)lastVideoDuration=result.pts.back()-result.pts[result.pts.size()-2];
        result.videoEndPts=result.pts.back()+std::max<int64_t>(1,lastVideoDuration);
        for (unsigned i = 0; i < input.ctx->nb_chapters; ++i) {
            if (cancelled()) throw std::runtime_error("Import cancelled.");
            const auto* chapter = input.ctx->chapters[i];
            const auto base = chapter->time_base;
            if (base.num <= 0 || base.den <= 0 || chapter->start == AV_NOPTS_VALUE ||
                av_compare_ts(chapter->start, base, result.videoOrigin, tb) <= 0 ||
                av_compare_ts(chapter->start, base, result.videoEndPts, tb) >= 0) continue;
            const auto* title = av_dict_get(chapter->metadata, "title", nullptr, 0);
            const double position = double(chapter->start) * base.num / base.den - result.origin;
            result.chapters.push_back({position, title ? title->value : ""});
        }
        std::ranges::stable_sort(result.chapters, {}, &Chapter::position);
        if (end <= seconds(result.pts.back(), tb)) {
            if (lastVideoDuration <= 0 && result.pts.size() > 1)
                lastVideoDuration = result.pts.back() - result.pts[result.pts.size() - 2];
            end = seconds(result.pts.back() + std::max<int64_t>(1, lastVideoDuration), tb);
        }
        result.duration = end - result.origin;
    }
    if (!(result.duration > 0) || !std::isfinite(result.duration)) throw std::runtime_error("Invalid source duration.");
    if (progress) progress(1.);
    return result;
}

double framePosition(const Index& source, double position) {
    if (!source.video || source.pts.empty()) return std::clamp(position, 0., source.duration);
    const double target = position + source.origin;
    const auto tb = rational(source.videoTimeBase);
    auto it = std::upper_bound(source.pts.begin(), source.pts.end(), target + 1e-9,
        [tb](double value, int64_t pts) { return value < seconds(pts, tb); });
    if (it != source.pts.begin()) --it;
    return std::max(0., seconds(*it, tb) - source.origin);
}

void video(const Index& source, double position, bool playing, Cancel cancelled,
           const std::function<bool(Frame&&)>& publish, const std::function<double()>& clock) {
    if (!source.video) return;
    Input input(source.path, cancelled);
    Reader reader(input.ctx, AVMEDIA_TYPE_VIDEO);
    const auto tb = rational(source.videoTimeBase);
    const double target = framePosition(source, position);
    seek(input, reader, decimalTimestamp(target + source.origin,tb));
    struct Scale { SwsContext* p = nullptr; ~Scale() { sws_freeContext(p); } } scale;
    std::vector<uint8_t> paddedRgb;
    try {
        decode(input, reader, [&](AVFrame* frame) {
            if (cancelled()) throw Stop{};
            if (frame->pts == AV_NOPTS_VALUE) throw std::runtime_error("Missing video timestamp after seek.");
            const double stamp = seconds(frame->pts, tb) - source.origin;
            if (stamp < target - 1e-6) return;
            auto next = std::upper_bound(source.pts.begin(), source.pts.end(), frame->pts);
            Frame result;
            result.position = stamp;
            result.end = next == source.pts.end() ? source.duration : seconds(*next, tb) - source.origin;
            if (playing && clock && result.end <= clock()) return;
            result.width = frame->width; result.height = frame->height;
            const size_t bytes = size_t(frame->width) * frame->height * 3;
            if (bytes > 512ULL * 1024 * 1024) throw std::runtime_error("Video frame exceeds the memory limit.");
            result.rgb.resize(bytes);
            scale.p = sws_getCachedContext(scale.p, frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                frame->width, frame->height, AV_PIX_FMT_RGB24, SWS_BICUBIC, nullptr, nullptr, nullptr);
            if (!scale.p) throw std::runtime_error("Cannot create RGB converter.");
            constexpr int alignment = 64;
            const int packedStride = frame->width * 3;
            const int alignedStride = (packedStride + alignment - 1) & -alignment;
            if (alignedStride != packedStride) paddedRgb.resize(size_t(alignedStride)*frame->height+alignment);
            uint8_t* dest[] = {alignedStride == packedStride ? result.rgb.data() : paddedRgb.data(), nullptr, nullptr, nullptr};
            int stride[] = {alignedStride, 0, 0, 0};
            check(sws_scale(scale.p, frame->data, frame->linesize, 0, frame->height, dest, stride), "Convert RGB");
            // The SIMD RGB converter may leave the right edge unwritten when rows are packed.
            if (alignedStride != packedStride) {
                for (int row = 0; row < frame->height; ++row)
                    std::copy_n(paddedRgb.data()+size_t(row)*alignedStride,packedStride,
                                result.rgb.data()+size_t(row)*packedStride);
            }
            if (!publish(std::move(result)) || !playing) throw Stop{};
        });
    } catch (const Stop&) {}
}

void thumbnails(const Index& source, const Cancel& cancelled,
                const std::function<void(Frame&&)>& publish) {
    if (!source.video) return;
    Input input(source.path, cancelled);
    Reader reader(input.ctx, AVMEDIA_TYPE_VIDEO, true);
    const auto timeBase = rational(source.videoTimeBase);
    const auto interval = std::max(2., source.duration / 599.);
    struct Scale { SwsContext* p = nullptr; ~Scale() { sws_freeContext(p); } } scale;
    double previous = -std::numeric_limits<double>::infinity();
    int count = 0;
    try {
        decode(input, reader, [&](AVFrame* frame) {
            if (cancelled()) throw Stop{};
            if (frame->pts == AV_NOPTS_VALUE || frame->width <= 0 || frame->height <= 0) return;
            const auto time = seconds(frame->pts, timeBase) - source.origin;
            if (time < previous + interval) return;
            const double factor = std::min(160. / frame->width, 90. / frame->height);
            Frame result;
            result.position = time;
            result.width = std::max(1, int(std::lround(frame->width * factor)));
            result.height = std::max(1, int(std::lround(frame->height * factor)));
            const int packedStride = result.width * 3;
            const int stride = (packedStride + 63) & ~63;
            std::vector<uint8_t> pixels(size_t(stride) * result.height + 64);
            uint8_t* dest[] = {pixels.data(), nullptr, nullptr, nullptr};
            const int strides[] = {stride, 0, 0, 0};
            scale.p = sws_getCachedContext(scale.p, frame->width, frame->height,
                static_cast<AVPixelFormat>(frame->format), result.width, result.height,
                AV_PIX_FMT_RGB24, SWS_BICUBIC, nullptr, nullptr, nullptr);
            if (!scale.p) throw std::runtime_error("Cannot create thumbnail converter.");
            check(sws_scale(scale.p, frame->data, frame->linesize, 0, frame->height, dest, strides),
                "Convert thumbnail");
            result.rgb.resize(size_t(packedStride) * result.height);
            for (int row = 0; row < result.height; ++row)
                std::copy_n(pixels.data() + size_t(row) * stride, packedStride,
                            result.rgb.data() + size_t(row) * packedStride);
            publish(std::move(result));
            previous = time;
            if (++count == 600) throw Stop{};
        });
    } catch (const Stop&) {}
}

void audio(const Index& source, double position, Cancel cancelled,
           const std::function<bool(std::vector<float>&&)>& publish, double sourceEnd, bool preview) {
    if (!source.audio) return;
    Input input(source.path, cancelled);
    Reader reader(input.ctx, AVMEDIA_TYPE_AUDIO);
    const auto tb = rational(source.audioTimeBase);
    const double absoluteStart = source.origin + position;
    int64_t cursor = roundEven(static_cast<long double>(absoluteStart) * 48000);
    const int64_t end = roundEven(static_cast<long double>(source.origin + (sourceEnd<0?source.duration:sourceEnd)) * 48000);
    const auto target = decimalTimestamp(absoluteStart,tb);
    if (preview) prepareMatroskaAudioSeek(input,reader.stream,source,std::max<int64_t>(0,target));
    if (cancelled()) return;
    seek(input,reader,target);
    struct Resampler { SwrContext* p = nullptr; ~Resampler() { swr_free(&p); } } swr;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    bool initialized = false;
    int64_t outputCursor = 0;
    auto silence = [&](int64_t until) {
        while (cursor < until && !cancelled()) {
            const auto count = std::min<int64_t>(4096, until - cursor);
            if (!publish(std::vector<float>(size_t(count) * 2, 0.f))) throw Stop{};
            cursor += count;
        }
    };
    auto converted = [&](int64_t begin, const std::vector<float>& samples, int count) {
        if (cancelled()) throw Stop{};
        const int64_t finish = std::min(end, begin + count);
        if (finish <= cursor) return;
        if (begin > cursor) silence(std::min(begin, end));
        const int64_t skip = std::max<int64_t>(0, cursor - begin);
        int64_t offset = skip;
        while (begin + offset < finish) {
            const int64_t frames = std::min<int64_t>(4096, finish - begin - offset);
            auto first = samples.begin() + offset * 2;
            if (!publish(std::vector<float>(first, first + frames * 2))) throw Stop{};
            offset += frames;
        }
        cursor = std::max(cursor, finish);
        if (cursor >= end) throw Stop{};
    };
    try {
        decode(input, reader, [&](AVFrame* frame) {
            if (cancelled()) throw Stop{};
            if (frame->sample_rate != source.audioRate) throw std::runtime_error("Audio sample rate changed.");
            const auto it = std::lower_bound(source.anchors.begin(), source.anchors.end(), frame->pts,
                [](const AudioAnchor& anchor, int64_t pts) { return anchor.pts < pts; });
            if (it == source.anchors.end() || it->pts != frame->pts)
                throw std::runtime_error("Audio timestamp not found in sample index.");
            if (!initialized) {
                check(swr_alloc_set_opts2(&swr.p, &stereo, AV_SAMPLE_FMT_FLT, 48000,
                    &frame->ch_layout, static_cast<AVSampleFormat>(frame->format), frame->sample_rate, 0, nullptr), "Create resampler");
                check(swr_init(swr.p), "Initialize resampler");
                outputCursor = av_rescale_q_rnd(it->sample, {1, source.audioRate}, {1, 48000}, AV_ROUND_NEAR_INF);
                initialized = true;
            }
            // Match PyAV AudioResampler: sample-anchor timestamps drive compensation/gaps.
            const int64_t stamp = swr_next_pts(swr.p, it->sample * int64_t(48000));
            const int capacity = swr_get_out_samples(swr.p, frame->nb_samples);
            check(capacity, "Resampler capacity");
            std::vector<float> samples(size_t(capacity) * 2);
            uint8_t* data[] = {reinterpret_cast<uint8_t*>(samples.data())};
            const int count = swr_convert(swr.p, data, capacity,
                const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
            check(count, "Resample audio");
            const int64_t begin = stamp == AV_NOPTS_VALUE ? outputCursor : roundEven(static_cast<long double>(stamp) / source.audioRate);
            converted(begin, samples, count);
            outputCursor = begin + count;
        });
        if (initialized && !cancelled()) {
            while (true) {
                std::vector<float> samples(8192);
                uint8_t* data[] = {reinterpret_cast<uint8_t*>(samples.data())};
                const int count = swr_convert(swr.p, data, 4096, nullptr, 0);
                check(count, "Flush resampler");
                if (!count) break;
                converted(outputCursor, samples, count);
                outputCursor += count;
            }
        }
        if (!cancelled()) silence(end);
    } catch (const Stop&) {}
}

int selfTest() {
    if(decimalTimestamp(69632./44100,{1,44100})!=69631)return 4;
    for (const auto [input, expected] : std::vector<std::pair<long double, int64_t>>{
        {.5L,0}, {1.5L,2}, {2.5L,2}, {-.5L,0}, {-1.5L,-2}, {-2.5L,-2}})
        if (roundEven(input) != expected) return 1;
    Index source;
    source.video = true; source.videoTimeBase = {1,1000}; source.videoOrigin = 100;
    source.origin = .1; source.duration = 1.; source.pts = {100,133,800};
    if (std::abs(framePosition(source,.4) - .033) > 1e-9) return 2;
    if (std::abs(framePosition(source,1.) - .7) > 1e-9) return 3;
    std::cout << "Sample rounding and irregular PTS navigation passed.\n";
    return 0;
}
}
