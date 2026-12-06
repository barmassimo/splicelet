#pragma once
#include "montage.h"
#include <QStringList>
#include <atomic>
#include <memory>
#include <mutex>
namespace exporting {
struct Normalization {
    double level = -1.;
    bool independent = false;
};
struct Spec {
    std::shared_ptr<const media::Index> source;
    std::vector<edit::Part> parts;
    double duration=0,start=0,end=0;
    montage::Sources sources;
    std::optional<std::vector<edit::Part>> audioParts;
    std::optional<std::vector<size_t>> activeSources;
    std::optional<Normalization> normalization;
    const std::vector<edit::Part>& partsFor(edit::Lane lane) const {
        return audioParts && lane == edit::Lane::Audio ? *audioParts : parts;
    }
};
struct Result { QString state,message; };
using Progress=std::function<void(double,const QString&)>;
QString ffmpegExecutable();
QString validateDestination(const QString& source,const QString& destination);
QStringList command(const Spec&,const QString& executable,const QString& pcm,const QString& rendered,
    const QString& transitions={},const QString& audioFilter={});
Result render(const Spec&,const QString& destination,const QString& executable,
    std::atomic<bool>& cancelled,std::mutex& finalizeLock,const Progress& progress={});
}
