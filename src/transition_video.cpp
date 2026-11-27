#include "transition_video.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/mathematics.h>
}

#include <cmath>
#include <stdexcept>

namespace exporting {
namespace {
void check(int result,const char* operation) {
    if (result >= 0) return;
    char message[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(result,message,sizeof(message));
    throw std::runtime_error(std::string(operation)+": "+message);
}

struct Writer {
    AVFormatContext* output = nullptr;
    AVCodecContext* codec = nullptr;
    AVPacket* packet = nullptr;
    AVFrame* frame = nullptr;
    AVStream* stream = nullptr;

    ~Writer() {
        av_frame_free(&frame);
        av_packet_free(&packet);
        avcodec_free_context(&codec);
        if (output) {
            if (output->pb) avio_closep(&output->pb);
            avformat_free_context(output);
        }
    }

    void open(const QString& path,montage::Canvas canvas) {
        const auto filename = path.toUtf8();
        check(avformat_alloc_output_context2(&output,nullptr,"nut",filename.constData()),"Create transition container");
        auto* encoder = avcodec_find_encoder(AV_CODEC_ID_FFV1);
        if (!encoder) throw std::runtime_error("FFV1 transition encoder is unavailable.");
        codec = avcodec_alloc_context3(encoder);
        stream = avformat_new_stream(output,nullptr);
        packet = av_packet_alloc();
        frame = av_frame_alloc();
        if (!codec || !stream || !packet || !frame) throw std::bad_alloc();
        codec->width = canvas.width;
        codec->height = canvas.height;
        codec->pix_fmt = AV_PIX_FMT_BGR0;
        codec->time_base = {1,1000000};
        codec->framerate = av_d2q(canvas.fps,1000000);
        stream->time_base = codec->time_base;
        stream->avg_frame_rate = codec->framerate;
        if (output->oformat->flags & AVFMT_GLOBALHEADER) codec->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        check(avcodec_open2(codec,encoder,nullptr),"Open FFV1 transition encoder");
        check(avcodec_parameters_from_context(stream->codecpar,codec),"Set transition stream parameters");
        check(avio_open(&output->pb,filename.constData(),AVIO_FLAG_WRITE),"Open transition intermediate");
        check(avformat_write_header(output,nullptr),"Write transition header");
        frame->format = codec->pix_fmt;
        frame->width = codec->width;
        frame->height = codec->height;
        check(av_frame_get_buffer(frame,0),"Allocate transition frame");
    }

    void encode(AVFrame* source) {
        check(avcodec_send_frame(codec,source),"Encode transition frame");
        for (;;) {
            int result = avcodec_receive_packet(codec,packet);
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF) break;
            check(result,"Read transition packet");
            av_packet_rescale_ts(packet,codec->time_base,stream->time_base);
            packet->stream_index = stream->index;
            check(av_interleaved_write_frame(output,packet),"Write transition packet");
        }
    }

    void write(const media::Frame& pixels) {
        check(av_frame_make_writable(frame),"Prepare transition frame");
        for (int y=0; y < pixels.height; ++y) {
            auto* row = frame->data[0]+ptrdiff_t(y)*frame->linesize[0];
            const auto* rgb = pixels.rgb.data()+size_t(y)*pixels.width*3;
            for (int x=0; x < pixels.width; ++x) {
                row[x*4] = rgb[x*3+2];
                row[x*4+1] = rgb[x*3+1];
                row[x*4+2] = rgb[x*3];
                row[x*4+3] = 0;
            }
        }
        frame->pts = static_cast<int64_t>(std::nearbyint(pixels.position*1000000));
        encode(frame);
    }

    void finish() {
        encode(nullptr);
        check(av_write_trailer(output),"Finish transition container");
        check(avio_closep(&output->pb),"Close transition intermediate");
    }
};
}

void writeTransitions(const Spec& spec,const QString& path,media::Cancel cancel) {
    const auto output = montage::canvas(spec.sources);
    Writer writer;
    writer.open(path,output);
    montage::compositeVideo(spec.sources,output,spec.parts,spec.end,spec.start,true,cancel,
        [&](media::Frame&& frame) { writer.write(frame); return !cancel(); },{},true);
    if (!cancel()) writer.finish();
}
}
