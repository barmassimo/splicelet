#pragma once
#include "media.h"
#include "exporting.h"
#include "project.h"
#include "timeline_visuals.h"
#include "listening_audio.h"
#include <QVariantList>
#include <QAudioSink>
#include <QElapsedTimer>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QQuickImageProvider>
#include <QTimer>
#include <QUrl>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

class FrameProvider final : public QQuickImageProvider {
public:
    FrameProvider();
    QImage requestImage(const QString&, QSize*, const QSize&) override;
    void put(QImage image);
private:
    QMutex mutex_;
    QImage image_;
};

class Preview final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool importing READ importing NOTIFY changed)
    Q_PROPERTY(bool playing READ playing NOTIFY changed)
    Q_PROPERTY(bool loopEnabled READ loopEnabled NOTIFY loopChanged)
    Q_PROPERTY(bool hasVideo READ hasVideo NOTIFY changed)
    Q_PROPERTY(bool hasAudio READ hasAudio NOTIFY changed)
    Q_PROPERTY(double duration READ duration NOTIFY editChanged)
    Q_PROPERTY(QVariantList clips READ clips NOTIFY editChanged)
    Q_PROPERTY(QVariantList audioClips READ audioClips NOTIFY editChanged)
    Q_PROPERTY(QVariantList chapterMarkers READ chapterMarkers NOTIFY editChanged)
    Q_PROPERTY(QVariantList manualMarkers READ manualMarkers NOTIFY editChanged)
    Q_PROPERTY(QVariantList audioGaps READ audioGaps NOTIFY editChanged)
    Q_PROPERTY(bool lanesLinked READ lanesLinked NOTIFY editChanged)
    Q_PROPERTY(int activeLane READ activeLane NOTIFY editChanged)
    Q_PROPERTY(QVariantList gaps READ gaps NOTIFY editChanged)
    Q_PROPERTY(bool hasClips READ hasClips NOTIFY editChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY dirtyChanged)
    Q_PROPERTY(bool canSaveProject READ canSaveProject NOTIFY changed)
    Q_PROPERTY(bool openingProject READ openingProject NOTIFY changed)
    Q_PROPERTY(QUrl projectUrl READ projectUrl NOTIFY projectChanged)
    Q_PROPERTY(QString projectName READ projectName NOTIFY projectChanged)
    Q_PROPERTY(QStringList recentProjects READ recentProjects NOTIFY projectChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY editChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY editChanged)
    Q_PROPERTY(bool canJoin READ canJoin NOTIFY editChanged)
    Q_PROPERTY(QVariantMap selectedFades READ selectedFades NOTIFY editChanged)
    Q_PROPERTY(int selectionCount READ selectionCount NOTIFY editChanged)
    Q_PROPERTY(double selectedLength READ selectedLength NOTIFY editChanged)
    Q_PROPERTY(QVariantMap selectionRange READ selectionRange NOTIFY editChanged)
    Q_PROPERTY(bool exporting READ isExporting NOTIFY exportChanged)
    Q_PROPERTY(double exportProgress READ exportProgress NOTIFY exportChanged)
    Q_PROPERTY(QString exportStatus READ exportStatus NOTIFY exportChanged)
    Q_PROPERTY(bool exportStatusError READ exportStatusError NOTIFY exportChanged)
    Q_PROPERTY(double position READ position NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(double importMs READ importMs NOTIFY changed)
    Q_PROPERTY(double seekMs READ seekMs NOTIFY changed)
    Q_PROPERTY(double displayAspect READ displayAspect NOTIFY changed)
    Q_PROPERTY(int frameRevision READ frameRevision NOTIFY frameChanged)
    Q_PROPERTY(QString frameLabel READ frameLabel NOTIFY frameLabelChanged)
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY sourcesChanged)
    Q_PROPERTY(QVariantList importedSources READ importedSources NOTIFY sourcesChanged)
    Q_PROPERTY(QVariantList pendingSources READ pendingSources NOTIFY pendingSourcesChanged)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool statusError READ statusError NOTIFY changed)
    Q_PROPERTY(QString audioStatus READ audioStatus NOTIFY changed)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY listeningChanged)
    Q_PROPERTY(bool muted READ muted NOTIFY listeningChanged)
    Q_PROPERTY(bool audioEnabled READ audioEnabled NOTIFY changed)
    Q_PROPERTY(QVariantList audioLevels READ audioLevels NOTIFY meterChanged)
    Q_PROPERTY(QVariantList audioPeaks READ audioPeaks NOTIFY meterChanged)
    Q_PROPERTY(double waveformGain READ waveformGain WRITE setWaveformGain NOTIFY waveformGainChanged)
    Q_PROPERTY(int visualsRevision READ visualsRevision NOTIFY visualsChanged)
