#pragma once
#include "timeline.h"
namespace montage {
void video(const media::Index&,const std::vector<edit::Part>&,double duration,double position,bool playing,
    media::Cancel,const std::function<bool(media::Frame&&)>&,const std::function<double()>& clock={});
void audio(const media::Index&,const std::vector<edit::Part>&,double duration,double position,double end,
    media::Cancel,const std::function<bool(std::vector<float>&&)>&);
}
