#pragma once
#include "timeline.h"
#include <QString>
#include <filesystem>

namespace project {
struct SourceIdentity {
    uintmax_t size;
    std::filesystem::file_time_type modified;
    bool operator==(const SourceIdentity&) const = default;
};
struct Source {
    media::Index index;
    std::optional<SourceIdentity> identity;
};
struct Document {
    std::vector<Source> sources;
    std::vector<size_t> sourceOrder;
    edit::State timeline;
    double waveformGain = 1.;
    double volume = 1.;
};

std::optional<SourceIdentity> sourceIdentity(const QString& path);
bool validClipName(const QString& name);
Document read(const QString& path);
void write(const QString& path, const Document& document);
}