public:
    explicit Preview(FrameProvider* provider, bool muted, QString indexCacheDirectory, QObject* parent = nullptr);
    ~Preview() override;
    bool loaded() const { return timeline_ && !timeline_->sourceOrder().empty(); }
    bool busy() const { return importing_ || buffering_; }
    bool importing() const { return importing_; }
    bool playing() const { return playing_; }
    bool loopEnabled() const { return loopRange_.has_value(); }
    bool hasVideo() const;
    bool hasAudio() const;
    double duration() const { return timeline_ ? timeline_->state().extent.seconds() : 0.; }
    QVariantList clips() const { return clipItems(edit::Lane::Video); }
    QVariantList chapterMarkers() const;
    QVariantList manualMarkers() const;
    Q_INVOKABLE void addMarker(double time, int clip);
    Q_INVOKABLE void moveMarker(int index, double delta);
    Q_INVOKABLE void renameMarker(int index, const QString& title);
    Q_INVOKABLE void deleteMarker(int index);
    QVariantList audioClips() const { return clipItems(edit::Lane::Audio); }
    QVariantList gaps() const { return gapItems(edit::Lane::Video); }
    QVariantList audioGaps() const { return gapItems(edit::Lane::Audio); }
    bool lanesLinked() const { return !timeline_ || timeline_->state().linked(); }
    int activeLane() const { return timeline_ && timeline_->state().active == edit::Lane::Audio ? 1 : 0; }
    bool hasClips() const { return timeline_ && timeline_->state().hasClips(); }
    bool dirty() const { return timeline_ && (timeline_->dirty() || waveformGain_ != savedWaveformGain_ || volume_ != savedVolume_); }
    double waveformGain() const { return waveformGain_; }
    void setWaveformGain(double gain);
    int visualsRevision() const { return visualsRevision_; }
    Q_INVOKABLE QVariantList waveformColumns(int clip, double start, double end, int columns) const;
    Q_INVOKABLE QVariantList thumbnailColumns(int clip, double tileDuration, qint64 firstTile, int columns) const;
    bool canSaveProject() const { return timeline_ && !importing_ && !exporting_ && !closed_; }
    bool openingProject() const { return openingProject_; }
    QUrl projectUrl() const { return projectUrl_; }
    QString projectName() const;
    QStringList recentProjects() const { return recentProjects_; }
    bool canUndo() const { return timeline_&&timeline_->canUndo(); }
    bool canRedo() const { return timeline_&&timeline_->canRedo(); }
    int selectionCount() const { return timeline_?int(timeline_->state().selected.size()):0; }
    double selectedLength() const { return timeline_ ? timeline_->selectedLength() : 0.; }
    QVariantMap selectionRange() const;
    bool canJoin() const { return timeline_ && timeline_->canJoin(); }
    QVariantMap selectedFades() const;
    bool isExporting() const {return exporting_;}
    double exportProgress() const {return exportProgress_;}
    QString exportStatus() const {return exportStatus_;}
    bool exportStatusError() const { return exportStatusError_; }
    Q_INVOKABLE QUrl exportFileUrl(bool selected) const;
    double position() const { return position_; }
    double progress() const { return progress_; }
    double importMs() const { return importMs_; }
    double seekMs() const { return seekMs_; }
    double displayAspect() const;
    int frameRevision() const { return revision_; }
    QString frameLabel() const;
    QString sourceName() const;
    QVariantList importedSources() const;
    QVariantList pendingSources() const;
    QString status() const { return status_; }
    bool statusError() const { return statusError_; }
    QString audioStatus() const { return audioStatus_; }
    double volume() const { return volume_; }
    void setVolume(double value);
    bool muted() const { return muted_; }
    bool audioEnabled() const { return bool(sink_); }
    QVariantList audioLevels() const { return {meter_.levels()[0],meter_.levels()[1]}; }
    QVariantList audioPeaks() const { return {meter_.peaks()[0],meter_.peaks()[1]}; }
    Q_INVOKABLE void toggleMute();
    Q_INVOKABLE void open(const QUrl& url);
    Q_INVOKABLE void importUrls(const QList<QUrl>& urls);
    Q_INVOKABLE void cancelImport();
    Q_INVOKABLE void newProject();
    Q_INVOKABLE void openProject(const QUrl& url);
    Q_INVOKABLE void openRecentProject(const QString& path);
    Q_INVOKABLE bool saveProject(const QUrl& url);
    Q_INVOKABLE void insertSource(int source, double position, int lane);
    Q_INVOKABLE void appendSource(int source);
    Q_INVOKABLE void moveSource(int source, int target);
    Q_INVOKABLE void removeSource(int source);
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void toggleLoop();
    Q_INVOKABLE void seek(double position);
    Q_INVOKABLE void seekChapter(double position);
    Q_INVOKABLE bool seekText(const QString& text);
    Q_INVOKABLE void jump(double seconds);
    Q_INVOKABLE void jumpBoundary(int direction);
    Q_INVOKABLE void step(int direction);
    Q_INVOKABLE void split();
    Q_INVOKABLE void joinSelected();
    Q_INVOKABLE void unlinkAudio();
    Q_INVOKABLE void setSelectedFade(const QString& clipId, bool video, bool fadeIn, double seconds);
    Q_INVOKABLE void selectClip(int index,bool toggle=false,bool extend=false,int lane=0);
    Q_INVOKABLE void selectClips(const QVariantList& ids, int lane);
    Q_INVOKABLE QVariantMap trimTarget(int index, bool left, double position, int lane=0) const;
    Q_INVOKABLE void trimClip(int index, bool left, double position, int lane=0);
    Q_INVOKABLE void moveClip(int index, double position, int lane=0);
    Q_INVOKABLE void duplicateClipAt(int index, double position, int lane);
    Q_INVOKABLE void duplicateSelected();
    Q_INVOKABLE bool addSpace(bool atStart, const QString& seconds);
    Q_INVOKABLE void setClipName(const QString& clipId, const QString& name);
    Q_INVOKABLE void deleteSelected();
    Q_INVOKABLE void removeGap(int index, int lane=0);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void exportTo(const QUrl& destination,bool selected=false,bool normalize=false,
                              double level=-1.,bool independent=false);
    Q_INVOKABLE void confirmExportOverwrite(bool overwrite);
    Q_INVOKABLE void cancelExport();
    Q_INVOKABLE QString formatTime(double seconds) const;
    Q_INVOKABLE void close();
