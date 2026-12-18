#include "index_cache.h"
#include "build_info.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <cmath>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
}

namespace project {
namespace {
constexpr qsizetype digestSize = 32;
constexpr qsizetype maxCacheBytes = 128 * 1024 * 1024;
// Increment when index fields or inspection/timing rules change.
constexpr quint32 indexVersion = 2;

QString cacheFile(const QString& directory, const QString& path) {
    const auto key = QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex();
    return QDir(directory).filePath(QString::fromLatin1(key)+".index");
}
QByteArray cacheIdentity(const QString& path, const SourceIdentity& identity) {
    QByteArray bytes;
    QDataStream stream(&bytes,QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << indexVersion << quint32(avformat_version()) << quint32(avcodec_version()) << quint32(avutil_version()) << path
           << quint64(identity.size) << qint64(identity.modified.time_since_epoch().count());
    return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256);
}

template<typename Stream, typename Index>
void transferMetadata(Stream stream, Index& index) {
    stream(index.video,index.audio,index.width,index.height,index.audioRate,
        index.videoTimeBase.num,index.videoTimeBase.den,index.audioTimeBase.num,index.audioTimeBase.den,
        index.aspect.num,index.aspect.den,index.rotation,index.videoOrigin,index.audioEnd,
        index.origin,index.duration,index.fps,index.containerOrigin,index.containerDuration,index.videoEndPts);
}
}

QString indexCacheDirectory() {
    return QString::fromUtf8(INDEX_CACHE_DIRECTORY);
}

std::optional<media::Index> readCachedIndex(const QString& directory, const QString& path,
    const SourceIdentity& identity, const media::Cancel& cancelled) {
    if (cancelled()) return std::nullopt;
    QFile file(cacheFile(directory,path));
    if (!file.open(QIODevice::ReadOnly)) return std::nullopt;
    const auto size = file.size();
    if (size < 2*digestSize || size > maxCacheBytes) return std::nullopt;
    if (file.read(digestSize) != cacheIdentity(path,identity)) return std::nullopt;
    const auto digest = file.read(digestSize);
    auto payload = file.read(size-2*digestSize);
    if (!file.atEnd() || file.error() != QFileDevice::NoError || cancelled() ||
        digest != QCryptographicHash::hash(payload,QCryptographicHash::Sha256)) return std::nullopt;

    QBuffer buffer(&payload);
    buffer.open(QIODevice::ReadOnly);
    QDataStream stream(&buffer);
    stream.setVersion(QDataStream::Qt_6_0);
    media::Index index;
    index.path = path.toStdString();
    transferMetadata([&](auto&... fields) { (stream >> ... >> fields); },index);
    quint32 chapters = 0;
    stream >> chapters;
    for (quint32 i = 0; i < chapters; ++i) {
        if (cancelled()) return std::nullopt;
        double position;
        quint32 length;
        stream >> position >> length;
        if (stream.status() != QDataStream::Ok || !std::isfinite(position) || position <= 0 ||
            (!index.chapters.empty() && position < index.chapters.back().position) ||
            length > buffer.bytesAvailable()) return std::nullopt;
        index.chapters.push_back({position, buffer.read(length).toStdString()});
    }
    quint64 frames = 0, anchors = 0;
    stream >> frames >> anchors;
    if (stream.status() != QDataStream::Ok || frames > maxCacheBytes/8 || anchors > maxCacheBytes/16 ||
        frames*8+anchors*16 != quint64(buffer.bytesAvailable()) ||
        index.video != (frames != 0) || index.audio != (anchors != 0) || (!index.video && !index.audio) ||
        index.width <= 0 || index.height <= 0 || index.aspect.num <= 0 || index.aspect.den <= 0 ||
        (index.video && (index.videoTimeBase.num <= 0 || index.videoTimeBase.den <= 0)) ||
        (index.audio && (index.audioRate <= 0 || index.audioTimeBase.num <= 0 || index.audioTimeBase.den <= 0)) ||
        !std::isfinite(index.origin) || !std::isfinite(index.containerOrigin) ||
        !std::isfinite(index.duration) || index.duration <= 0 || !std::isfinite(index.fps) || index.fps <= 0)
        return std::nullopt;

    index.pts.reserve(size_t(frames));
    for (quint64 i = 0; i < frames; ++i) {
        if (i%4096 == 0 && cancelled()) return std::nullopt;
        qint64 pts;
        stream >> pts;
        if (pts == INT64_MIN || (i && pts <= index.pts.back())) return std::nullopt;
        index.pts.push_back(pts);
    }
    index.anchors.reserve(size_t(anchors));
    for (quint64 i = 0; i < anchors; ++i) {
        if (i%4096 == 0 && cancelled()) return std::nullopt;
        media::AudioAnchor anchor{};
        stream >> anchor.pts >> anchor.sample;
        if (anchor.pts == INT64_MIN ||
            (i && (anchor.pts <= index.anchors.back().pts || anchor.sample <= index.anchors.back().sample)))
            return std::nullopt;
        index.anchors.push_back(anchor);
    }
    if (stream.status() != QDataStream::Ok || (index.video && index.videoEndPts <= index.pts.back()) ||
        (index.audio && index.audioEnd < index.anchors.back().sample)) return std::nullopt;
    return index;
}

void writeCachedIndex(const QString& directory, const media::Index& index,
    const SourceIdentity& identity, const media::Cancel& cancelled) {
    if (cancelled() || index.pts.size() > maxCacheBytes/8 || index.anchors.size() > maxCacheBytes/16 ||
        index.pts.size()*8+index.anchors.size()*16 > maxCacheBytes-256) return;
    QByteArray payload;
    payload.reserve(qsizetype(index.pts.size()*8+index.anchors.size()*16+256));
    QDataStream stream(&payload,QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    transferMetadata([&](const auto&... fields) { (stream << ... << fields); },index);
    stream << quint32(index.chapters.size());
    for (const auto& chapter : index.chapters) {
        if (cancelled() || payload.size() + 12 + chapter.title.size() > maxCacheBytes) return;
        stream << chapter.position << quint32(chapter.title.size());
        stream.writeRawData(chapter.title.data(), int(chapter.title.size()));
    }
    if (payload.size() + index.pts.size()*8 + index.anchors.size()*16 + 16 > maxCacheBytes) return;
    stream << quint64(index.pts.size()) << quint64(index.anchors.size());
    for (size_t i = 0; i < index.pts.size(); ++i) {
        if (i%4096 == 0 && cancelled()) return;
        stream << qint64(index.pts[i]);
    }
    for (size_t i = 0; i < index.anchors.size(); ++i) {
        if (i%4096 == 0 && cancelled()) return;
        stream << qint64(index.anchors[i].pts) << qint64(index.anchors[i].sample);
    }
    const auto path = QString::fromStdString(index.path);
    if (stream.status() != QDataStream::Ok || cancelled() || !QDir().mkpath(directory)) return;
    QSaveFile file(cacheFile(directory,path));
    const auto key = cacheIdentity(path,identity);
    const auto digest = QCryptographicHash::hash(payload,QCryptographicHash::Sha256);
    if (file.open(QIODevice::WriteOnly) && file.write(key) == key.size() &&
        file.write(digest) == digest.size() && file.write(payload) == payload.size() &&
        !cancelled() && sourceIdentity(path) == identity) file.commit();
}
}
