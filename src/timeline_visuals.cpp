#include "timeline_visuals.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QSaveFile>
#include <QTransform>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <bit>
#include <climits>
#include <cmath>
#include <stdexcept>

namespace {
constexpr int sampleRate = 48000;
constexpr int maxBins = 2'000'000;
constexpr int maxThumbnails = 600;
constexpr int maxJpegBytes = 128 * 1024;
constexpr quint32 cacheVersion = 0x53505601;

struct Peak {
    float low = 0, high = 0;
    void include(Peak other) {
        low = std::min(low, other.low);
        high = std::max(high, other.high);
    }
};
struct Thumbnail {
    double time;
    QByteArray jpeg;
    QUrl url;
};
QString cachePath(const QString& directory, const media::Index& source, const project::SourceIdentity& identity) {
    const auto key = QByteArray::fromStdString(source.path).toHex() + ':' +
        QByteArray::number(qulonglong(identity.size)) + ':' +
        QByteArray::number(qlonglong(identity.modified.time_since_epoch().count()));
    return QDir(directory).filePath(QString::fromLatin1(QCryptographicHash::hash(key,QCryptographicHash::Sha256).toHex()) + ".bin");
}
}

struct TimelineVisuals::Data {
    int stride = 48;
    std::vector<std::vector<Peak>> levels{1};
    std::vector<Thumbnail> thumbs;

    void prepare(const media::Cancel& cancelled) {
        while (levels.back().size() > 1 && !cancelled()) {
            const auto& base = levels.back();
            std::vector<Peak> next((base.size() + 1) / 2);
            for (size_t i = 0; i < base.size(); ++i) next[i / 2].include(base[i]);
            levels.push_back(std::move(next));
        }
        for (auto& thumb : thumbs) {
            if (cancelled()) return;
            thumb.url = QUrl::fromEncoded("data:image/jpeg;base64," + thumb.jpeg.toBase64());
            thumb.jpeg.clear();
        }
    }

    Peak range(double left, double right) const {
        const auto count = levels.front().size();
        const auto scale = double(sampleRate) / stride;
        size_t first = size_t(std::clamp(std::floor(left * scale + 1e-7), 0., double(count)));
        const size_t last = size_t(std::clamp(std::ceil(right * scale - 1e-7), 0., double(count)));
        Peak result;
        while (first < last) {
            const auto fit = size_t(std::bit_width(last - first) - 1);
            const auto level = std::min(fit, size_t(std::countr_zero(first)));
            result.include(levels[level][first >> level]);
            first += size_t{1} << level;
        }
        return result;
    }

    void generate(const media::Index& source, const media::Cancel& cancelled) {
        if (source.audio) {
            const double samples = source.duration * sampleRate;
            const double binStride = std::max(48., std::ceil(samples / maxBins));
            if (binStride > INT_MAX) throw std::runtime_error("Source is too long for timeline previews.");
            stride = int(binStride);
            auto& base = levels.front();
            base.resize(size_t(std::clamp(std::ceil(samples / stride), 1., double(maxBins))));
            size_t frame = 0;
            media::audio(source, 0, cancelled, [&](std::vector<float>&& pcm) {
                for (size_t i = 0; i + 1 < pcm.size() && frame / stride < base.size(); i += 2, ++frame)
                    base[frame / stride].include({std::min(pcm[i], pcm[i + 1]), std::max(pcm[i], pcm[i + 1])});
                return !cancelled();
            });
        }
        if (!cancelled()) media::thumbnails(source, cancelled, [&](media::Frame&& frame) {
            QImage image(frame.rgb.data(), frame.width, frame.height, frame.width * 3, QImage::Format_RGB888);
            QByteArray jpeg;
            QBuffer buffer(&jpeg);
            buffer.open(QIODevice::WriteOnly);
            const auto rotated = source.rotation ? image.transformed(QTransform().rotate(source.rotation)) : image;
            if (rotated.save(&buffer, "JPEG", 65) && jpeg.size() <= maxJpegBytes)
                thumbs.push_back({frame.position, std::move(jpeg), {}});
        });
    }