Q_SIGNALS:
    void changed();
    void frameChanged();
    void frameLabelChanged();
    void editChanged();
    void dirtyChanged();
    void exportChanged();
    void exportOverwriteRequested(const QString& path);
    void sourcesChanged();
    void pendingSourcesChanged();
    void waveformGainChanged();
    void listeningChanged();
    void loopChanged();
    void meterChanged();
    void visualsChanged();
    void timelineViewReset();
    void projectChanged();
    void projectError(const QString& message);
private:
    void startExport(exporting::Spec spec, exporting::Destination destination);
    struct ImportJob { uint64_t generation; std::string path; bool project = false; };
    void loadProject(const ImportJob& job, const media::Cancel& stale);
    void rememberProject(const QUrl& url);
    void showProjectError(const QString& message);
    bool hasSourcePath(const QString& path) const;
    const std::shared_ptr<const media::Index>& primarySource() const;
    bool startNextImport();
    void finishImport(const QString& message);
    void placeSource(int source, std::optional<double> position, edit::Lane lane);
    void applyHistory(bool redo);
    struct Request { uint64_t generation; std::shared_ptr<const media::Index> source; double position;
        std::shared_ptr<const std::vector<edit::Part>> parts; double duration; montage::Sources sources;
        double audioEnd; };
    QVariantList clipItems(edit::Lane) const;
    QString clipName(const edit::Clip& clip) const;
    QVariantList gapItems(edit::Lane) const;
    void edited(bool success);
    void selectionChanged(int previousLane);
    bool updateLoopSelection(bool enabled);
    void setStatus(QString message, bool error = false);
    void updateFrameIndex(const std::vector<edit::Part>& parts);
    void runImport(std::stop_token stop);
    void runDecoder(bool audio, std::stop_token stop);
    enum class RequestKind { Refresh, Navigation, BoundaryNavigation, Edit };
    void request(double position, bool playing, RequestKind kind = RequestKind::Refresh);
    void stopSink();
    void tick();
    void show(media::Frame&& frame);
    void pumpAudio();
    void setupSink();
    void updateSinkVolume();
    FrameProvider* provider_;
    const QString indexCacheDirectory_;
    TimelineVisuals visuals_;
    double waveformGain_ = 1., savedWaveformGain_ = 1.;
    int visualsRevision_ = 0;
    const bool outputDisabled_;
    bool muted_ = false, importing_ = false, buffering_ = false, playing_ = false, started_ = false, closed_ = false;
    bool prepared_ = false, frameReady_ = false, liveSeek_ = false;
    bool int16_ = false, fittedFrames_ = false;
    double position_ = 0, base_ = 0, progress_ = 0, volume_ = 1, importMs_ = 0, seekMs_ = 0;
    QElapsedTimer backwardBoundaryTimer_;
    double lastBackwardBoundary_ = 0.;
    double savedVolume_ = 1.;
    int revision_ = 0;
    QString status_ = "Import a source to begin.", audioStatus_;
    bool statusError_ = false, exportStatusError_ = false;
    bool indexedComposite_ = false;
    double shownPosition_ = 0., indexedDuration_ = 0., indexedCadence_ = 0.;
    std::vector<edit::Part> indexedParts_;
    std::shared_ptr<const std::vector<edit::Part>> playbackVideoParts_, playbackAudioParts_;
    double playbackDuration_ = 0.;
    std::optional<std::pair<double, double>> loopRange_;
    std::optional<double> playbackLoopEnd_;
    std::vector<double> frameTimes_;
    struct FrameGap { double start, end; qint64 count; };
    std::vector<FrameGap> frameGaps_;
    std::shared_ptr<const media::Index> source_;
    montage::Sources sources_;
    std::vector<std::optional<project::SourceIdentity>> sourceIdentities_;
    bool openingProject_ = false;
    QUrl projectUrl_;
    QStringList recentProjects_;
    std::deque<QString> importQueue_;
    QString importPath_;
    QStringList importErrors_;
    std::shared_ptr<edit::Model> timeline_;
    struct PendingExport {
        exporting::Spec spec;
        exporting::Destination destination;
    };
    std::optional<PendingExport> pendingExport_;
    std::jthread exportThread_;
    std::atomic<bool> exportCancelled_{false};
    std::mutex finalizeLock_;
    bool exporting_=false;
    double exportProgress_=0;
    QString exportStatus_;
    std::unique_ptr<QAudioSink> sink_;
    QIODevice* io_ = nullptr;
    QByteArray audioPending_;
    QByteArray boostedAudio_;
    qint64 audioWrittenBytes_ = 0;
    double pendingGain_ = 1.;
    listening::Meter meter_;
    double meterTime_ = 0.;
    QTimer timer_;
    QElapsedTimer wall_, seekTimer_;
    std::atomic<uint64_t> generation_{0}, importGeneration_{0};
    std::atomic<double> previewClock_{-1};
    std::mutex mutex_;
    std::condition_variable condition_;
    std::optional<ImportJob> importJob_;
    std::optional<Request> videoJob_, audioJob_;
    std::deque<media::Frame> frames_;
    std::deque<std::vector<float>> audio_;
    size_t audioSamples_ = 0;
    bool videoEof_ = true, audioEof_ = true;
    QString videoError_, audioError_;
    std::jthread importThread_, videoThread_, audioThread_;
};
