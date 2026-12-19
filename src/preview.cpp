#include "preview.h"
#include "index_cache.h"
#include <QAudioFormat>
#include <QFileInfo>
#include <QDir>
#include <QMediaDevices>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSettings>
#include <QTransform>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <ranges>
#include <utility>

namespace {
QSettings recentProjectSettings() {
    // Keep reading and writing the existing recent-project list.
    return QSettings(QSettings::defaultFormat(),QSettings::UserScope,
        "SpliceletCppPrototype","Splicelet C++ Prototype");
}

edit::Lane track(int lane) { return lane == 1 ? edit::Lane::Audio : edit::Lane::Video; }

qint64 blackFramesBefore(double start, double end, double cadence,
                        qint64 limit = std::numeric_limits<qint64>::max()) {
    const auto offsets = std::views::iota(qint64{0},limit);
    const auto boundary = std::ranges::partition_point(offsets,[&](qint64 index) {
        return start+double(index)/cadence < end;
    });
    return qint64(boundary-offsets.begin());
}

struct PreparedSource {
    std::shared_ptr<media::Index> index;
    std::shared_ptr<edit::Model> timeline;
};
PreparedSource prepareSource(const QString& directory, const QString& path,
    const project::SourceIdentity& identity, const media::Cancel& cancelled, const media::Progress& progress = {}) {
    if (auto cached = project::readCachedIndex(directory,path,identity,cancelled)) {
        try {
            auto timeline = std::make_shared<edit::Model>(*cached,cancelled);
            return {std::make_shared<media::Index>(std::move(*cached)),std::move(timeline)};
        } catch (const std::runtime_error&) {
            // A cache entry can be discarded if it cannot produce an exact source grid.
        }
    }
    if (cancelled()) return {};
    auto index = std::make_shared<media::Index>(media::inspect(path.toStdString(),cancelled,progress));
    if (cancelled()) return {};
    auto timeline = std::make_shared<edit::Model>(*index,cancelled);
    project::writeCachedIndex(directory,*index,identity,cancelled);
    return {std::move(index),std::move(timeline)};
}

edit::Time spaceDuration(const QString& text) {
    static const QRegularExpression decimal(R"(\A(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)\z)");
    const auto value = text.trimmed();
    if (!decimal.match(value).hasMatch())
        throw std::invalid_argument("Enter a positive number of seconds using a decimal point.");
    const auto point = value.indexOf('.');
    const auto integer = point < 0 ? value : value.left(point);
    auto decimals = point < 0 ? QString{} : value.mid(point+1);
    while (decimals.endsWith('0')) decimals.chop(1);
    bool ok = true;
    const auto whole = integer.isEmpty() ? 0 : integer.toLongLong(&ok);
    if (!ok || decimals.size() > 18)
        throw std::overflow_error("The duration exceeds the supported exact time range.");
    int64_t denominator = 1;
    for (qsizetype digit = 0; digit < decimals.size(); ++digit) denominator *= 10;
    const auto fraction = decimals.isEmpty() ? edit::Time{} : edit::Time(decimals.toLongLong(),denominator);
    const auto duration = edit::Time(whole)+fraction;
    if (duration == edit::Time{})
        throw std::invalid_argument("Enter a positive number of seconds using a decimal point.");
    return duration;
}
}

FrameProvider::FrameProvider() : QQuickImageProvider(QQuickImageProvider::Image), image_(16,9,QImage::Format_RGB888) { image_.fill(Qt::black); }
QImage FrameProvider::requestImage(const QString&, QSize* size, const QSize&) {
    QMutexLocker lock(&mutex_);
    if (size) *size = image_.size();
    return image_;
}
void FrameProvider::put(QImage image) { QMutexLocker lock(&mutex_); image_ = std::move(image); }

