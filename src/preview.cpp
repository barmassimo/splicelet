#include "preview.h"
#include <QAudioFormat>
#include <QFileInfo>
#include <QDir>
#include <QMediaDevices>
#include <QMutexLocker>
#include <QTransform>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
edit::Lane track(int lane) { return lane == 1 ? edit::Lane::Audio : edit::Lane::Video; }
}

FrameProvider::FrameProvider() : QQuickImageProvider(QQuickImageProvider::Image), image_(16,9,QImage::Format_RGB888) { image_.fill(Qt::black); }
QImage FrameProvider::requestImage(const QString&, QSize* size, const QSize&) {
    QMutexLocker lock(&mutex_);
    if (size) *size = image_.size();
    return image_;
}
void FrameProvider::put(QImage image) { QMutexLocker lock(&mutex_); image_ = std::move(image); }

Preview::Preview(FrameProvider* provider, bool muted, QObject* parent) : QObject(parent), provider_(provider), muted_(muted) {
    importThread_ = std::jthread([this](std::stop_token stop) { runImport(stop); });
    videoThread_ = std::jthread([this](std::stop_token stop) { runDecoder(false,stop); });
    audioThread_ = std::jthread([this](std::stop_token stop) { runDecoder(true,stop); });
    connect(&timer_, &QTimer::timeout, this, &Preview::tick);
    timer_.start(10);
    audioStatus_ = muted_ ? "Muted (wall clock)" : "No source";
}
Preview::~Preview() { close(); }
void Preview::close() {
    if (closed_) return;
    closed_ = true;
    timer_.stop(); stopSink();
    cancelExport();
    if(exportThread_.joinable())exportThread_.join();
    ++generation_; ++importGeneration_;
    importThread_.request_stop(); videoThread_.request_stop(); audioThread_.request_stop();
    condition_.notify_all();
    importThread_.join(); videoThread_.join(); audioThread_.join();
}
bool Preview::hasVideo() const {
    return std::ranges::any_of(sources_,[](const auto& source) { return source->video; });
}
bool Preview::hasAudio() const {
    return std::ranges::any_of(sources_,[](const auto& source) { return source->audio; });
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
QString Preview::sourceName() const { return source_ ? QFileInfo(QString::fromStdString(source_->path)).fileName() : "No source"; }
QStringList Preview::sourceNames() const {
    QStringList result;
    for (const auto& source : sources_)
        result << QFileInfo(QString::fromStdString(source->path)).fileName();
    return result;
}
QString Preview::mediaDetails() const {
    if (!source_) return "Drop a local video or audio file into the workspace.";
    QStringList lines;
    if (source_->video) lines << QString("%1 × %2").arg(source_->width).arg(source_->height)
        << QString("%1 video frames").arg(source_->pts.size());
    if (source_->audio) lines << QString("%1 Hz source audio").arg(source_->audioRate);
    return lines.join('\n');
}
QString Preview::formatTime(double seconds) const {
    const qint64 ms = qRound64(std::max(0.,seconds) * 1000);
    return QString("%1:%2:%3.%4").arg(ms/3600000,2,10,QChar('0')).arg(ms/60000%60,2,10,QChar('0'))
        .arg(ms/1000%60,2,10,QChar('0')).arg(ms%1000,3,10,QChar('0'));
}
void Preview::setVolume(double value) {
    if (!std::isfinite(value)) return;
    volume_ = std::clamp(value,0.,1.);
    if (sink_) sink_->setVolume(static_cast<float>(volume_));
    Q_EMIT changed();
}
void Preview::open(const QUrl& url) {
    if (closed_) return;
    if (!url.isLocalFile() || !QFileInfo(url.toLocalFile()).isFile()) {
        status_ = "Choose an existing local media file."; Q_EMIT changed(); return;
    }
    const auto path = QFileInfo(url.toLocalFile()).canonicalFilePath();
    for (const auto& source : sources_) {
        if (QString::fromStdString(source->path).compare(path,Qt::CaseInsensitive) == 0) {
            status_ = "Source is already imported."; Q_EMIT changed(); return;
        }
    }
    if (source_) request(position_, false);
    const auto generation = ++importGeneration_;
    importing_ = true; progress_ = 0; status_ = "Indexing source...";
    { std::lock_guard lock(mutex_); importJob_ = {{generation, path.toStdString()}}; }
    condition_.notify_all(); Q_EMIT changed();
}
void Preview::cancelImport() {
    ++importGeneration_;
    { std::lock_guard lock(mutex_); importJob_.reset(); }
    importing_ = false; progress_ = 0;
    status_ = "Import cancelled."; condition_.notify_all(); Q_EMIT changed();
}
void Preview::runImport(std::stop_token stop) {
    while (!stop.stop_requested()) {
        std::pair<uint64_t,std::string> job;
        { std::unique_lock lock(mutex_);
          condition_.wait(lock, [&] { return stop.stop_requested() || importJob_.has_value(); });
          if (stop.stop_requested()) return;
          job = std::move(*importJob_); importJob_.reset(); }
        auto stale = [&] { return stop.stop_requested() || job.first != importGeneration_.load(); };
        QElapsedTimer elapsed; elapsed.start();
        try {
            auto index = std::make_shared<media::Index>(media::inspect(job.second, stale, [this,id=job.first](double progress) {
                QMetaObject::invokeMethod(this, [this,id,progress] {
                    if (id != importGeneration_ || closed_) return;
                    progress_ = progress; Q_EMIT changed();
                }, Qt::QueuedConnection);
            }));
            if (stale()) continue;
            auto timeline=std::make_shared<edit::Model>(*index,stale);
            if (stale()) continue;
            const auto ms = elapsed.elapsed();
            QMetaObject::invokeMethod(this, [this,id=job.first,index,timeline,ms] {
                if (id != importGeneration_ || closed_) return;
                try {
                    sources_.reserve(sources_.size() + 1);
                    const bool first = !timeline_;
                    if (first) {
                        timeline_ = timeline;
                        source_ = index;
                    } else {
                        timeline_->append(timeline->takeGrid());
                    }
                    sources_.push_back(index);
                    importMs_ = double(ms); importing_ = false; progress_ = 1;
                    setupSink(); request(first ? 0. : position_, false); status_ = "Ready";
                } catch (const std::exception& error) {
                    importing_ = false;
                    status_ = "Import failed: " + QString::fromUtf8(error.what());
                }
                Q_EMIT editChanged();
                Q_EMIT changed();
            }, Qt::QueuedConnection);
        } catch (const std::exception& error) {
            if (stale()) continue;
            QMetaObject::invokeMethod(this, [this,id=job.first,message=QString::fromUtf8(error.what())] {
                if (id != importGeneration_ || closed_) return;
                importing_ = false; status_ = "Import failed: " + message; Q_EMIT changed();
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
            const bool composite = job.sources.size() > 1 || montage::composed(*job.parts,audio ? edit::Lane::Audio : edit::Lane::Video);
            if (audio) {
                auto publish = [&](std::vector<float>&& samples) {
                    std::unique_lock lock(mutex_);
                    condition_.wait(lock, [&] { return stale() || audioSamples_ + samples.size() <= 48000; });
                    if (stale()) return false;
                    audioSamples_ += samples.size(); audio_.push_back(std::move(samples)); return true;
                };
                if (composite)
                    montage::compositeAudio(job.sources,*job.parts,job.duration,job.position,job.duration,stale,publish,true);
                else
                    montage::audio(*job.source,*job.parts,job.duration,job.position,job.duration,stale,publish);
            } else {
                auto publish = [&](media::Frame&& frame) {
                    std::unique_lock lock(mutex_);
                    condition_.wait(lock, [&] { return stale() || frames_.size() < 6; });
                    if (stale()) return false;
                    frames_.push_back(std::move(frame)); return true;
                };
                auto clock = [this] { return previewClock_.load(); };
                if (composite)
                    montage::compositeVideo(job.sources,montage::canvas(job.sources),*job.parts,job.duration,
                                            job.position,job.playing,stale,publish,clock);
                else
                    montage::video(*job.source,*job.parts,job.duration,job.position,job.playing,stale,publish,clock);
            }
        } catch (const std::exception& error) {
            std::lock_guard lock(mutex_);
            if (!stale()) decoderError_ = QString::fromUtf8(error.what());
        }
        { std::lock_guard lock(mutex_);
          if (!stale()) { if (audio) audioEof_ = true; else videoEof_ = true; } }
    }
}
void Preview::stopSink() {
    if (sink_) sink_->reset();
    io_ = nullptr; audioPending_.clear(); started_ = false;
}
void Preview::setupSink() {
    stopSink(); sink_.reset();
    audioStatus_ = muted_ ? "Muted (wall clock)" : "No audio output (wall clock)";
    if (!hasAudio() || muted_) return;
    const auto device = QMediaDevices::defaultAudioOutput();
    if (device.isNull()) return;
    QAudioFormat format; format.setSampleRate(48000); format.setChannelCount(2); format.setSampleFormat(QAudioFormat::Float);
    int16_ = false;
    if (!device.isFormatSupported(format)) { format.setSampleFormat(QAudioFormat::Int16); int16_ = true; }
    if (!device.isFormatSupported(format)) return;
    sink_ = std::make_unique<QAudioSink>(device,format);
    sink_->setBufferSize(48000 * 2 * (int16_ ? 2 : 4) / 5);
    sink_->setVolume(static_cast<float>(volume_));
    audioStatus_ = int16_ ? "Stereo 48 kHz / int16" : "Stereo 48 kHz / float";
}
void Preview::request(double position, bool playing) {
    if (!source_ || closed_) return;
    const auto gen = ++generation_;
    previewClock_.store(-1);
    stopSink();
    position_ = std::clamp(position,0.,duration());
    base_ = position_; playing_ = playing&&hasClips(); buffering_ = hasClips(); seekTimer_.start();
    status_ = playing ? "Buffering..." : "Seeking...";
    const bool renderAudio = hasAudio() && playing_ && sink_;
    auto parts = std::make_shared<const std::vector<edit::Part>>(timeline_->parts());
    auto audioParts = renderAudio && !lanesLinked()
        ? std::make_shared<const std::vector<edit::Part>>(timeline_->parts(edit::Lane::Audio)) : parts;
    { std::lock_guard lock(mutex_);
      frames_.clear(); audio_.clear(); audioSamples_ = 0; decoderError_.clear();
      Request job{gen,source_,position_,playing_,std::move(parts),duration(),sources_};
      fittedFrames_ = sources_.size() > 1 || montage::composed(*job.parts,edit::Lane::Video);
      videoEof_ = !hasClips(); audioEof_ = !renderAudio;
      videoJob_ = hasClips() ? std::optional<Request>(job) : std::nullopt;
      job.parts = std::move(audioParts);
      audioJob_ = !audioEof_ ? std::optional<Request>(job) : std::nullopt; }
    if (!hasClips()) {
        QImage black(640,360,QImage::Format_RGB888); black.fill(Qt::black); provider_->put(black);
        ++revision_; Q_EMIT frameChanged();
        if (!playing) buffering_ = false;
    }
    condition_.notify_all(); Q_EMIT changed();
}
void Preview::toggle() {
    if (!source_ || importing_ || !hasClips()) return;
    request(position_ >= duration() - 1e-6 && !playing_ ? 0. : position_, !playing_);
}
void Preview::seek(double position) {
    if (!source_ || importing_ || !std::isfinite(position)) return;
    position = std::clamp(position,0.,duration());
    if (position < duration()) position = timeline_->snap(position);
    request(position,playing_);
}
void Preview::step(int direction) {
    if (!source_ || importing_) return;
    request(timeline_->step(position_,direction),false);
}
QVariantList Preview::clipItems(edit::Lane lane) const {
    QVariantList result;if(!timeline_)return result;
    for(const auto& c:timeline_->state().forLane(lane))result.append(QVariantMap{{"id",QVariant::fromValue<qulonglong>(c.id)},
        {"start",c.start.seconds()},{"end",timeline_->end(c).seconds()},{"selected",timeline_->state().selected.contains(c.id)},
        {"name",c.children.empty() ? QFileInfo(QString::fromStdString(sources_[c.source]->path)).fileName()
                                    : QStringLiteral("Joined clip")}});
    return result;
}
QVariantList Preview::gapItems(edit::Lane lane) const {
    QVariantList result;if(!timeline_)return result;
    for(auto [start,end]:timeline_->gaps(lane))result.append(QVariantMap{{"start",start.seconds()},{"end",end.seconds()}});
    return result;
}
void Preview::edited(bool success) {
    if(!success){status_="No change: choose a valid clip, cut position or gap.";Q_EMIT changed();return;}
    request(std::min(position_,duration()),playing_);Q_EMIT editChanged();
}
void Preview::cut() {if(timeline_&&!busy())try{edited(timeline_->split(position_));}catch(const std::exception& e){status_=QString::fromUtf8(e.what());Q_EMIT changed();}}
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
    return {{"id",QString::number(clip->id)},{"name",clip->children.empty()
                ? QFileInfo(QString::fromStdString(sources_.at(clip->source)->path)).fileName() : QStringLiteral("Joined clip")},
            {"video",video},{"audio",audio},{"videoIn",clip->fades.video.in.seconds()},
            {"videoOut",clip->fades.video.out.seconds()},{"audioIn",clip->fades.audio.in.seconds()},
            {"audioOut",clip->fades.audio.out.seconds()},{"duration",timeline_->length(*clip).seconds()}};
}
void Preview::unlinkAudio() {
    if (!hasAudio() || !hasClips() || busy() || !lanesLinked()) return;
    try {
        if (timeline_->unlink()) {
            status_ = "Audio unlinked. Edit audio and video independently.";
            Q_EMIT editChanged();
            Q_EMIT changed();
        }
    } catch (const std::exception& error) {
        status_ = QString::fromUtf8(error.what());
        Q_EMIT changed();
    }
}
void Preview::joinSelected() {
    if (!canJoin() || importing_) return;
    try {
        edited(timeline_->join());
    } catch (const std::exception& error) {
        status_ = QString::fromUtf8(error.what());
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
        status_ = QString::fromUtf8(error.what());
        Q_EMIT changed();
    }
}
void Preview::selectClip(int index,bool toggle,bool extend,int lane) {
    if (timeline_ && !importing_ && index >= 0) {
        timeline_->select(size_t(index),toggle,extend,track(lane));
        Q_EMIT editChanged();
    }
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
        status_ = QString::fromUtf8(error.what());
        Q_EMIT changed();
    }
}
void Preview::moveClip(int index, double position, int lane) {
    if (!timeline_ || importing_ || index < 0) return;
    try {
        if (timeline_->move(size_t(index),position,track(lane))) {
            edited(true);
        } else {
            status_ = "Cannot move the selection here. Select consecutive clips in each lane and check the overlaps.";
            Q_EMIT changed();
        }
    } catch (const std::exception& error) {
        status_ = QString::fromUtf8(error.what());
        Q_EMIT changed();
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
            status_ = QString::fromUtf8(error.what());
            Q_EMIT changed();
        }
    }
}
void Preview::undo() {if(timeline_&&!importing_)edited(timeline_->undo());}
void Preview::redo() {if(timeline_&&!importing_)edited(timeline_->redo());}
void Preview::cancelExport() {std::lock_guard lock(finalizeLock_);exportCancelled_=true;}
QUrl Preview::suggestedExportUrl() const {
    if(!source_)return {};
    QFileInfo file(QString::fromStdString(source_->path));
    return QUrl::fromLocalFile(file.dir().filePath(file.completeBaseName()+"_exported.mp4"));
}
void Preview::exportTo(const QUrl& destination,bool selected) {
    if(exporting_||!hasClips()||!destination.isLocalFile())return;
    try {
        double start=0,end=duration();
        if(selected){auto window=timeline_->selectionWindow();if(!window)throw std::runtime_error("Select clips to export.");start=window->first;end=window->second;}
        auto path=exporting::validateDestination(QString::fromStdString(source_->path),destination.toLocalFile());
        exporting::Spec spec{source_,timeline_->parts(),duration(),start,end,sources_};
        if (!lanesLinked()) spec.audioParts = timeline_->parts(edit::Lane::Audio);
        if(exportThread_.joinable())exportThread_.join();
        exportCancelled_=false;exporting_=true;exportProgress_=0;exportStatus_="Preparing export...";Q_EMIT exportChanged();
        auto executable=qEnvironmentVariable("SPLICELET_FFMPEG");
        exportThread_=std::jthread([this,spec,path,executable] {
            QElapsedTimer notify;notify.start();
            auto result=exporting::render(spec,path,executable,exportCancelled_,finalizeLock_,[&](double progress,const QString& message) {
                if(notify.elapsed()<100&&progress<1)return;notify.restart();
                QMetaObject::invokeMethod(this,[this,progress,message]{if(!closed_){exportProgress_=progress;exportStatus_=message;Q_EMIT exportChanged();}},Qt::QueuedConnection);
            });
            QMetaObject::invokeMethod(this,[this,result]{if(!closed_){exporting_=false;exportStatus_=result.message;Q_EMIT exportChanged();}},Qt::QueuedConnection);
        });
    }catch(const std::exception& e){exportStatus_=QString::fromUtf8(e.what());Q_EMIT exportChanged();}
}
void Preview::show(media::Frame&& frame) {
    QImage image(frame.rgb.data(),frame.width,frame.height,frame.width*3,QImage::Format_RGB888);
    image = image.copy();
    if (!fittedFrames_ && source_->rotation) image = image.transformed(QTransform().rotate(source_->rotation));
    provider_->put(std::move(image));
    ++revision_; Q_EMIT frameChanged();
    if (seekTimer_.isValid()) { seekMs_ = double(seekTimer_.elapsed()); seekTimer_.invalidate(); }
}
void Preview::pumpAudio() {
    if (!sink_ || !io_) return;
    const int frameBytes = int16_ ? 4 : 8;
    while (sink_->bytesFree() >= frameBytes) {
        if (audioPending_.isEmpty()) {
            std::vector<float> samples;
            { std::lock_guard lock(mutex_);
              if (audio_.empty()) return;
              samples = std::move(audio_.front()); audio_.pop_front(); audioSamples_ -= samples.size(); }
            condition_.notify_all();
            if (int16_) {
                audioPending_.resize(qsizetype(samples.size() * sizeof(int16_t)));
                auto* out = reinterpret_cast<int16_t*>(audioPending_.data());
                for (size_t i=0;i<samples.size();++i) out[i] = static_cast<int16_t>(std::clamp(std::nearbyint(samples[i]*32768.),-32768.,32767.));
            } else audioPending_ = QByteArray(reinterpret_cast<const char*>(samples.data()),qsizetype(samples.size()*sizeof(float)));
        }
        qint64 size = std::min<qint64>(sink_->bytesFree(),audioPending_.size());
        size -= size % frameBytes;
        if (!size) return;
        const auto count = io_->write(audioPending_.constData(),size);
        if (count < 0) throw std::runtime_error("Cannot write to the audio device.");
        if (!count) return;
        audioPending_.remove(0,count);
    }
}
void Preview::tick() {
    if (closed_ || !source_) return;
    try {
        std::unique_lock lock(mutex_);
        if (!decoderError_.isEmpty()) { const auto error = decoderError_; decoderError_.clear(); throw std::runtime_error(error.toStdString()); }
        if (!playing_) {
            if (!frames_.empty()) {
                auto frame = std::move(frames_.front()); frames_.pop_front();
                lock.unlock(); condition_.notify_all(); show(std::move(frame)); buffering_ = false;
                if (!importing_) status_ = "Ready";
                Q_EMIT changed();
            } else if (videoEof_) { buffering_ = false; }
            return;
        }
        if (!started_) {
            if (hasVideo() && frames_.empty() && !videoEof_) return;
            if (sink_ && audioSamples_ < size_t(.08 * 48000 * 2) && !audioEof_) return;
            lock.unlock();
            if (sink_) {
                io_ = sink_->start();
                if (!io_) { sink_.reset(); audioStatus_ = "Audio start failed (wall clock)"; }
                else pumpAudio();
            }
            wall_.start(); started_ = true; buffering_ = false;
            status_ = "Playing";
            lock.lock();
        }
        lock.unlock();
        pumpAudio();
        if (sink_ && sink_->error() != QtAudio::NoError)
            throw std::runtime_error("Audio device error. Pause and reimport to reconnect.");
        const double clock = std::min(duration(),base_ + (sink_ && io_ ? sink_->processedUSecs()/1000000. : wall_.nsecsElapsed()/1e9));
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
        if (clock >= duration() - .002) { stopSink(); playing_ = false; buffering_ = false; status_ = "End of source"; }
        Q_EMIT changed();
    } catch (const std::exception& error) {
        ++generation_; condition_.notify_all(); stopSink(); playing_ = false; buffering_ = false;
        status_ = "Playback failed: " + QString::fromUtf8(error.what()); Q_EMIT changed();
    }
}
