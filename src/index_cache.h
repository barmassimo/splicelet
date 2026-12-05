#pragma once
#include "project.h"

namespace project {
QString indexCacheDirectory();
std::optional<media::Index> readCachedIndex(const QString& directory, const QString& path,
    const SourceIdentity& identity, const media::Cancel& cancelled);
void writeCachedIndex(const QString& directory, const media::Index& index,
    const SourceIdentity& identity, const media::Cancel& cancelled);
}