Preview::Preview(FrameProvider* provider, bool muted, QString indexCacheDirectory, QObject* parent)
    : QObject(parent), provider_(provider), indexCacheDirectory_(std::move(indexCacheDirectory)),
      visuals_(QFileInfo(indexCacheDirectory_).dir().filePath("visuals")), outputDisabled_(muted) {
    importThread_ = std::jthread([this](std::stop_token stop) { runImport(stop); });
    videoThread_ = std::jthread([this](std::stop_token stop) { runDecoder(false,stop); });
    audioThread_ = std::jthread([this](std::stop_token stop) { runDecoder(true,stop); });
    connect(&timer_, &QTimer::timeout, this, &Preview::tick);
    timer_.setTimerType(Qt::PreciseTimer);
    timer_.start(8);
    audioStatus_ = outputDisabled_ ? "Muted (wall clock)" : "No source";
    recentProjects_ = recentProjectSettings().value("recentProjects").toStringList().mid(0,10);
    connect(this,&Preview::exportChanged,this,&Preview::changed);
    connect(this,&Preview::editChanged,this,&Preview::dirtyChanged);
    connect(this,&Preview::sourcesChanged,this,[this] {
        if (timeline_ && !closed_) visuals_.sync(sources_,sourceIdentities_,timeline_->sourceOrder());
    });
    connect(&visuals_,&TimelineVisuals::changed,this,[this] {
        ++visualsRevision_;
        Q_EMIT visualsChanged();
    });
}
Preview::~Preview() { close(); }
void Preview::close() {
    if (closed_) return;
    closed_ = true;
    visuals_.close();
    timer_.stop(); stopSink();
    cancelExport();
    if(exportThread_.joinable())exportThread_.join();
    ++generation_; ++importGeneration_;
    importThread_.request_stop(); videoThread_.request_stop(); audioThread_.request_stop();
    condition_.notify_all();
    importThread_.join(); videoThread_.join(); audioThread_.join();
}
bool Preview::hasVideo() const {
    return timeline_ && std::ranges::any_of(timeline_->sourceOrder(),[&](size_t id) { return sources_[id]->video; });
}
bool Preview::hasAudio() const {
    return timeline_ && std::ranges::any_of(timeline_->sourceOrder(),[&](size_t id) { return sources_[id]->audio; });
}
double Preview::displayAspect() const {
    if (fittedFrames_) {
        const auto canvas = montage::canvas(sources_);
        return double(canvas.width)/canvas.height;
    }
    if (!source_ || !source_->video) return 16./9;
    double aspect = double(source_->width) * source_->aspect.num / source_->aspect.den / source_->height;
    return source_->rotation % 180 ? 1. / aspect : aspect;
}
const std::shared_ptr<const media::Index>& Preview::primarySource() const {
    return sources_[*std::ranges::min_element(timeline_->sourceOrder())];
}
QString Preview::sourceName() const {
    return loaded() ? QFileInfo(QString::fromStdString(primarySource()->path)).fileName() : "No source";
}
QVariantList Preview::pendingSources() const {
    QVariantList rows;
    if (!importPath_.isEmpty())
        rows.append(QVariantMap{{"name",QFileInfo(importPath_).fileName()},{"active",true}});
    for (const auto& path : importQueue_)
        rows.append(QVariantMap{{"name",QFileInfo(path).fileName()},{"active",false}});
    return rows;
}
QVariantList Preview::importedSources() const {
    QVariantList result;
    if (!timeline_) return result;
    for (size_t id : timeline_->sourceOrder()) {
        const auto& source = *sources_[id];
        const QFileInfo file(QString::fromStdString(source.path));
        result.append(QVariantMap{{"index",int(id)},{"name",file.fileName()},{"path",file.filePath()},
            {"detail",source.video ? QString("%1 × %2").arg(source.width).arg(source.height) : QString("Audio · black video")},
            {"kind",source.video ? "Video" : "Audio"},
            {"durationText",formatTime(timeline_->sourceDuration(id).seconds())}});
    }
    return result;
}
QString Preview::formatTime(double seconds) const {
    const qint64 ms = qRound64(std::max(0.,seconds) * 1000);
    return QString("%1:%2:%3.%4").arg(ms/3600000,2,10,QChar('0')).arg(ms/60000%60,2,10,QChar('0'))
        .arg(ms/1000%60,2,10,QChar('0')).arg(ms%1000,3,10,QChar('0'));
}
void Preview::setStatus(QString message, bool error) {
    status_ = std::move(message);
    statusError_ = error;
}
void Preview::updateFrameIndex(const std::vector<edit::Part>& parts) {
    const double extent = duration();
    const bool composite = sources_.size() > 1 || montage::composed(parts,edit::Lane::Video);
    const double cadence = composite ? montage::canvas(sources_).fps : source_->fps;
    const double gapTolerance = composite ? 1e-9 : 1e-6;
    const auto sameTiming = [](const edit::Part& a, const edit::Part& b) {
        return a.start == b.start && a.end == b.end && a.range == b.range && a.source == b.source;
    };
    if (extent == indexedDuration_ && cadence == indexedCadence_ && composite == indexedComposite_ &&
        std::ranges::equal(parts,indexedParts_,sameTiming)) return;
    indexedDuration_ = extent;
    indexedCadence_ = cadence;
    indexedComposite_ = composite;
    indexedParts_ = parts;
    frameTimes_.clear();
    frameGaps_.clear();
    for (const auto& part : parts) {
        const auto& grid = timeline_->edges(edit::Clip{.source = part.source});
        const double offset = part.start.seconds()-part.sourceStart.seconds();
        for (auto index = part.range.first; index < part.range.end; ++index)
            frameTimes_.push_back(grid[index].seconds()+offset);
    }
    if (hasClips()) {
        for (const auto& interval : montage::intervals(parts,extent)) {
            const double start = interval.start.seconds(), end = interval.end.seconds();
            if (interval.count) {
                frameTimes_.push_back(start);
            } else if (end > start+gapTolerance) {
                // Black intervals have a synthetic cadence. Keep the sequence
                // compact even when a project contains a very long empty gap.
                frameGaps_.push_back({start,end,blackFramesBefore(start,end-gapTolerance,cadence)});
            }
        }
    }
    if (!std::ranges::is_sorted(frameTimes_)) std::ranges::sort(frameTimes_);
    frameTimes_.erase(std::unique(frameTimes_.begin(),frameTimes_.end(),[](double a, double b) {
        return b-a <= 1e-6;
    }),frameTimes_.end());
    Q_EMIT frameLabelChanged();
}
QString Preview::frameLabel() const {
    const double time = shownPosition_+1e-6;
    qint64 count = qint64(frameTimes_.size());
    qint64 current = std::upper_bound(frameTimes_.begin(),frameTimes_.end(),time)-frameTimes_.begin();
    for (const auto& gap : frameGaps_) {
        if (gap.count >= std::numeric_limits<qint64>::max()-count) return {};
        count += gap.count;
        if (time >= gap.end) current += gap.count;
        else if (time >= gap.start)
            current += blackFramesBefore(gap.start,time,indexedCadence_,gap.count);
    }
    return count ? QString("Frame %1 / %2").arg(std::max<qint64>(1,current)).arg(count) : QString{};
}
void Preview::setVolume(double value) {
    if (!std::isfinite(value)) return;
    value = std::clamp(value, 0., 2.);
    if (volume_ == value) return;
    volume_ = value;
    updateSinkVolume();
    Q_EMIT listeningChanged();
    Q_EMIT dirtyChanged();
}
void Preview::toggleMute() {
    muted_ = !muted_;
    updateSinkVolume();
    Q_EMIT listeningChanged();
}
void Preview::updateSinkVolume() {
    if (sink_) sink_->setVolume(muted_ ? 0.f : float(std::min(1., volume_)));
}
bool Preview::hasSourcePath(const QString& path) const {
    return timeline_ && std::ranges::any_of(timeline_->sourceOrder(),[&](size_t id) {
        return QString::fromStdString(sources_[id]->path).compare(path,Qt::CaseInsensitive) == 0;
    });
}
void Preview::open(const QUrl& url) { importUrls({url}); }
void Preview::importUrls(const QList<QUrl>& urls) {
    if (closed_ || exporting_ || openingProject_ || urls.isEmpty()) return;
    for (const auto& url : urls) {
        const QFileInfo file(url.toLocalFile());
        const auto path = url.isLocalFile() && file.isFile() ? file.canonicalFilePath() : QString{};
        if (path.isEmpty()) {
            importErrors_.append("Choose an existing local media file: " + url.toDisplayString(QUrl::PreferLocalFile));
            continue;
        }
        if (path.compare(importPath_,Qt::CaseInsensitive) == 0 || hasSourcePath(path) ||
            std::ranges::any_of(importQueue_,[&](const QString& queued) { return queued.compare(path,Qt::CaseInsensitive) == 0; }))
            continue;
        importQueue_.push_back(path);
    }
    if (!importing_) finishImport("Source is already imported.");
    else Q_EMIT pendingSourcesChanged();
}
bool Preview::startNextImport() {
    if (importQueue_.empty()) return false;
    importPath_ = std::move(importQueue_.front());
    importQueue_.pop_front();
    const auto generation = ++importGeneration_;
    importing_ = true; progress_ = 0;
    setStatus("Indexing: " + QFileInfo(importPath_).fileName());
    { std::lock_guard lock(mutex_); importJob_ = ImportJob{generation, importPath_.toStdString()}; }
    condition_.notify_all();
    return true;
}
void Preview::finishImport(const QString& message) {
    if (!startNextImport()) {
        importing_ = false; importPath_.clear();
        setStatus(importErrors_.isEmpty() ? message : importErrors_.join(" | "),!importErrors_.isEmpty());
        importErrors_.clear();
    }
    Q_EMIT pendingSourcesChanged();
    Q_EMIT changed();
}
void Preview::cancelImport() {
    if (!importing_) return;
    ++importGeneration_;
    { std::lock_guard lock(mutex_); importJob_.reset(); }
    importQueue_.clear(); importPath_.clear(); importErrors_.clear();
    setStatus(openingProject_ ? "Project opening cancelled." : "Import cancelled.");
    importing_ = false; openingProject_ = false; progress_ = 0;
    Q_EMIT pendingSourcesChanged();
    condition_.notify_all(); Q_EMIT changed();
}
QString Preview::projectName() const {
    return projectUrl_.isEmpty() ? QString("Untitled") : QFileInfo(projectUrl_.toLocalFile()).completeBaseName();
}
void Preview::rememberProject(const QUrl& url) {
    projectUrl_ = url;
    const auto path = url.toLocalFile();
    recentProjects_.removeIf([&](const QString& entry) { return entry.compare(path,Qt::CaseInsensitive) == 0; });
    recentProjects_.prepend(path);
    if (recentProjects_.size() > 10) recentProjects_.removeLast();
    recentProjectSettings().setValue("recentProjects",recentProjects_);
    Q_EMIT projectChanged();
}
void Preview::showProjectError(const QString& message) {
    setStatus(message,true);
    Q_EMIT changed();
    Q_EMIT projectError(message);
}
bool Preview::saveProject(const QUrl& url) {
    if (!canSaveProject() || !url.isLocalFile()) return false;
    const QFileInfo file(url.toLocalFile());
    if (file.suffix().compare("splicelet",Qt::CaseInsensitive) != 0) {
        showProjectError("Choose a project filename ending in .splicelet.");
        return false;
    }
    try {
        project::Document document;
        document.timeline = timeline_->state();
        document.waveformGain = waveformGain_;
        document.volume = volume_;
        document.sourceOrder = timeline_->sourceOrder();
        const std::set<size_t> visible(document.sourceOrder.begin(),document.sourceOrder.end());
        std::erase_if(document.timeline.markers,[&](const auto& marker) { return !visible.contains(marker.source); });
        const std::filesystem::path destination(file.absoluteFilePath().toStdWString());
        for (size_t id = 0; id < sources_.size(); ++id) {
            const auto& index = *sources_[id];
            const auto sourcePath = QString::fromStdString(index.path);
            if (!sourcePath.isEmpty()) {
                std::error_code error;
                if (std::filesystem::equivalent(destination,std::filesystem::path(sourcePath.toStdWString()),error))
                    throw std::runtime_error("A project file cannot replace a source file.");
            }
            project::Source record;
            record.index.video = index.video;
            record.index.audio = index.audio;
            record.index.width = index.width;
            record.index.height = index.height;
            record.index.fps = index.fps;
            record.index.videoTimeBase.den = index.videoTimeBase.den;
            record.index.audioRate = index.audioRate;
            if (visible.contains(id)) {
                if (project::sourceIdentity(sourcePath) != sourceIdentities_[id])
                    throw std::runtime_error(("Source is missing or has changed: " + sourcePath).toStdString());
                record.index.path = index.path;
                record.identity = sourceIdentities_[id];
            }
            document.sources.push_back(std::move(record));
        }
        project::write(file.absoluteFilePath(),document);
        timeline_->markSaved();
        savedWaveformGain_ = waveformGain_;
        savedVolume_ = volume_;
        rememberProject(QUrl::fromLocalFile(QFileInfo(file.absoluteFilePath()).canonicalFilePath()));
        setStatus("Saved project: " + file.fileName());
        Q_EMIT editChanged();
        Q_EMIT changed();
        return true;
    } catch (const std::exception& error) {
        showProjectError(QString::fromUtf8(error.what()));
        return false;
    }
}
void Preview::openRecentProject(const QString& path) {
    openProject(QUrl::fromLocalFile(path));
}
void Preview::newProject() {
    if (closed_ || importing_ || exporting_) return;
    ++generation_;
    previewClock_.store(-1.);
    {
        std::lock_guard lock(mutex_);
        videoJob_.reset(); audioJob_.reset();
        frames_.clear(); audio_.clear(); audioSamples_ = 0;
        videoError_.clear(); audioError_.clear();
        videoEof_ = audioEof_ = true;
    }
    condition_.notify_all();
    stopSink(); sink_.reset();
    audioStatus_ = outputDisabled_ ? "Muted (wall clock)" : "No source";
    playing_ = buffering_ = prepared_ = frameReady_ = liveSeek_ = fittedFrames_ = false;
    playbackVideoParts_.reset(); playbackAudioParts_.reset(); playbackLoopEnd_.reset();
    playbackDuration_ = position_ = base_ = shownPosition_ = 0.;
    progress_ = importMs_ = seekMs_ = 0.;
    indexedParts_.clear(); frameTimes_.clear(); frameGaps_.clear(); indexedDuration_ = -1.;
    backwardBoundaryTimer_.invalidate();
    updateLoopSelection(false);
    timeline_.reset(); source_.reset(); sources_.clear(); sourceIdentities_.clear();
    visuals_.sync({}, {}, {});
    projectUrl_ = QUrl{};
    waveformGain_ = savedWaveformGain_ = volume_ = savedVolume_ = 1.;
    pendingExport_.reset(); exportStatus_.clear(); exportProgress_ = 0.; exportStatusError_ = false;
    QImage black(1,1,QImage::Format_RGB888);
    black.fill(Qt::black);
    provider_->put(black);
    ++revision_;
    setStatus("Import a source to begin.");
    Q_EMIT projectChanged();
    Q_EMIT sourcesChanged();
    Q_EMIT editChanged();
    Q_EMIT timelineViewReset();
    Q_EMIT waveformGainChanged();
    Q_EMIT listeningChanged();
    Q_EMIT frameChanged();
    Q_EMIT frameLabelChanged();
    Q_EMIT exportChanged();
}
void Preview::openProject(const QUrl& url) {
    if (closed_ || exporting_ || importing_) return;
    const QFileInfo file(url.toLocalFile());
    const auto path = url.isLocalFile() && file.isFile() ? file.canonicalFilePath() : QString{};
    if (path.isEmpty()) {
        showProjectError("Cannot find project: " + url.toDisplayString(QUrl::PreferLocalFile));
        return;
    }
    const auto id = ++importGeneration_;
    openingProject_ = true;
    importing_ = true;
    progress_ = 0;
    setStatus("Opening project: " + file.fileName());
    { std::lock_guard lock(mutex_); importJob_ = ImportJob{id,path.toStdString(),true}; }
    condition_.notify_all();
    Q_EMIT changed();
}
void Preview::loadProject(const ImportJob& job, const media::Cancel& stale) {
    QElapsedTimer elapsed;
    elapsed.start();
    try {
        const auto path = QString::fromStdString(job.path);
        auto document = project::read(path);
        const std::set<size_t> visible(document.sourceOrder.begin(),document.sourceOrder.end());
        montage::Sources indexes;
        std::vector<std::vector<edit::Time>> grids;
        std::vector<std::optional<project::SourceIdentity>> identities;
        for (auto& source : document.sources) {
            if (stale()) return;
            if (visible.contains(indexes.size()) != source.identity.has_value())
                throw std::runtime_error("Invalid project source catalog.");
            identities.push_back(source.identity);
            if (!source.identity) {
                // Removed slots still contribute to canvas and timing metadata.
                indexes.push_back(std::make_shared<media::Index>(std::move(source.index)));
                grids.emplace_back();
                continue;
            }
            const auto sourcePath = QString::fromStdString(source.index.path);
            const auto inspectIdentity = [&] {
                if (project::sourceIdentity(sourcePath) != source.identity)
                    throw std::runtime_error(("Source is missing or has changed: " + sourcePath).toStdString());
            };
            inspectIdentity();
            auto [index,timeline] = prepareSource(indexCacheDirectory_,sourcePath,*source.identity,stale);
            if (stale()) return;
            grids.push_back(timeline->takeGrid());
            inspectIdentity();
            indexes.push_back(std::move(index));
        }
        auto timeline = std::make_shared<edit::Model>(indexes.front()->fps,std::move(grids),
            std::move(document.sourceOrder),std::move(document.timeline));
        if (stale()) return;
        const auto ms = elapsed.elapsed();
        QMetaObject::invokeMethod(this, [this,id=job.generation,path,ms,timeline=std::move(timeline),
            gain=document.waveformGain,volume=document.volume,
            indexes=std::move(indexes),identities=std::move(identities)]() mutable {
            if (id != importGeneration_ || closed_) return;
            timeline_ = std::move(timeline);
            updateLoopSelection(false);
            indexedDuration_ = -1.;
            sources_ = std::move(indexes);
            sourceIdentities_ = std::move(identities);
            source_ = sources_.front();
            waveformGain_ = savedWaveformGain_ = gain;
            volume_ = savedVolume_ = volume;
            importing_ = false;
            openingProject_ = false;
            progress_ = 1;
            importMs_ = double(ms);
            setupSink();
            request(0,false);
            rememberProject(QUrl::fromLocalFile(path));
            setStatus("Opened project: " + QFileInfo(path).fileName());
            Q_EMIT timelineViewReset();
            Q_EMIT sourcesChanged();
            Q_EMIT waveformGainChanged();
            Q_EMIT listeningChanged();
            Q_EMIT editChanged();
            Q_EMIT changed();
        }, Qt::QueuedConnection);
    } catch (const std::exception& error) {
        if (stale()) return;
        QMetaObject::invokeMethod(this, [this,id=job.generation,message=QString::fromUtf8(error.what())] {
            if (id != importGeneration_ || closed_) return;
            importing_ = false;
            openingProject_ = false;
            progress_ = 0;
            showProjectError(message);
        }, Qt::QueuedConnection);
    }
}
void Preview::runImport(std::stop_token stop) {
    while (!stop.stop_requested()) {
        ImportJob job;
        { std::unique_lock lock(mutex_);
          condition_.wait(lock, [&] { return stop.stop_requested() || importJob_.has_value(); });
          if (stop.stop_requested()) return;
          job = std::move(*importJob_); importJob_.reset(); }
        auto stale = [&] { return stop.stop_requested() || job.generation != importGeneration_.load(); };
        if (job.project) {
            loadProject(job,stale);
            continue;
        }
        QElapsedTimer elapsed; elapsed.start();
        try {
            const auto path = QString::fromStdString(job.path);
            const auto identity = project::sourceIdentity(path);
            if (!identity) throw std::runtime_error("The source file is unavailable.");
            auto [index,timeline] = prepareSource(indexCacheDirectory_,path,*identity,stale,[this,id=job.generation](double progress) {
                QMetaObject::invokeMethod(this, [this,id,progress] {
                    if (id != importGeneration_ || closed_) return;
                    progress_ = progress; Q_EMIT changed();
                }, Qt::QueuedConnection);
            });
            if (stale()) continue;
            if (project::sourceIdentity(path) != identity) throw std::runtime_error("The source file changed during indexing.");
            const auto ms = elapsed.elapsed();
            QMetaObject::invokeMethod(this, [this,id=job.generation,index,timeline,identity,ms] {
                if (id != importGeneration_ || closed_) return;
                const auto name = QFileInfo(importPath_).fileName();
                try {
                    sources_.reserve(sources_.size() + 1);
                    sourceIdentities_.reserve(sourceIdentities_.size() + 1);
                    const bool first = !timeline_;
                    const bool firstInCatalog = !loaded();
                    const bool hadAudio = hasAudio();
                    auto sourceId = size_t{0};
                    if (first) {
                        timeline_ = timeline;
                        source_ = index;
                    } else {
                        sourceId = timeline_->addSource(timeline->takeGrid());
                    }
                    sources_.push_back(index);
                    sourceIdentities_.push_back(identity);
                    if (!first && firstInCatalog)
                        timeline_->place(sourceId,std::nullopt,index->video ? edit::Lane::Video : edit::Lane::Audio);
                    importMs_ = double(ms); progress_ = 1;
                    if (first || !sink_ || hadAudio != hasAudio()) setupSink();
                    request(position_,playing_);
                    Q_EMIT timelineViewReset();
                } catch (const std::exception& error) {
                    importErrors_.append("Import failed for " + name + ": " + QString::fromUtf8(error.what()));
                }
                Q_EMIT sourcesChanged();
                Q_EMIT editChanged();
                finishImport("Added to Sources: " + name);
            }, Qt::QueuedConnection);
        } catch (const std::exception& error) {
            if (stale()) continue;
            QMetaObject::invokeMethod(this, [this,id=job.generation,message=QString::fromUtf8(error.what())] {
                if (id != importGeneration_ || closed_) return;
                importErrors_.append("Import failed for " + QFileInfo(importPath_).fileName() + ": " + message);
                finishImport({});
            }, Qt::QueuedConnection);
        }
    }
}
void Preview::runDecoder(bool audio, std::stop_token stop) {
    while (!stop.stop_requested()) {
        Request job;
        { std::unique_lock lock(mutex_);
          auto& pending = audio ? audioJob_ : videoJob_;
          condition_.wait(lock, [&] { return stop.stop_requested() || pending.has_value(); });
          if (stop.stop_requested()) return;
          job = std::move(*pending); pending.reset(); }
        auto stale = [&] { return stop.stop_requested() || job.generation != generation_.load(); };
        try {
            if (audio) {
                auto publish = [&](std::vector<float>&& samples) {
                    std::unique_lock lock(mutex_);
                    condition_.wait(lock, [&] { return stale() || audioSamples_ + samples.size() <= 48000; });
                    if (stale()) return false;
                    audioSamples_ += samples.size(); audio_.push_back(std::move(samples)); return true;
                };
                montage::compositeAudio(job.sources,*job.parts,job.duration,job.position,job.audioEnd,stale,publish,true);
            } else {
                auto publish = [&](media::Frame&& frame) {
                    std::unique_lock lock(mutex_);
                    condition_.wait(lock, [&] { return stale() || frames_.size() < 6; });
                    if (stale()) return false;
                    frames_.push_back(std::move(frame)); return true;
                };
                auto clock = [this] { return previewClock_.load(); };
                const bool composite = job.sources.size() > 1 || montage::composed(*job.parts,edit::Lane::Video);
                if (composite)
                    montage::compositeVideo(job.sources,montage::canvas(job.sources),*job.parts,job.duration,
                                            job.position,true,stale,publish,clock);
                else
                    montage::video(*job.source,*job.parts,job.duration,job.position,true,stale,publish,clock);
            }
        } catch (const std::exception& error) {
            std::lock_guard lock(mutex_);
            if (!stale()) (audio ? audioError_ : videoError_) = QString::fromUtf8(error.what());
        }
        { std::lock_guard lock(mutex_);
          if (!stale()) { if (audio) audioEof_ = true; else videoEof_ = true; } }
    }
}
void Preview::stopSink() {
    if (io_) sink_->reset();
    io_ = nullptr; audioPending_.clear(); boostedAudio_.clear(); audioWrittenBytes_ = 0; started_ = false;
    meter_.reset();
    meterTime_ = 0.;
    Q_EMIT meterChanged();
}
void Preview::setupSink() {
    stopSink(); sink_.reset();
    audioStatus_ = outputDisabled_ ? "Muted (wall clock)" : "No audio output (wall clock)";
    if (!hasAudio() || outputDisabled_) return;
    const auto device = QMediaDevices::defaultAudioOutput();
    if (device.isNull()) return;
    QAudioFormat format; format.setSampleRate(48000); format.setChannelCount(2); format.setSampleFormat(QAudioFormat::Float);
    int16_ = false;
    if (!device.isFormatSupported(format)) { format.setSampleFormat(QAudioFormat::Int16); int16_ = true; }
    if (!device.isFormatSupported(format)) return;
    sink_ = std::make_unique<QAudioSink>(device,format);
    sink_->setBufferSize(48000 * 2 * (int16_ ? 2 : 4) / 5);
    updateSinkVolume();
    audioStatus_ = int16_ ? "Stereo 48 kHz / int16" : "Stereo 48 kHz / float";
}
void Preview::request(double position, bool playing, RequestKind kind) {
    if (!source_ || closed_) return;
    if (kind != RequestKind::BoundaryNavigation) backwardBoundaryTimer_.invalidate();
    const auto extent = duration();
    position_ = std::clamp(position,0.,extent);
    std::optional<double> loopEnd;
    if (playing && loopRange_) {
        const auto [start, end] = *loopRange_;
        if (position_ < start || position_ >= end) position_ = start;
        loopEnd = end;
    }
    auto parts = std::make_shared<const std::vector<edit::Part>>(timeline_->parts());
    auto audioParts = sink_ && !lanesLinked()
        ? std::make_shared<const std::vector<edit::Part>>(timeline_->parts(edit::Lane::Audio)) : parts;
    const bool keepClock = kind == RequestKind::Edit && !loopEnd && !playbackLoopEnd_ && playing && hasClips() && started_ &&
        position_ < extent && position_ == previewClock_.load();
    if (keepClock && extent == playbackDuration_ && playbackVideoParts_ && playbackAudioParts_) {
        // Keep the existing decoder jobs if the edit only affects completed
        // parts. In a video gap, an earlier edge can change the black cadence.
        const auto remaining = [cutoff = position_ - 1. / 48000](const std::vector<edit::Part>& lane) {
            return lane | std::views::filter([cutoff](const edit::Part& part) { return part.end.seconds() > cutoff; });
        };
        const auto coversPosition = [this](const edit::Part& part) {
            return part.start.seconds() <= position_ && position_ < part.end.seconds();
        };
        if (std::ranges::any_of(*parts,coversPosition) &&
            std::ranges::equal(remaining(*parts),remaining(*playbackVideoParts_)) &&
            (!sink_ || std::ranges::equal(remaining(*audioParts),remaining(*playbackAudioParts_)))) {
            updateFrameIndex(*parts);
            Q_EMIT changed();
            return;
        }
    }
    const auto gen = ++generation_;
    prepared_ = hasClips();
    frameReady_ = false;
    playing_ = playing && prepared_;
    liveSeek_ = (kind == RequestKind::Navigation || kind == RequestKind::BoundaryNavigation) &&
        playing_ && position_ < extent;
    double audioPosition = position_;
    if (keepClock) {
        if (io_) {
            // Replace only PCM that has not been submitted to the device.
            // Finish any partially written stereo frame on the old mix.
            const int frameBytes = int16_ ? 4 : 8;
            const auto remaining = (frameBytes - audioWrittenBytes_ % frameBytes) % frameBytes;
            audioPending_.truncate(remaining);
            if (!boostedAudio_.isEmpty()) boostedAudio_.truncate(remaining);
            audioPosition = (std::nearbyint(base_ * 48000) + (audioWrittenBytes_ + remaining) / frameBytes) / 48000;
        }
    } else {
        previewClock_.store(liveSeek_ ? position_ : -1.);
        base_ = position_;
    }
    buffering_ = prepared_ && !keepClock && !liveSeek_;
    seekTimer_.start();
    if (keepClock) setStatus("Playing");
    else setStatus(playing_ && !liveSeek_ ? "Buffering..." : "Seeking...");
    playbackLoopEnd_ = loopEnd;
    const double audioEnd = loopEnd.value_or(extent);
    const bool renderAudio = prepared_ && sink_ && audioPosition < audioEnd;
    updateFrameIndex(*parts);
    playbackVideoParts_ = parts;
    playbackAudioParts_ = audioParts;
    playbackDuration_ = extent;
    { std::lock_guard lock(mutex_);
      frames_.clear(); audio_.clear(); audioSamples_ = 0; videoError_.clear(); audioError_.clear();
      Request job{gen,source_,position_,std::move(parts),extent,sources_,audioEnd};
      fittedFrames_ = sources_.size() > 1 || montage::composed(*job.parts,edit::Lane::Video);
      videoEof_ = !prepared_; audioEof_ = !renderAudio;
      videoJob_ = prepared_ ? std::optional<Request>(job) : std::nullopt;
      job.parts = std::move(audioParts);
      job.position = audioPosition;
      audioJob_ = !audioEof_ ? std::optional<Request>(job) : std::nullopt; }
    // Let the new readers start while the device discards the old audio.
    condition_.notify_all();
    if (!keepClock) stopSink();
    if (!prepared_) {
        QImage black(640,360,QImage::Format_RGB888); black.fill(Qt::black); provider_->put(black);
        ++revision_; Q_EMIT frameChanged();
    }
    Q_EMIT changed();
}
void Preview::toggle() {
    if (!source_ || importing_ || !hasClips()) return;
    if (playing_) {
        request(position_,false);
    } else if (loopEnabled()) {
        request(position_,true);
    } else if (position_ >= duration() - 1e-6) {
        request(0.,true);
    } else if (!prepared_) {
        request(position_,true);
    } else {
        playing_ = buffering_ = true;
        setStatus("Buffering...");
        tick();
        if (buffering_) Q_EMIT changed();
    }
}
bool Preview::updateLoopSelection(bool enabled) {
    const auto range = enabled ? timeline_->selectionWindow() : std::nullopt;
    if (range == loopRange_) return false;
    const bool wasEnabled = loopEnabled();
    loopRange_ = range;
    if (wasEnabled != loopEnabled()) Q_EMIT loopChanged();
    return true;
}
void Preview::toggleLoop() {
    if (importing_ || !selectionCount()) return;
    if (updateLoopSelection(!loopEnabled()) && playing_)
        request(position_,true,RequestKind::Navigation);
}
void Preview::seek(double position) {
    if (!source_ || importing_ || !std::isfinite(position)) return;
    backwardBoundaryTimer_.invalidate();
    position = std::clamp(position,0.,duration());
    if (position < duration()) position = timeline_->snap(position);
    if (liveSeek_ && position == base_) return;
    request(position,playing_,RequestKind::Navigation);
}
void Preview::seekChapter(double position) {
    if (!source_ || importing_ || !std::isfinite(position)) return;
    // A chapter can fall between frame boundaries or outside the active loop.
    const bool insideLoop = !loopRange_ || (position >= loopRange_->first && position < loopRange_->second);
    request(position, playing_ && insideLoop, RequestKind::Navigation);
}
void Preview::jump(double seconds) {
    if (!hasClips() || importing_) return;
    const double target = std::clamp(position_+seconds,0.,duration());
    if (target >= duration()) {
        request(timeline_->step(duration(),-1),playing_,RequestKind::Navigation);
        return;
    }
    const double before = timeline_->snap(target);
    const double after = timeline_->step(before,1);
    const double nearest = after > before && after-target < target-before ? after : before;
    request(nearest,playing_ && nearest < duration(),RequestKind::Navigation);
}
void Preview::step(int direction) {
    if (!source_ || importing_) return;
    request(timeline_->step(position_,direction),false);
}
bool Preview::seekText(const QString& text) {
    if (!timeline_ || importing_) return false;
    const auto parts = text.trimmed().split(':');
    double seconds = 0;
    bool valid = parts.size() <= 3;
    for (const auto& part : parts) {
        bool converted = false;
        seconds = seconds * 60 + part.toDouble(&converted);
        valid = valid && converted;
    }
    if (valid && std::isfinite(seconds) && seconds >= 0 && seconds <= duration()) {
        seek(seconds);
        return true;
    }
    setStatus("Invalid time. Use hh:mm:ss.mmm or seconds with a decimal point.",true);
    Q_EMIT changed();
    return false;
}
void Preview::jumpBoundary(int direction) {
    if (!timeline_ || importing_ || direction == 0) return;
    constexpr auto repeatWindowMs = 1000;
    const bool chainBackward = playing_ && direction < 0;
    const bool repeat = chainBackward && backwardBoundaryTimer_.isValid() &&
        backwardBoundaryTimer_.elapsed() < repeatWindowMs;
    const double from = repeat ? lastBackwardBoundary_ : position_;
    const double target = timeline_->boundary(from, direction > 0 ? 1 : -1);
    if (chainBackward) {
        lastBackwardBoundary_ = target;
        backwardBoundaryTimer_.start();
    } else {
        backwardBoundaryTimer_.invalidate();
    }
    if (target != from)
        request(target, playing_ && target < duration(),
            chainBackward ? RequestKind::BoundaryNavigation : RequestKind::Navigation);
}
QVariantMap Preview::selectionRange() const {
    const auto range = timeline_ ? timeline_->selectionWindow() : std::nullopt;
    return {{"start", range ? range->first : 0.}, {"end", range ? range->second : duration()}};
}
QVariantList Preview::manualMarkers() const {
    QVariantList result;
    if (!timeline_ || timeline_->state().markers.empty()) return result;
    const auto& markers = timeline_->state().markers;
    for (const auto& part : timeline_->parts(edit::Lane::Video)) {
        const double start = part.sourceStart.seconds(), end = part.sourceEnd.seconds();
        for (size_t i = 0; i < markers.size(); ++i) {
            const auto& marker = markers[i];
            if (marker.source != part.source || marker.position < start || marker.position >= end) continue;
            result.append(QVariantMap{{"marker",int(i)},{"time",part.start.seconds() + (marker.position - start)},
                {"sourceTime",marker.position},{"start",part.start.seconds()},{"end",part.end.seconds()},
                {"title",QString::fromStdString(marker.title)}});
        }
    }
    return result;
}
void Preview::addMarker(double time, int clip) {
    if (!timeline_ || importing_ || !std::isfinite(time)) return;
    const auto& state = timeline_->state();
    // At overlaps prefer the selected video clip, then the uppermost (later) clip.
    const edit::Clip* target = nullptr;
    for (size_t i = 0; i < state.clips.size(); ++i) {
        const auto& c = state.clips[i];
        if ((clip >= 0 && size_t(clip) != i) || time < c.start.seconds() || time >= timeline_->end(c).seconds()) continue;
        target = &c;
        if (state.selected.contains(c.id)) break;
    }
    if (target) {
        const auto parts = timeline_->parts(*target);
        for (const auto& part : std::views::reverse(parts)) {
            if (time < part.start.seconds() || time >= part.end.seconds() || !sources_[part.source]->video) continue;
            const double position = part.sourceStart.seconds() + (time - part.start.seconds());
            const auto index = state.markers.size();
            if (timeline_->setMarker(index,edit::Marker{part.source,position,"Marker " + std::to_string(index+1)}))
                Q_EMIT editChanged();
            return;
        }
    }
    setStatus("Place the playhead on a video clip to add a marker.");
    Q_EMIT changed();
}
void Preview::moveMarker(int index, double delta) {
    if (!timeline_ || importing_ || size_t(index) >= timeline_->state().markers.size()) return;
    auto marker = timeline_->state().markers[index];
    marker.position = std::max(0.,marker.position + delta);
    if (timeline_->setMarker(index,std::move(marker))) Q_EMIT editChanged();
}
void Preview::renameMarker(int index, const QString& title) {
    if (!timeline_ || importing_ || size_t(index) >= timeline_->state().markers.size() ||
        title.trimmed().isEmpty() || !project::validClipName(title)) return;
    auto marker = timeline_->state().markers[index];
    marker.title = title.trimmed().toStdString();
    if (timeline_->setMarker(index,std::move(marker))) Q_EMIT editChanged();
}
void Preview::deleteMarker(int index) {
    if (timeline_ && !importing_ && index >= 0 && timeline_->setMarker(index,std::nullopt)) Q_EMIT editChanged();
}
QVariantList Preview::chapterMarkers() const {
    QVariantList result;
    if (!timeline_ || std::ranges::none_of(sources_, [](const auto& s) { return !s->chapters.empty(); }))
        return result;
    for (const auto& part : timeline_->parts(edit::Lane::Video)) {
        const auto& chapters = sources_.at(part.source)->chapters;
        const double start = part.sourceStart.seconds(), end = part.sourceEnd.seconds();
        const double offset = part.start.seconds() - start;
        auto it = std::ranges::lower_bound(chapters, start, {}, &media::Chapter::position);
        for (; it != chapters.end() && it->position < end; ++it) {
            result.append(QVariantMap{{"time",it->position + offset},{"sourceTime",it->position},
                {"title",QString::fromStdString(it->title)}});
        }
    }
    return result;
}
QVariantList Preview::clipItems(edit::Lane lane) const {
    QVariantList result;
    if (!timeline_) return result;
    for (const auto& clip : timeline_->state().forLane(lane)) {
        const double start = clip.start.seconds(), end = timeline_->end(clip).seconds();
        result.append(QVariantMap{{"id",QString::number(clip.id)},{"start",start},{"end",end},
            {"selected",timeline_->state().selected.contains(clip.id)},{"name",clipName(clip)},
            {"rangeText",formatTime(start) + " → " + formatTime(end)}});
    }
    return result;
}
void Preview::setWaveformGain(double gain) {
    if (!timeline_ || importing_ || !std::isfinite(gain)) return;
    gain = std::clamp(gain, 1., 256.);
    if (waveformGain_ == gain) return;
    waveformGain_ = gain;
    Q_EMIT waveformGainChanged();
    Q_EMIT dirtyChanged();
}
QVariantList Preview::waveformColumns(int index, double start, double end, int columns) const {
    if (!timeline_) return {};
    const auto& clips = timeline_->state().forLane(edit::Lane::Audio);
    if (index < 0 || size_t(index) >= clips.size()) return {};
    return visuals_.waveform(timeline_->parts(clips[index]), start, end, columns);
}
QVariantList Preview::thumbnailColumns(int index, double tileDuration, qint64 firstTile, int columns) const {
    if (!timeline_) return {};
    const auto& clips = timeline_->state().forLane(edit::Lane::Video);
    if (index < 0 || size_t(index) >= clips.size()) return {};
    const auto& clip = clips[index];
    return visuals_.thumbnails(timeline_->parts(clip), clip.start.seconds(), tileDuration, firstTile, columns);
}
QString Preview::clipName(const edit::Clip& clip) const {
    if (!clip.name.empty()) return QString::fromStdString(clip.name);
    return clip.children.empty() ? QFileInfo(QString::fromStdString(sources_.at(clip.source)->path)).fileName()
                                 : QStringLiteral("Joined clip");
}
QVariantList Preview::gapItems(edit::Lane lane) const {
    QVariantList result;if(!timeline_)return result;
    for(auto [start,end]:timeline_->gaps(lane))result.append(QVariantMap{{"start",start.seconds()},{"end",end.seconds()}});
    return result;
}
void Preview::edited(bool success) {
    if(!success){setStatus("No change: choose a valid clip, split position or gap.",true);Q_EMIT changed();return;}
    if (loopEnabled()) updateLoopSelection(true);
    request(position_,playing_,RequestKind::Edit);Q_EMIT editChanged();
}
void Preview::split() {
    if (!timeline_ || busy()) return;
    try {
        edited(timeline_->split(position_));
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
        Q_EMIT changed();
    }
}
QVariantMap Preview::selectedFades() const {
    const auto* clip = timeline_ ? timeline_->singleSelection() : nullptr;
    if (!clip) return {};
    bool video = false, audio = false;
    const auto media = [&](const auto& visit, const edit::Clip& item) -> void {
        if (item.children.empty()) {
            video |= sources_.at(item.source)->video;
            audio |= sources_.at(item.source)->audio;
        } else {
            for (const auto& child : item.children) visit(visit,child);
        }
    };
    media(media,*clip);
    if (!lanesLinked()) {
        video = video && timeline_->state().active == edit::Lane::Video;
        audio = audio && timeline_->state().active == edit::Lane::Audio;
    }
    return {{"id",QString::number(clip->id)},{"name",clipName(*clip)},{"customName",QString::fromStdString(clip->name)},
            {"video",video},{"audio",audio},{"videoIn",clip->fades.video.in.seconds()},
            {"videoOut",clip->fades.video.out.seconds()},{"audioIn",clip->fades.audio.in.seconds()},
            {"audioOut",clip->fades.audio.out.seconds()},{"duration",timeline_->length(*clip).seconds()}};
}
void Preview::setClipName(const QString& clipId, const QString& text) {
    bool ok = false;
    const auto id = clipId.toULongLong(&ok);
    if (!timeline_ || importing_ || !ok) return;
    const auto name = text.trimmed();
    if (!project::validClipName(name)) {
        setStatus("Clip names must be a single line of at most 120 characters.",true);
        Q_EMIT changed();
        return;
    }
    if (timeline_->rename(id,name.toStdString())) Q_EMIT editChanged();
}
void Preview::unlinkAudio() {
    if (!hasAudio() || !hasClips() || busy() || !lanesLinked()) return;
    try {
        if (timeline_->unlink()) {
            setStatus("Audio unlinked. Edit audio and video independently.");
            Q_EMIT editChanged();
            Q_EMIT changed();
        }
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
        Q_EMIT changed();
    }
}
void Preview::joinSelected() {
    if (!canJoin() || importing_) return;
    try {
        edited(timeline_->join());
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
        Q_EMIT changed();
    }
}
void Preview::setSelectedFade(const QString& clipId, bool video, bool fadeIn, double seconds) {
    const auto* clip = timeline_ ? timeline_->singleSelection() : nullptr;
    if (!clip || importing_ || QString::number(clip->id) != clipId) return;
    try {
        const auto lane = video ? edit::Lane::Video : edit::Lane::Audio;
        const std::optional<double> value = seconds;
        if (timeline_->setFades(lane,fadeIn ? value : std::nullopt,fadeIn ? std::nullopt : value)) edited(true);
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
        Q_EMIT changed();
    }
}
void Preview::selectClip(int index,bool toggle,bool extend,int lane) {
    if (timeline_ && !importing_ && index >= 0) {
        const auto previousLane = activeLane();
        timeline_->select(size_t(index),toggle,extend,track(lane));
        selectionChanged(previousLane);
    }
}
void Preview::selectClips(const QVariantList& ids, int lane) {
    if (!timeline_ || importing_) return;
    std::set<uint64_t> selected;
    for (const auto& id : ids) selected.insert(id.toULongLong());
    const auto previousLane = activeLane();
    timeline_->selectClips(selected, track(lane));
    selectionChanged(previousLane);
}
void Preview::selectionChanged(int previousLane) {
    if (activeLane() != previousLane) backwardBoundaryTimer_.invalidate();
    if (loopEnabled() && updateLoopSelection(true) && playing_)
        request(position_,true,RequestKind::Navigation);
    Q_EMIT editChanged();
}
QVariantMap Preview::trimTarget(int index, bool left, double position, int lane) const {
    if (!timeline_ || importing_ || index < 0) return {};
    try {
        auto clip = timeline_->trimCandidate(size_t(index), left ? edit::Edge::Left : edit::Edge::Right, position,track(lane));
        if (clip) return {{"start", clip->start.seconds()}, {"end", timeline_->end(*clip).seconds()}};
    } catch (const std::overflow_error&) {
        return {};
    }
    return {};
}
void Preview::trimClip(int index, bool left, double position, int lane) {
    if (!timeline_ || importing_ || index < 0) return;
    try {
        if (timeline_->trim(size_t(index), left ? edit::Edge::Left : edit::Edge::Right, position,track(lane))) edited(true);
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
        Q_EMIT changed();
    }
}
void Preview::moveClip(int index, double position, int lane) {
    if (!timeline_ || importing_ || index < 0) return;
    try {
        if (timeline_->move(size_t(index),position,track(lane))) {
            edited(true);
        } else {
            setStatus("Cannot move the selection here. Select consecutive clips in each lane and check the overlaps.",true);
            Q_EMIT changed();
        }
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
        Q_EMIT changed();
    }
}
void Preview::duplicateClipAt(int index, double position, int lane) {
    if (!timeline_ || importing_ || index < 0) return;
    try {
        if (timeline_->move(size_t(index),position,track(lane),true)) {
            edited(true);
            return;
        }
        setStatus("Cannot duplicate here. Select consecutive clips in each lane and check the overlaps.",true);
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
    }
    Q_EMIT changed();
}
void Preview::duplicateSelected() {
    if (!timeline_ || busy()) return;
    try {
        const auto shift = timeline_->state().leadingShift;
        if (timeline_->duplicate(position_)) {
            position_ += (timeline_->state().leadingShift-shift).seconds();
            edited(true);
            return;
        }
        setStatus("Cannot duplicate: choose one clip with enough adjacent space.",true);
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
    }
    Q_EMIT changed();
}
bool Preview::addSpace(bool atStart, const QString& seconds) {
    if (!hasClips() || busy()) return false;
    try {
        const auto amount = spaceDuration(seconds);
        if (!timeline_->addSpace(atStart ? edit::Edge::Left : edit::Edge::Right,amount)) return false;
        if (atStart) position_ += amount.seconds();
        edited(true);
        return true;
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
        Q_EMIT changed();
        return false;
    }
}
void Preview::deleteSelected() {if(timeline_&&!importing_)edited(timeline_->erase());}
void Preview::removeGap(int index,int lane) {
    if (timeline_ && !importing_ && index >= 0) {
        try {
            const auto gaps = timeline_->gaps(track(lane));
            if (size_t(index) >= gaps.size()) return;
            const auto [start,finish] = gaps[size_t(index)];
            if (timeline_->removeGap(size_t(index),track(lane))) {
                if (!lanesLinked() && position_ >= start.seconds())
                    position_ = std::max(start.seconds(),position_-(finish-start).seconds());
                edited(true);
            }
        } catch (const std::exception& error) {
            setStatus(QString::fromUtf8(error.what()),true);
            Q_EMIT changed();
        }
    }
}
void Preview::insertSource(int source, double position, int lane) {
    placeSource(source,position,track(lane));
}
void Preview::appendSource(int source) {
    if (source < 0 || size_t(source) >= sources_.size()) return;
    placeSource(source,std::nullopt,sources_[source]->video ? edit::Lane::Video : edit::Lane::Audio);
}
void Preview::placeSource(int source, std::optional<double> position, edit::Lane lane) {
    if (!timeline_ || importing_ || exporting_ || source < 0) return;
    try {
        if (timeline_->place(size_t(source),position,lane)) {
            edited(true);
            return;
        }
        setStatus("Cannot place source here. Both lanes need free space or a valid partial overlap.",true);
    } catch (const std::exception& error) {
        setStatus(QString::fromUtf8(error.what()),true);
    }
    Q_EMIT changed();
}
void Preview::moveSource(int source, int target) {
    if (busy() || exporting_ || !timeline_ || source < 0 || target < 0) return;
    if (!timeline_->reorderSource(size_t(source),size_t(target))) return;
    Q_EMIT sourcesChanged();
    Q_EMIT editChanged();
}
void Preview::removeSource(int source) {
    if (busy() || exporting_ || !timeline_ || source < 0) return;
    const bool hadAudio = hasAudio();
    if (timeline_->removeSource(size_t(source))) {
        if (hadAudio != hasAudio()) setupSink();
        edited(true);
        Q_EMIT sourcesChanged();
        setStatus("Source removed from the project.");
    } else {
        setStatus("Remove all timeline clips and trim reserves that use this source first.",true);
    }
    Q_EMIT changed();
}
void Preview::applyHistory(bool redo) {
    if (!timeline_ || importing_) return;
    const auto source = timeline_->historySource(redo);
    if (source && exporting_) return;
    if (source && !redo) {
        const auto path = QString::fromStdString(sources_[*source]->path);
        const auto identity = project::sourceIdentity(path);
        if (identity != sourceIdentities_[*source] || hasSourcePath(path)) {
            const auto reason = !identity ? "The source is unavailable."
                : *identity != sourceIdentities_[*source] ? "The file has changed since import."
                : "Remove the newer import of this file first.";
            setStatus("Cannot restore " + QFileInfo(path).fileName() + ": " + reason,true);
            Q_EMIT changed();
            return;
        }
    }
    const bool hadAudio = hasAudio();
    const auto shift = timeline_->state().leadingShift.seconds();
    if (!(redo ? timeline_->redo() : timeline_->undo())) return;
    position_ += timeline_->state().leadingShift.seconds()-shift;
    if (source && hadAudio != hasAudio()) setupSink();
    edited(true);
    if (source) {
        Q_EMIT sourcesChanged();
        setStatus(redo ? "Source removed from the project." : "Source restored to the project.");
        Q_EMIT changed();
    }
}
void Preview::undo() { applyHistory(false); }
void Preview::redo() { applyHistory(true); }
void Preview::cancelExport() {std::lock_guard lock(finalizeLock_);exportCancelled_=true;}
QUrl Preview::exportFileUrl(bool selected) const {
    if (!loaded()) return {};
    QFileInfo file(QString::fromStdString(primarySource()->path));
    QString suffix = timeline_->sourceOrder().size() == 1 ? "_exported" : "_export";
    if (selected && selectionCount()) {
        const auto& state = timeline_->state();
        const auto other = state.active == edit::Lane::Video ? edit::Lane::Audio : edit::Lane::Video;
        for (const auto lane : {state.active,other}) {
            const auto& clips = state.forLane(lane);
            const auto chosen = std::ranges::find_if(clips,[&](const edit::Clip& clip) {
                return state.selected.contains(clip.id);
            });
            if (chosen == clips.end()) continue;
            suffix = QString("_clip-%1").arg(chosen-clips.begin()+1);
            break;
        }
    }
    return QUrl::fromLocalFile(file.dir().filePath(file.completeBaseName()+suffix+".mp4"));
}
void Preview::exportTo(const QUrl& destination,bool selected,bool normalize,double level,bool independent) {
    if(exporting_||importing_||pendingExport_||!hasClips()||!destination.isLocalFile())return;
    try {
        double start=0,end=duration();
        if(selected){auto window=timeline_->selectionWindow();if(!window)throw std::runtime_error("Select clips to export.");start=window->first;end=window->second;}
        const auto& primary = primarySource();
        exporting::Spec spec{primary,timeline_->parts(),duration(),start,end,sources_};
        if (normalize) spec.normalization = exporting::Normalization{level,independent};
        if (!lanesLinked()) spec.audioParts = timeline_->parts(edit::Lane::Audio);
        spec.activeSources = timeline_->sourceOrder();
        auto target = exporting::inspectDestination(spec, destination.toLocalFile());
        if (target.existing) {
            const auto path = QDir::toNativeSeparators(target.path);
            pendingExport_ = PendingExport{std::move(spec), std::move(target)};
            Q_EMIT exportOverwriteRequested(path);
        } else {
            startExport(std::move(spec), std::move(target));
        }
    }catch(const std::exception& e){
        exportStatusError_=true;exportStatus_=QString::fromUtf8(e.what());Q_EMIT exportChanged();
    }
}
void Preview::confirmExportOverwrite(bool overwrite) {
    auto pending = std::exchange(pendingExport_, std::nullopt);
    if (overwrite && pending)
        startExport(std::move(pending->spec), std::move(pending->destination));
}
void Preview::startExport(exporting::Spec spec, exporting::Destination destination) {
    try {
        if(exportThread_.joinable())exportThread_.join();
        exportCancelled_=false;
        auto executable=exporting::ffmpegExecutable();
        exportThread_=std::jthread([this,spec=std::move(spec),destination=std::move(destination),executable] {
            const auto approved = destination.existing ? std::optional{destination} : std::nullopt;
            QElapsedTimer notify;notify.start();
            auto result=exporting::render(spec,destination.path,executable,exportCancelled_,finalizeLock_,[&](double progress,const QString& message) {
                if(notify.elapsed()<100&&progress<1)return;notify.restart();
                QMetaObject::invokeMethod(this,[this,progress,message]{if(!closed_){exportProgress_=progress;exportStatus_=message;Q_EMIT exportChanged();}},Qt::QueuedConnection);
            }, approved);
            QMetaObject::invokeMethod(this,[this,result] {
                if (closed_) return;
                exporting_ = false;
                exportStatusError_ = result.state == "error";
                exportStatus_ = result.message;
                Q_EMIT exportChanged();
            },Qt::QueuedConnection);
        });
        exporting_=true;exportProgress_=0;exportStatusError_=false;
        exportStatus_="Preparing export...";Q_EMIT exportChanged();
    }catch(const std::exception& e){
        exportStatusError_=true;exportStatus_=QString::fromUtf8(e.what());Q_EMIT exportChanged();
    }
}
void Preview::show(media::Frame&& frame) {
    QImage image(frame.rgb.data(),frame.width,frame.height,frame.width*3,QImage::Format_RGB888);
    image = image.copy();
    if (!fittedFrames_ && source_->rotation) image = image.transformed(QTransform().rotate(source_->rotation));
    provider_->put(std::move(image));
    shownPosition_ = frame.position;
    ++revision_; Q_EMIT frameChanged(); Q_EMIT frameLabelChanged();
    if (seekTimer_.isValid()) { seekMs_ = double(seekTimer_.elapsed()); seekTimer_.invalidate(); }
}
void Preview::pumpAudio() {
    if (!sink_ || !io_) return;
    const int frameBytes = int16_ ? 4 : 8;
    for (qint64 available = sink_->bytesFree(); available >= frameBytes; available = sink_->bytesFree()) {
        if (audioPending_.isEmpty()) {
            std::vector<float> samples;
            { std::lock_guard lock(mutex_);
              if (audio_.empty()) return;
              samples = std::move(audio_.front()); audio_.pop_front(); audioSamples_ -= samples.size(); }
            condition_.notify_all();
            if (int16_) {
                audioPending_.resize(qsizetype(samples.size() * sizeof(int16_t)));
                auto* out = reinterpret_cast<int16_t*>(audioPending_.data());
                for (size_t i = 0; i < samples.size(); ++i)
                    out[i] = std::isfinite(samples[i]) ? static_cast<int16_t>(
                        std::clamp(std::nearbyint(samples[i] * 32768.), -32768., 32767.)) : 0;
            } else audioPending_ = QByteArray(reinterpret_cast<const char*>(samples.data()),qsizetype(samples.size()*sizeof(float)));
            pendingGain_ = 1.;
        }
        // Finish a partially written sample with its original gain before applying a slider change.
        const auto fragment = audioPending_.size() % (frameBytes / 2);
        const auto gain = std::max(1., volume_);
        if (!fragment && gain != pendingGain_) {
            boostedAudio_.clear();
            if (gain > 1.) {
                boostedAudio_ = audioPending_;
                listening::boost({boostedAudio_.data(), size_t(boostedAudio_.size())}, int16_, gain);
            }
            pendingGain_ = gain;
        }
        const qint64 size = fragment ? fragment : std::min<qint64>(available - available % frameBytes,audioPending_.size());
        if (!size) return;
        const auto& samples = boostedAudio_.isEmpty() ? audioPending_ : boostedAudio_;
        const auto count = io_->write(samples.constData(),size);
        if (count < 0) throw std::runtime_error("Cannot write to the audio device.");
        if (!count) return;
        audioWrittenBytes_ += count;
        meter_.append({audioPending_.constData(), size_t(count)}, int16_);
        audioPending_.remove(0,count);
        if (!boostedAudio_.isEmpty()) boostedAudio_.remove(0,count);
    }
}
void Preview::tick() {
    if (closed_ || !source_) return;
    try {
        std::unique_lock lock(mutex_);
        auto& decoderError = playing_ && sink_ && videoError_.isEmpty() ? audioError_ : videoError_;
        if (!decoderError.isEmpty()) throw std::runtime_error(std::exchange(decoderError,QString{}).toStdString());
        if ((buffering_ || liveSeek_) && !frameReady_ && !frames_.empty() &&
            (!playing_ || frames_.front().position <= base_ + 1e-6)) {
            auto frame = std::move(frames_.front()); frames_.pop_front();
            frameReady_ = true;
            lock.unlock(); condition_.notify_all(); show(std::move(frame)); lock.lock();
        }
        if (!playing_) {
            if (buffering_ && (frameReady_ || videoEof_)) {
                buffering_ = false;
                lock.unlock();
                if (!importing_ && status_ == "Seeking...") setStatus("Ready");
                Q_EMIT changed();
            }
            return;
        }
        if (!started_) {
            if (!liveSeek_ && hasVideo() && !frameReady_ && frames_.empty() && !videoEof_) return;
            const size_t minimumAudioSamples = liveSeek_ ? 2 : 2 * montage::previewAudioStartFrames;
            if (sink_ && audioSamples_ < minimumAudioSamples && !audioEof_) return;
            lock.unlock();
            if (sink_) {
                io_ = sink_->start();
                if (!io_) { sink_.reset(); audioStatus_ = "Audio start failed (wall clock)"; }
                else pumpAudio();
            }
            wall_.start(); started_ = true; buffering_ = liveSeek_ = false;
            setStatus("Playing");
            lock.lock();
        }
        lock.unlock();
        pumpAudio();
        const auto deviceError = sink_ ? sink_->error() : QtAudio::NoError;
        if (deviceError == QtAudio::OpenError || deviceError == QtAudio::IOError || deviceError == QtAudio::FatalError)
            throw std::runtime_error("Audio device error. Pause and reimport to reconnect.");
        const bool deviceClock = sink_ && io_;
        const double elapsed = deviceClock ? sink_->processedUSecs()/1000000. : wall_.nsecsElapsed()/1e9;
        if (deviceClock && elapsed - meterTime_ >= 1. / 30.) {
            meter_.update(elapsed);
            meterTime_ = elapsed;
            Q_EMIT meterChanged();
        }
        const double clock = std::min(duration(),base_ + elapsed);
        if (playbackLoopEnd_) {
            double interval = *playbackLoopEnd_ - base_;
            if (deviceClock) {
                constexpr double rate = 48000.;
                interval = (std::nearbyint(*playbackLoopEnd_ * rate) - std::nearbyint(base_ * rate)) / rate;
                // Allow the same device tail tolerance as the project end, scaled for short loops.
                interval -= std::min(.002, interval / 2);
            }
            if (elapsed >= interval) {
                request(*playbackLoopEnd_,true,RequestKind::Navigation);
                return;
            }
        }
        previewClock_.store(clock);
        lock.lock();
        std::optional<media::Frame> latest;
        while (!frames_.empty() && frames_.front().position <= clock + 1e-6) {
            latest = std::move(frames_.front()); frames_.pop_front();
        }
        lock.unlock(); condition_.notify_all();
        if (latest) show(std::move(*latest));
        position_ = clock;
        // Match the reference transport tolerance; resampled tails need not land
        // on the same microsecond as the device's processed-sample clock.
        if (!playbackLoopEnd_ && clock >= duration() - .002) {
            stopSink(); playing_ = buffering_ = prepared_ = false; setStatus("End of source");
        }
        Q_EMIT changed();
    } catch (const std::exception& error) {
        ++generation_; condition_.notify_all(); stopSink(); playing_ = buffering_ = prepared_ = liveSeek_ = false;
        setStatus("Playback failed: " + QString::fromUtf8(error.what()),true); Q_EMIT changed();
    }
}