    bool read(const QString& path, const media::Cancel& cancelled) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return false;
        QDataStream input(&file);
        quint32 version, count;
        qint32 step;
        input >> version >> step >> count;
        if (input.status() != QDataStream::Ok || version != cacheVersion || step < 48 || count > maxBins ||
            file.bytesAvailable() < qint64(count) * 8 + 4) return false;
        stride = step;
        levels.front().resize(count);
        input.setFloatingPointPrecision(QDataStream::SinglePrecision);
        for (auto& peak : levels.front()) {
            if (cancelled()) return false;
            input >> peak.low >> peak.high;
            if (!std::isfinite(peak.low) || !std::isfinite(peak.high) || peak.low > 0 || peak.high < 0)
                return false;
        }
        input.setFloatingPointPrecision(QDataStream::DoublePrecision);
        input >> count;
        if (input.status() != QDataStream::Ok || count > maxThumbnails) return false;
        for (quint32 i = 0; i < count; ++i) {
            if (cancelled()) return false;
            double time;
            quint32 size;
            input >> time >> size;
            if (input.status() != QDataStream::Ok || !std::isfinite(time) || size > maxJpegBytes ||
                !size || (!thumbs.empty() && time <= thumbs.back().time)) return false;
            auto jpeg = file.read(size);
            if (jpeg.size() != size || !jpeg.startsWith(QByteArray::fromHex("ffd8")) ||
                !jpeg.endsWith(QByteArray::fromHex("ffd9"))) return false;
            thumbs.push_back({time, std::move(jpeg), {}});
        }
        return file.atEnd();
    }

    void write(const QString& path, const media::Cancel& cancelled) const {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return;
        QDataStream output(&file);
        output << cacheVersion << qint32(stride) << quint32(levels.front().size());
        output.setFloatingPointPrecision(QDataStream::SinglePrecision);
        for (const auto& peak : levels.front()) {
            if (cancelled()) return;
            output << peak.low << peak.high;
        }
        output.setFloatingPointPrecision(QDataStream::DoublePrecision);
        output << quint32(thumbs.size());
        for (const auto& thumb : thumbs) {
            if (cancelled()) return;
            output << thumb.time << quint32(thumb.jpeg.size());
            output.writeRawData(thumb.jpeg.constData(), int(thumb.jpeg.size()));
        }
        if (!cancelled() && output.status() == QDataStream::Ok) file.commit();
    }
};

struct TimelineVisuals::Entry {
    std::shared_ptr<const media::Index> index;
    std::optional<project::SourceIdentity> identity;
    std::atomic<bool> cancelled = false;
    std::shared_ptr<const Data> result;
};

TimelineVisuals::TimelineVisuals(QString directory)
    : directory_(std::move(directory)), worker_([this](std::stop_token stop) { run(stop); }) {}
TimelineVisuals::~TimelineVisuals() { close(); }
void TimelineVisuals::close() {
    if (!worker_.joinable()) return;
    worker_.request_stop();
    condition_.notify_all();
    worker_.join();
}

void TimelineVisuals::sync(const montage::Sources& sources,
    const std::vector<std::optional<project::SourceIdentity>>& identities, const std::vector<size_t>& visible) {
    std::vector<std::shared_ptr<Entry>> next(sources.size());
    bool cleared = false;
    {
        std::lock_guard lock(mutex_);
        for (const auto id : visible) {
            if (id < entries_.size() && entries_[id] && entries_[id]->index == sources[id]) {
                next[id] = entries_[id];
                continue;
            }
            auto entry = std::make_shared<Entry>();
            entry->index = sources[id];
            entry->identity = identities[id];
            next[id] = entry;
            pending_.emplace_back(id, std::move(entry));
        }
        for (size_t id = 0; id < entries_.size(); ++id) {
            const auto& entry = entries_[id];
            if (entry && (id >= next.size() || entry != next[id])) {
                entry->cancelled = true;
                cleared = true;
            }
        }
        std::erase_if(pending_, [](const auto& job) { return job.second->cancelled.load(); });
        entries_ = std::move(next);
    }
    condition_.notify_one();
    if (cleared) Q_EMIT changed();
}

void TimelineVisuals::run(std::stop_token stop) {
    while (!stop.stop_requested()) {
        std::unique_lock lock(mutex_);
        if (!condition_.wait(lock, stop, [this] { return !pending_.empty(); })) return;
        auto [id, entry] = std::move(pending_.front());
        pending_.pop_front();
        lock.unlock();
        const auto cancelled = [&] { return stop.stop_requested() || entry->cancelled.load(); };
        try {
            const auto path = QString::fromStdString(entry->index->path);
            if (!entry->identity || project::sourceIdentity(path) != entry->identity) continue;
            const auto cached = cachePath(directory_, *entry->index, *entry->identity);
            auto result = std::make_shared<Data>();
            if (!result->read(cached, cancelled)) {
                if (cancelled()) continue;
                result = std::make_shared<Data>();
                result->generate(*entry->index, cancelled);
                if (cancelled() || project::sourceIdentity(path) != entry->identity) continue;
                if (QDir().mkpath(directory_)) result->write(cached, cancelled);
            }
            result->prepare(cancelled);
            if (cancelled() || project::sourceIdentity(path) != entry->identity) continue;
            QMetaObject::invokeMethod(this, [this, id, entry, result = std::move(result)] {
                if (id >= entries_.size() || entries_[id] != entry || !worker_.joinable()) return;
                entry->result = result;
                Q_EMIT changed();
            }, Qt::QueuedConnection);
        } catch (const std::exception&) {
            // A preview failure must leave the editing and playback paths available.
        }
    }
}

const TimelineVisuals::Data* TimelineVisuals::data(size_t source) const {
    return source < entries_.size() && entries_[source] ? entries_[source]->result.get() : nullptr;
}

QVariantList TimelineVisuals::waveform(const std::vector<edit::Part>& parts, double start, double end, int columns) const {
    columns = std::clamp(columns, 0, 4096);
    if (!columns || !std::isfinite(start) || !std::isfinite(end) || end <= start) return {};
    const double width = (end - start) / columns;
    std::vector<Peak> pixels(columns);
    bool found = false;
    for (const auto& part : parts) {
        const auto* visual = data(part.source);
        const auto begin = std::max(start, part.start.seconds());
        const auto finish = std::min(end, part.end.seconds());
        if (!visual || visual->levels.front().empty() || finish <= begin) continue;
        found = true;
        const auto offset = part.sourceStart.seconds() - part.start.seconds();
        for (int i = std::max(0, int((begin - start) / width));
             i < std::min(columns, int(std::ceil((finish - start) / width))); ++i) {
            const auto left = std::max(begin, start + i * width);
            const auto right = std::min(finish, start + (i + 1) * width);
            pixels[i].include(visual->range(left + offset, right + offset));
        }
    }
    QVariantList result;
    if (found) {
        result.reserve(columns * 2);
        for (const auto peak : pixels) result << peak.low << peak.high;
    }
    return result;
}

QVariantList TimelineVisuals::thumbnails(const std::vector<edit::Part>& parts, double clipStart, double tileDuration,
                                        qint64 firstTile, int columns) const {
    columns = std::clamp(columns, 0, 128);
    if (!columns || firstTile < 0 || !std::isfinite(tileDuration) || tileDuration <= 0) return {};
    QVariantList result;
    result.reserve(columns);
    for (int i = 0; i < columns; ++i) {
        const double time = clipStart + tileDuration * (double(firstTile) + i + .5);
        QUrl image;
        for (const auto& part : parts) {
            if (time < part.start.seconds() || time >= part.end.seconds()) continue;
            const auto* visual = data(part.source);
            if (!visual || visual->thumbs.empty()) continue;
            const auto sourceTime = part.sourceStart.seconds() + (time - part.start.seconds());
            auto it = std::upper_bound(visual->thumbs.begin(), visual->thumbs.end(), sourceTime,
                [](double time, const Thumbnail& thumb) { return time < thumb.time; });
            if (it != visual->thumbs.begin()) --it;
            image = it->url;
        }
        result.append(image);
    }
    return result;
}
