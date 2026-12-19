#include "preview.h"
#include "editing_probe.h"
#include "index_cache.h"
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMimeData>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QQuickItem>
#include <QSettings>
#include <QKeyEvent>
#include <QTest>
#include <QTimeZone>
#include <QWheelEvent>
#include <algorithm>
#include <iostream>
#include <cmath>
#include <tuple>
#include "build_info.h"

namespace {
class EditorKeys final:public QObject {
public:
    EditorKeys(QQuickWindow* window,Preview* preview):window_(window),preview_(preview){}
protected:
    bool eventFilter(QObject* receiver,QEvent* event) override {
        if (receiver != window_ || (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)) return false;
        auto* key=static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Control)
            QMetaObject::invokeMethod(window_, "dragControlChanged", Q_ARG(bool, event->type() == QEvent::KeyPress));
        if (event->type() != QEvent::KeyPress || !window_->property("transportKeysEnabled").toBool()) return false;
        if(key->modifiers()&(Qt::ControlModifier|Qt::AltModifier|Qt::MetaModifier))return false;
        auto symbol = key->text();
        if (symbol != "<" && symbol != ">") {
            if (key->key() == Qt::Key_Less) symbol = "<";
            if (key->key() == Qt::Key_Greater) symbol = ">";
        }
        if (symbol == "<" || symbol == ">") {
            preview_->step(symbol == "<" ? -1 : 1);
            event->accept();
            return true;
        }
        return false;
    }
private:
    QQuickWindow* window_;Preview* preview_;
};
QQuickItem* findVisual(QQuickItem* root,const QString& name) {
    if(root->objectName()==name)return root;
    for(auto* child:root->childItems())if(auto* found=findVisual(child,name))return found;
    return nullptr;
}
void save(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(bytes) != bytes.size() || !file.flush())
        throw std::runtime_error("Cannot write probe output.");
}
void playbackControlsSmoke(Preview& preview, QQuickWindow* window, const QString& file, const QString& folder) {
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    const auto waitFor = [&](auto ready, const char* message) {
        QElapsedTimer timeout;
        timeout.start();
        while (!ready() && timeout.elapsed() < 15000) QTest::qWait(20);
        require(ready(), message);
    };
    const auto item = [&](const char* name) {
        auto* found = findVisual(window->contentItem(), name);
        if (!found) throw std::runtime_error(std::string("Missing playback control: ") + name);
        return found;
    };
    preview.open(QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath()));
    waitFor([&] { return preview.loaded() && !preview.busy(); }, "Could not load playback smoke media.");
    require(preview.hasAudio() && preview.hasVideo(), "Use a video with audible stereo audio.");
    const auto center = [](QQuickItem* control) {
        return control->mapToScene({control->width()/2,control->height()/2}).toPoint();
    };
    auto* volume = item("volumeSlider");
    auto* mute = item("volumeButton");
    require(volume->property("to").toDouble() == 2. && item("audioMeter")->isVisible(),
            "The volume range or stereo meter is missing.");
    auto* frameLabel = item("frameLabel");
    const auto firstFrame = frameLabel->property("text").toString();
    require(firstFrame.startsWith("Frame 1 / "), "The initial frame counter is missing.");
    QKeyEvent nextFrame(QEvent::KeyPress,Qt::Key_Less,Qt::ShiftModifier,">");
    QCoreApplication::sendEvent(window,&nextFrame);
    waitFor([&] { return !preview.busy() && frameLabel->property("text").toString().startsWith("Frame 2 / "); },
            "The typed > did not advance when the keyboard reported Key_Less.");
    QTest::keyClick(window,Qt::Key_Less);
    waitFor([&] { return !preview.busy() && frameLabel->property("text").toString() == firstFrame; },
            "The < key did not return to the first frame.");
    if (preview.duration() > 5.2) {
        QTest::keyClick(window,Qt::Key_Right);
        waitFor([&] { return !preview.busy() && std::abs(preview.position()-5.) < .12; },
                "Right did not jump forward five seconds.");
        QTest::keyClick(window,Qt::Key_Left);
        waitFor([&] { return !preview.busy() && preview.position() < .12; },
                "Left did not jump backward five seconds.");
    }
    preview.setVolume(1.75);
    if (mute->isEnabled()) QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center(mute));
    else preview.toggleMute();
    require(preview.muted() && mute->property("symbol").toString() == "muted" && preview.volume() == 1.75,
            "Mute changed the listening volume.");
    const auto projectFile = QUrl::fromLocalFile(folder + "/playback.splicelet");
    require(preview.dirty() && preview.saveProject(projectFile) && project::read(projectFile.toLocalFile()).volume == 1.75,
            "Listening volume was not saved.");
    preview.setVolume(.5);
    preview.openProject(projectFile);
    waitFor([&] { return !preview.openingProject() && !preview.busy(); }, "Could not reopen the playback project.");
    require(preview.volume() == 1.75 && !preview.dirty() && preview.muted(), "Listening volume did not round-trip.");

    auto* workspace = item("editorWorkspace");
    auto* video = item("videoPreview");
    window->showMaximized();
    waitFor([&] { return window->visibility() == QWindow::Maximized; }, "Could not maximize the editor.");
    QTest::keyClick(window, Qt::Key_F11);
    waitFor([&] { return window->visibility() == QWindow::FullScreen && !workspace->isVisible() && video->isVisible(); },
            "F11 did not enter preview-only full screen.");
    require(video->width() == window->width() && video->height() == window->height(),
            "The video preview did not fill the full screen viewport.");
    require(window->grabWindow().save(folder + "/fullscreen.png"), "Could not capture full screen.");
    QTest::keyClick(window, Qt::Key_Space);
    waitFor([&] { return preview.playing() && preview.position() > .1; }, "Playback keys failed in full screen.");
    if (preview.audioEnabled()) {
        waitFor([&] { return preview.audioLevels()[0].toDouble() > -60.; }, "Muted device playback did not reach the stereo meter.");
    }
    QTest::keyClick(window, Qt::Key_Space);
    require(!preview.playing() && preview.audioPeaks()[0].toDouble() == -60., "Pausing did not reset the meter.");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return window->visibility() == QWindow::Maximized && workspace->isVisible(); },
            "Esc did not restore the maximized workspace.");
    window->showNormal();
    window->resize(760,560);
    QTest::qWait(100);
    const auto pos = center(video);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, pos);
    QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, pos);
    waitFor([&] { return window->visibility() == QWindow::FullScreen; }, "Preview double-click did not enter full screen.");
    QTest::keyClick(window, Qt::Key_F11);
    waitFor([&] { return window->visibility() == QWindow::Windowed; }, "F11 did not exit full screen.");
    auto* meter = item("audioMeter");
    waitFor([&] { return meter->mapToScene({meter->width(),0}).x() <= window->width(); },
            "The stereo meter was clipped in the compact workspace.");
    if (mute->isEnabled()) QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center(mute));
    else preview.toggleMute();
    require(!preview.muted() && preview.volume() == 1.75 && !preview.dirty(), "Unmute did not recall the saved level.");

    auto* help = window->findChild<QObject*>("helpMenu");
    require(help && QMetaObject::invokeMethod(help, "open"), "Could not open the Help menu.");
    auto* command = window->findChild<QQuickItem*>("shortcutsMenuItem");
    auto* dialog = window->findChild<QObject*>("shortcutsDialog");
    waitFor([&] { return command && command->isVisible(); }, "Shortcuts command is unavailable.");
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center(command));
    waitFor([&] { return dialog && dialog->property("visible").toBool(); }, "Help did not open the shortcuts dialog.");
    QTest::keyClick(window, Qt::Key_Space);
    require(!preview.playing(), "The shortcuts dialog allowed transport keys through.");
    require(window->grabWindow().save(folder + "/shortcuts.png"), "Could not capture the shortcuts dialog.");
    auto* scroll = item("shortcutsScroll");
    auto* content = scroll->property("contentItem").value<QQuickItem*>();
    require(content, "The shortcuts dialog has no scrollable content.");
    const auto scrollPoint = center(scroll);
    QWheelEvent wheel(scrollPoint, window->mapToGlobal(scrollPoint), {}, {0, -360}, Qt::NoButton,
                     Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(window, &wheel);
    waitFor([&] { return content->property("contentY").toDouble() > 0.; }, "The shortcuts list did not scroll.");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return !dialog->property("visible").toBool(); }, "Esc did not close the shortcuts dialog.");
    require(QMetaObject::invokeMethod(help, "open"), "Could not reopen the Help menu.");
    auto* aboutCommand = window->findChild<QQuickItem*>("aboutMenuItem");
    auto* about = window->findChild<QObject*>("aboutDialog");
    waitFor([&] { return aboutCommand && aboutCommand->isVisible(); }, "About is missing from Help.");
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center(aboutCommand));
    waitFor([&] { return about && about->property("visible").toBool(); }, "Help did not open the About dialog.");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return !about->property("visible").toBool(); }, "Esc did not close About.");
    auto* sourcesTab = item("sourcesTab");
    auto* propertiesTab = item("propertiesTab");
    require(center(sourcesTab).x() < center(propertiesTab).x(), "Sources should be to the left of Properties.");
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center(sourcesTab));
    waitFor([&] { return item("sourcesImportButton")->isVisible(); }, "Import is missing from Sources.");
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center(propertiesTab));
    waitFor([&] { return item("clipProperties")->isVisible(); }, "The Properties tab did not open.");
    auto* timeField = item("timeField");
    require(item("editTimeline")->mapToScene({0,0}).y() < timeField->mapToScene({0,0}).y(),
            "The transport should sit below the timeline.");
    auto* loop = item("loopButton");
    auto* play = item("playButton");
    preview.selectClips({}, 0);
    require(!loop->isEnabled() && center(loop).x() > center(play).x() && center(loop).y() == center(play).y(),
            "The Loop button must sit to the right of Play and require a selection.");
    preview.selectClip(0);
    waitFor([&] { return center(volume).y() > center(timeField).y() + 8; },
            "The controls should wrap when both groups do not fit.");
    require(window->grabWindow().save(folder + "/playback-controls.png"), "Could not capture the playback controls.");
    window->resize(1120,723);
    waitFor([&] { return std::abs(center(volume).y() - center(timeField).y()) <= 1 &&
                         meter->mapToScene({meter->width(),0}).x() <= window->width(); },
            "The controls should share a row when both groups fit.");
    require(window->grabWindow().save(folder + "/playback-controls-wide.png"), "Could not capture the wide controls.");

    if (preview.duration() > 3.) preview.toggleMute();
    if (preview.duration() > 3.) {
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center(loop));
        require(preview.loopEnabled() && loop->property("checked").toBool() && !preview.playing() && !preview.dirty(),
                "The Loop button should arm looping without playing or editing the project.");
        require(window->grabWindow().save(folder + "/loop-controls.png"), "Could not capture the active Loop button.");
        preview.seek(preview.duration() - .2);
        waitFor([&] { return !preview.busy(); }, "Could not prepare playback near the project end.");
        preview.toggle();
        waitFor([&] { return preview.playing() && preview.position() < .15; },
                "Looping a selection at the project end did not restart playback.");
        QTest::keyClick(window, Qt::Key_L);
        require(!preview.loopEnabled() && !loop->property("checked").toBool() && preview.playing(),
                "L should turn Loop off while playback continues.");
        preview.toggle();

        for (const double cut : {.55, 1.1, 1.65}) {
            preview.seek(cut);
            waitFor([&] { return !preview.busy(); }, "Could not seek to a Loop test cut.");
            preview.split();
        }
        require(preview.clips().size() == 4, "Could not split the Loop test selection.");
        preview.selectClip(1);
        preview.deleteSelected();
        const auto clips = preview.clips();
        require(clips.size() == 3 && preview.gaps().size() == 1, "Could not create the gap between selected clips.");
        const double firstEnd = clips[0].toMap().value("end").toDouble();
        const double secondStart = clips[1].toMap().value("start").toDouble();
        const double secondEnd = clips[1].toMap().value("end").toDouble();
        preview.selectClip(0);
        preview.selectClip(1, true);
        QTest::keyClick(window, Qt::Key_L);
        require(preview.loopEnabled() && !preview.playing(), "L should arm Loop for multiple clips.");
        preview.seek(secondEnd + .2);
        waitFor([&] { return !preview.busy(); }, "Could not prepare playback of separated clips.");
        preview.toggle();
        require(preview.playing() && preview.position() < firstEnd,
                "Play from outside the Loop should start at the first selected clip.");
        waitFor([&] { return preview.position() > firstEnd + .1 && preview.position() < secondStart; },
                "Loop skipped the gap between selected clips.");
        waitFor([&] { return preview.position() > secondStart && preview.position() < secondEnd; },
                "Loop did not play the second selected clip.");
        waitFor([&] {
            require(preview.position() < secondEnd, "Loop advanced past the selected end.");
            return preview.playing() && preview.position() < firstEnd / 2;
        }, "Loop did not return to the first selected clip.");
        preview.selectClip(1);
        require(preview.playing() && preview.loopEnabled() && preview.position() >= secondStart,
                "Loop did not follow the updated selection.");
        preview.selectClips({}, 0);
        require(!preview.loopEnabled() && preview.playing() && !loop->isEnabled(),
                "Clearing the selection should turn Loop off and keep playing.");
        preview.toggle();
        for (int i = 0; i < 4; ++i) preview.undo();
        waitFor([&] { return !preview.busy() && preview.clips().size() == 1; }, "Could not restore the Loop fixture.");
    }
    if (preview.duration() > 6.) {
        preview.seek(0.);
        waitFor([&] { return !preview.busy(); }, "Could not prepare the start of playback.");
        QTest::qWait(100);
        QElapsedTimer latency;
        latency.start();
        preview.toggle();
        require(preview.audioEnabled() || !preview.busy(), "Play waited for video that was already prepared.");
        waitFor([&] { return !preview.busy() && preview.playing(); }, "Prepared playback did not start.");
        std::cout << "Prepared play: " << latency.elapsed() << " ms\n";
        const auto liveSeek = [&](auto navigate, double target, const char* label) {
            latency.restart();
            navigate();
            const auto landing = preview.position();
            require(!preview.busy() && preview.playing() && std::abs(landing-target) < .25,
                    "A live seek did not move the playhead without buffering.");
            waitFor([&] { return preview.playing() && preview.position() > landing+.015; },
                    "Playback did not advance from the new position.");
            std::cout << label << " to clock advancement: " << latency.elapsed() << " ms\n";
        };
        liveSeek([&] { QTest::keyClick(window,Qt::Key_Right); },5.,"Forward five seconds");
        liveSeek([&] { QTest::keyClick(window,Qt::Key_Left,Qt::ControlModifier); },0.,"Previous boundary");
        liveSeek([&] { QTest::keyClick(window,Qt::Key_Right); },5.,"Forward five seconds");
        liveSeek([&] { QTest::keyClick(window,Qt::Key_Left); },0.,"Backward five seconds");
        auto* timeline = item("editTimeline");
        const auto timelineSeek = [&](double position, double y, bool doubleClick, const char* label) {
            const auto viewStart = timeline->property("viewStart").toDouble();
            const auto scale = timeline->property("secondsPerPixel").toDouble();
            const auto point = timeline->mapToScene({(position-viewStart)/scale,y}).toPoint();
            // On a long timeline a single pixel can represent several seconds.
            const auto target = viewStart+timeline->mapFromScene(point).x()*scale;
            liveSeek([&] {
                QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point);
                if (doubleClick) QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,point);
            },target,label);
        };
        timelineSeek(preview.duration()*.4,18.,false,"Ruler click");
        timelineSeek(preview.duration()*.65,timeline->property("videoLaneY").toDouble()+24.,true,"Clip double-click");
        preview.toggle();
    }

    if (preview.duration() > 3.) {
        preview.seek(.8);
        waitFor([&] { return !preview.busy(); }, "Could not prepare a live edit.");
        preview.toggle();
        waitFor([&] { return preview.playing() && !preview.busy() && preview.position() > .95; },
                "Could not start playback for a live split.");
        auto peaks = preview.audioPeaks();
        preview.split();
        require(preview.clips().size() == 2 && preview.playing() && !preview.busy() && preview.audioPeaks() == peaks,
                "Splitting during playback reset the transport or meter.");
        const auto cut = preview.clips()[1].toMap()["start"].toDouble();
        preview.toggle();
        const auto playFrom = [&](double position) {
            preview.seek(position);
            waitFor([&] { return !preview.busy(); }, "Could not prepare playback before the edit point.");
            preview.toggle();
            waitFor([&] { return preview.playing() && !preview.busy(); }, "Playback before the edit point did not start.");
        };
        playFrom(cut-.45);
        waitFor([&] { return preview.playing() && preview.position() > cut+.12; }, "Playback stalled at a straight cut.");
        preview.toggle();
        playFrom(cut-.65);
        peaks = preview.audioPeaks();
        preview.moveClip(1,cut-.2,0);
        require(preview.clips()[1].toMap()["start"].toDouble() < cut &&
                preview.playing() && !preview.busy() && preview.audioPeaks() == peaks,
                "Moving a clip during playback did not create an overlap or preserve the transport and meter.");
        waitFor([&] { return preview.playing() && preview.position() > cut+.12; }, "Playback stalled in a crossfade.");
        preview.toggle();
    }
    std::cout << (preview.audioEnabled() ? "Device-clock stereo meter exercised.\n" : "No audio device used.\n");
}
void visualsSmoke(Preview& preview, QQuickWindow* window, const QString& file, const QString& folder) {
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    const auto waitFor = [&](auto ready, const char* message) {
        QElapsedTimer timeout;
        timeout.start();
        while (!ready() && timeout.elapsed() < 15000) QTest::qWait(20);
        require(ready(), message);
    };
    const auto source = QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath());
    preview.open(source);
    const auto range = [&] { return preview.waveformColumns(0, 0, preview.duration(), 40); };
    waitFor([&] { return preview.loaded() && !preview.busy() && !range().isEmpty(); },
            "Timeline waveform did not arrive.");
    const auto peaks = range();
    require(peaks.size() == 80 && std::ranges::any_of(peaks, [](const QVariant& peak) {
        return std::abs(peak.toDouble()) > .01;
    }), "Expected non-silent source peaks.");
    const auto thumb = [&] { return findVisual(window->contentItem(), "thumbnail_0_0"); };
    waitFor([&] { return thumb() && thumb()->property("status").toInt() == 1; },
            "Timeline thumbnail was not rendered.");
    auto* timeline = findVisual(window->contentItem(), "editTimeline");
    const auto sampleTile = [&] {
        const auto* tile = findVisual(window->contentItem(), "thumbnail_0_2");
        require(tile, "Expected a thumbnail in the visible portion of the clip.");
        return std::tuple(tile->x(), tile->width(), tile->property("source").toUrl());
    };
    require(timeline && timeline->width() > 240, "Timeline viewport is missing or too narrow.");
    timeline->setProperty("followEnabled", true);
    for (const double zoom : {.4, .7}) {
        timeline->setProperty("zoomDuration", preview.duration() * zoom);
        const double scale = timeline->property("secondsPerPixel").toDouble();
        const double threshold = 48 * (std::floor(timeline->width() / 48) - 1);
        timeline->setProperty("viewStart", (threshold - .5 - timeline->width()) * scale);
        const auto [x, width, image] = sampleTile();
        timeline->setProperty("viewStart", (threshold + .5 - timeline->width()) * scale);
        const auto [nextX, nextWidth, nextImage] = sampleTile();
        require(std::abs(x - nextX) < 1e-8 && std::abs(width - nextWidth) < 1e-8 && image == nextImage,
                "Follow scrolling changed a thumbnail's placement or source within its clip.");
    }
    timeline->setProperty("zoomDuration", 0.);
    timeline->setProperty("followEnabled", false);
    auto* waveform = findVisual(window->contentItem(), "waveform_0");
    require(waveform && waveform->isVisible(), "Timeline waveform canvas is missing.");
    const auto wheel = [&](double y, int delta, Qt::KeyboardModifiers modifiers) {
        const auto pos = timeline->mapToScene({timeline->width() / 2, y}).toPoint();
        QWheelEvent event(pos, window->mapToGlobal(pos), {}, {0, delta}, Qt::NoButton,
                          modifiers, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &event);
    };
    const double audioY = waveform->mapToItem(timeline, {0, waveform->height() / 2}).y();
    const double videoY = timeline->property("videoLaneY").toDouble() + 20;
    const double zoom = preview.duration() / 2;
    const auto verifyPan = [&](double y, Qt::KeyboardModifiers modifiers) {
        timeline->setProperty("zoomDuration", zoom);
        timeline->setProperty("viewStart", 0.);
        wheel(y, -120, modifiers);
        require(timeline->property("viewStart").toDouble() > 0 &&
                timeline->property("visibleDuration").toDouble() == zoom && preview.waveformGain() == 1.,
                "The wheel should pan without changing timeline or waveform zoom.");
    };
    verifyPan(audioY, Qt::ShiftModifier);
    verifyPan(videoY, Qt::ShiftModifier);
    verifyPan(audioY, Qt::ShiftModifier | Qt::AltModifier);
    verifyPan(audioY, Qt::ShiftModifier | Qt::ControlModifier);
    verifyPan(videoY, Qt::AltModifier);
    const auto beforeWaveformZoom = timeline->property("viewStart").toDouble();
    wheel(audioY, 120, Qt::AltModifier);
    require(std::abs(preview.waveformGain() - 1.35) < 1e-8 && preview.dirty() && range() == peaks,
            "Alt+wheel should change the drawing and mark the project dirty.");
    require(timeline->property("viewStart").toDouble() == beforeWaveformZoom,
            "Alt+wheel over audio should not pan the timeline.");

    QDir cache(folder + "/visuals");
    const auto files = cache.entryInfoList({"*.bin"}, QDir::Files);
    require(files.size() == 1, "Expected a persistent timeline preview cache.");
    const auto projectFile = QUrl::fromLocalFile(folder + "/visuals.splicelet");
    require(preview.saveProject(projectFile) && !preview.dirty(), "Could not save waveform zoom.");
    preview.setWaveformGain(4.);
    const auto revision = preview.visualsRevision();
    preview.openProject(projectFile);
    waitFor([&] { return !preview.busy() && preview.visualsRevision() > revision && range() == peaks; },
            "Project did not restore cached waveform peaks.");
    require(!preview.dirty() && std::abs(preview.waveformGain() - 1.35) < 1e-8 &&
            QFileInfo(files.front().filePath()).lastModified() == files.front().lastModified(),
            "Reopen did not restore zoom or rewrote the cached previews.");
    waitFor([&] { return thumb() && thumb()->property("status").toInt() == 1; },
            "Cached thumbnail was not rendered.");
    QImage screenshot;
    waitFor([&] {
        const auto* canvas = findVisual(window->contentItem(), "waveform_0");
        if (!canvas || !canvas->isVisible()) return false;
        screenshot = window->grabWindow();
        const auto point = (canvas->mapToScene({canvas->width()/4, canvas->height()/2}) *
                            screenshot.devicePixelRatio()).toPoint();
        for (int y = point.y() - 3; y <= point.y() + 3; ++y) {
            const auto ink = screenshot.pixelColor(point.x(), y);
            if (ink.red() < 130 && ink.green() < 170 && ink.blue() < 200) return true;
        }
        return false;
    }, "Cached waveform was not drawn to the timeline.");
    require(screenshot.save(folder + "/timeline-visuals.png"), "Could not save timeline screenshot.");

    preview.seek(preview.duration() / 2);
    waitFor([&] { return !preview.busy(); }, "Could not seek before splitting.");
    preview.split();
    waitFor([&] { return !preview.busy() && preview.clips().size() == 2; }, "Could not split preview fixture.");
    const auto middle = preview.clips()[1].toMap().value("start").toDouble();
    const auto right = preview.waveformColumns(1, middle, preview.duration(), 40);
    require(preview.waveformColumns(0, middle, preview.duration(), 40).isEmpty() && right.size() == 80,
            "The waveform sampled outside a split clip.");
    preview.selectClip(0);
    preview.selectClip(1, true);
    preview.joinSelected();
    waitFor([&] { return !preview.busy() && preview.clips().size() == 1; }, "Could not join preview fixture.");
    require(preview.waveformColumns(0, middle, preview.duration(), 40) == right,
            "A joined clip lost its source waveform mapping.");
}
void markerSmoke(Preview& preview, QQuickWindow* window, const QString& file, const QString& folder) {
    const auto require = [](bool ok, const char* message) {
        if (!ok) throw std::runtime_error(message);
    };
    const auto ready = [&] {
        QElapsedTimer timer;
        timer.start();
        while (preview.busy() && timer.elapsed() < 15000) QTest::qWait(20);
        require(!preview.busy(), "Marker preview timed out.");
        QTest::qWait(100);
    };
    const auto center = [&](const char* name) {
        auto* item = findVisual(window->contentItem(),name);
        if (!item || !item->isVisible()) throw std::runtime_error(std::string("Missing marker control: ") + name);
        return item->mapToScene(item->boundingRect().center()).toPoint();
    };
    const auto menu = [&](QPoint point, const char* command) {
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,point);
        QTest::qWait(200);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center(command));
        QTest::qWait(200);
    };
    preview.open(QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath()));
    ready();
    const auto duration = preview.duration();
    const auto chapters = preview.chapterMarkers();
    menu(center("clip_0_0"),"addMarkerItem");
    require(preview.manualMarkers().size() == 1 && preview.dirty(), "Add Marker failed.");
    preview.seek(duration / 4);
    ready();
    QTest::keyClick(window,Qt::Key_M);
    require(preview.manualMarkers().size() == 2, "Marker shortcut failed.");
    preview.undo();
    ready();
    preview.duplicateClipAt(0,duration,0);
    ready();
    require(preview.manualMarkers().size() == 2, "Marker missing on copy.");
    QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,center("manualMarker_1"));
    ready();
    center("markerName");
    QTest::keyClick(window,Qt::Key_M);
    QTest::keyClick(window,Qt::Key_Return);
    ready();
    const auto before = preview.manualMarkers();
    require(before.size() == 2 && before.front().toMap()["title"] == "m" &&
            before.back().toMap()["title"] == "m", "Shared marker rename failed.");
    const auto from = center("manualMarker_1"), to = from + QPoint(60,0);
    QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,from);
    QTest::mouseMove(window,to);
    QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,to);
    ready();
    const auto moved = preview.manualMarkers();
    require(moved.size() == 2 && moved.front().toMap()["sourceTime"] == moved.back().toMap()["sourceTime"] &&
            moved.front().toMap()["time"].toDouble() > before.front().toMap()["time"].toDouble(), "Shared drag failed.");
    QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center("manualMarker_1"));
    ready();
    require(preview.position() == moved.back().toMap()["time"].toDouble(), "Marker seek failed.");
    QTest::mouseMove(window,center("manualMarker_1"));
    QTest::qWait(500);
    require(window->grabWindow().save(folder+"/markers.png"), "Could not capture markers.");
    const auto url = QUrl::fromLocalFile(folder+"/markers.splicelet");
    require(preview.saveProject(url) && !preview.dirty(), "Marker save failed.");
    menu(center("manualMarker_0"),"deleteMarkerItem");
    require(preview.manualMarkers().isEmpty() && preview.dirty(), "Shared delete failed.");
    preview.undo();
    ready();
    require(preview.manualMarkers() == moved && !preview.dirty(), "Marker Undo failed.");
    preview.redo();
    ready();
    require(preview.manualMarkers().isEmpty(), "Marker Redo failed.");
    preview.openProject(url);
    ready();
    require(preview.manualMarkers() == moved && preview.chapterMarkers().size() == chapters.size()*2,
            "Reopening changed markers.");
    preview.trimClip(0,true,duration*.8);
    ready();
    require(preview.manualMarkers().size() == 1, "Trim did not hide the marker.");
    preview.trimClip(0,true,0);
    ready();
    require(preview.manualMarkers() == moved, "Extending did not restore the marker.");
}
void navigationSmoke(Preview& preview, QQuickWindow* window, const QString& file, const QString& folder) {
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    const auto ready = [&] {
        QElapsedTimer timeout;
        timeout.start();
        while (preview.busy() && timeout.elapsed() < 15000) QTest::qWait(20);
        require(!preview.busy(), "Timeline navigation timed out waiting for preview.");
    };
    const auto item = [&](const char* name) {
        auto* found = findVisual(window->contentItem(), name);
        if (!found) throw std::runtime_error(std::string("Missing timeline control: ") + name);
        return found;
    };
    preview.open(QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath()));
    ready();
    require(preview.hasVideo() && preview.hasAudio() && preview.duration() >= 2, "Use a video with audio at least two seconds long.");
    const auto duration = preview.duration();
    auto* timeline = item("editTimeline");
    const auto number = [timeline](const char* property) { return timeline->property(property).toDouble(); };
    const auto following = [timeline] { return timeline->property("followEnabled").toBool(); };
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-6; };
    const auto point = [timeline](double fraction, double y) {
        return timeline->mapToScene({timeline->width() * fraction, y}).toPoint();
    };
    const auto markers = preview.chapterMarkers();
    if (!markers.isEmpty()) {
        const auto path = QFileInfo(file).canonicalFilePath();
        const auto identity = project::sourceIdentity(path);
        require(identity.has_value(), "Cannot identify chapter fixture.");
        const auto cached = project::readCachedIndex(folder + "/source-index", path, *identity, [] { return false; });
        require(cached && cached->chapters.size() == size_t(markers.size()), "Chapter cache mismatch.");
        for (qsizetype i = 0; i < markers.size(); ++i) {
            const auto marker = markers[i].toMap();
            require(near(marker["time"].toDouble(), cached->chapters[i].position) &&
                    marker["title"].toString() == QString::fromStdString(cached->chapters[i].title),
                    "Cached chapter differs from the original marker.");
        }
        auto* marker = item("chapterMarker_0");
        const auto center = marker->mapToScene(marker->boundingRect().center()).toPoint();
        require(std::abs(center.x() - point(markers.front().toMap()["time"].toDouble()/duration, 28).x()) <= 1,
                "Chapter marker is not aligned with the ruler.");
        QTest::mouseMove(window, center);
        QTest::qWait(550);
        require(window->grabWindow().save(folder + "/chapter.png"), "Could not capture chapter tooltip.");
        const auto clickMarker = [&](QPoint target, double expected) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, target);
            ready();
            require(preview.position() == expected, "Chapter click did not seek to its exact timestamp.");
        };
        clickMarker(center + QPoint(2, -2), markers.front().toMap()["time"].toDouble());
        preview.duplicateClipAt(0, duration, 0);
        ready();
        const auto copies = preview.chapterMarkers();
        require(copies.size() == 2 * markers.size(), "Chapter markers did not follow the copy.");
        for (qsizetype i = 0; i < markers.size(); ++i) {
            const auto original = markers[i].toMap(), copy = copies[i + markers.size()].toMap();
            require(original["title"] == copy["title"] && original["sourceTime"] == copy["sourceTime"] &&
                    near(copy["time"].toDouble(), original["time"].toDouble() + duration),
                    "Incorrect chapter time on a copied clip.");
        }
        const auto copyName = QString("chapterMarker_%1").arg(markers.size()).toUtf8();
        auto* copiedMarker = item(copyName.constData());
        QTest::mouseMove(window, copiedMarker->mapToScene(copiedMarker->boundingRect().center()).toPoint());
        QTest::qWait(550);
        require(window->grabWindow().save(folder + "/chapter-copy.png"), "Could not capture copied chapter.");
        clickMarker(copiedMarker->mapToScene(copiedMarker->boundingRect().center()).toPoint(),
                    copies[markers.size()].toMap()["time"].toDouble());
        preview.undo();
        ready();
        require(preview.chapterMarkers() == markers, "Undo did not restore chapter markers.");
    }
    const auto dragBox = [&](QPoint start, QPoint end, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                             bool capture = false) {
        QTest::mousePress(window, Qt::LeftButton, modifiers, start);
        QTest::mouseMove(window, end);
        require(item("selectionRectangle")->isVisible(), "The rectangle did not appear during the drag.");
        if (capture)
            require(window->grabWindow().save(folder + "/selection-rectangle.png"),
                    "Could not save the selection rectangle screenshot.");
        QTest::mouseRelease(window, Qt::LeftButton, modifiers, end);
        require(!item("selectionRectangle")->isVisible(), "The rectangle stayed visible after the drag.");
    };
    const auto wheel = [&](QPoint angles, Qt::KeyboardModifiers modifiers) {
        const auto pos = point(.3, 10);
        QWheelEvent event(pos, window->mapToGlobal(pos), {}, angles, Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &event);
    };

    preview.seek(duration / 3);
    ready();
    auto* editMenu = window->findChild<QObject*>("editMenu");
    auto* splitCommand = window->findChild<QQuickItem*>("splitMenuItem");
    require(editMenu && splitCommand && QMetaObject::invokeMethod(editMenu,"open"), "Split is missing from Edit.");
    QTest::qWait(100);
    require(splitCommand->isVisible() && splitCommand->isEnabled(), "Edit > Split is unavailable.");
    QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,
        splitCommand->mapToScene({splitCommand->width()/2,splitCommand->height()/2}).toPoint());
    ready();
    const auto splitPosition = preview.selectionRange().value("start").toDouble();
    require(splitPosition > 0 && splitPosition < duration, "The fixture did not split.");
    require(preview.chapterMarkers() == markers, "Split lost or duplicated a chapter marker.");
    const auto checkSeekSnap = [&] {
        const auto boundaryFraction = splitPosition / duration;
        const auto inside = point(boundaryFraction - 4 / timeline->width(), 10);
        const auto outside = point(boundaryFraction - 12 / timeline->width(), 10);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, outside);
        require(preview.position() < splitPosition, "A seek outside the snap radius reached the boundary.");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, inside);
        require(near(preview.position(), splitPosition), "A ruler click missed the nearby clip boundary.");
        QTest::mouseClick(window, Qt::LeftButton, Qt::AltModifier, inside);
        require(preview.position() < splitPosition, "Alt did not bypass ruler snapping.");
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, outside);
        QTest::mouseMove(window, inside);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, inside);
        require(near(preview.position(), splitPosition), "A ruler drag missed the nearby clip boundary.");
        ready();
    };
    checkSeekSnap();
    QTest::keyClick(window, Qt::Key_Home);
    QTest::keyClick(window, Qt::Key_Right, Qt::ControlModifier);
    require(near(preview.position(), splitPosition), "Ctrl+Right missed the clip boundary.");
    QTest::keyClick(window, Qt::Key_Left, Qt::ControlModifier);
    require(near(preview.position(), 0), "Ctrl+Left missed the project start.");
    ready();

    // The playback clock can tick while QTest delivers a key press and release.
    constexpr double playbackTolerance = .08;
    const auto playPastSplit = [&] {
        QElapsedTimer timeout;
        timeout.start();
        while (preview.position() <= splitPosition + playbackTolerance && timeout.elapsed() < 350) QTest::qWait(10);
        require(preview.playing() && preview.position() > splitPosition + playbackTolerance,
            "Playback did not advance past the split.");
    };
    const auto jumpBackToSplit = [&] {
        QTest::keyClick(window, Qt::Key_Left, Qt::ControlModifier);
        if (!preview.playing() || std::abs(preview.position() - splitPosition) >= playbackTolerance)
            throw std::runtime_error(QString("Ctrl+Left during Play landed at %1 s instead of the split at %2 s (%3).")
                .arg(preview.position()).arg(splitPosition).arg(preview.status()).toStdString());
    };
    preview.seek((duration + splitPosition) / 2);
    ready();
    QTest::keyClick(window, Qt::Key_Space);
    playPastSplit();
    jumpBackToSplit();
    QTest::qWait(650);
    playPastSplit();
    QTest::keyClick(window, Qt::Key_Left, Qt::ControlModifier);
    if (!preview.playing() || preview.position() >= playbackTolerance)
        throw std::runtime_error(QString("The second Ctrl+Left during Play landed at %1 s instead of the start (%2).")
            .arg(preview.position()).arg(preview.status()).toStdString());

    preview.seek((duration + splitPosition) / 2);
    playPastSplit();
    jumpBackToSplit();
    QTest::qWait(1100);
    playPastSplit();
    jumpBackToSplit();
    QTest::keyClick(window, Qt::Key_Space);
    ready();

    auto* field = item("timeField");
    field->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_F);
    require(!following(), "Follow shortcut consumed text field input.");
    field->setProperty("text", "00:00:00.500");
    QTest::keyClick(window, Qt::Key_Return);
    require(!field->hasActiveFocus() && preview.position() > 0 && preview.position() <= .5,
            "The time field failed to seek or release focus.");
    ready();
    require(!preview.seekText("00:garbage") && preview.seekText("0.5"), "Time parsing accepted an invalid entry or rejected seconds.");
    ready();

    const auto wheelFraction = timeline->mapFromScene(point(.3, 10)).x() / timeline->width();
    const auto anchor = number("viewStart") + wheelFraction * number("visibleDuration");
    wheel({0, 120}, Qt::ControlModifier);
    require(number("visibleDuration") < duration && near(anchor, number("viewStart") + wheelFraction * number("visibleDuration")),
            "Ctrl+wheel failed to zoom around the pointer.");
    const auto wheelDuration = number("visibleDuration");
    QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
    require(near(number("visibleDuration"), wheelDuration / 2), "Ctrl+= failed to zoom in.");
    QTest::keyClick(window, Qt::Key_F);
    QTest::keyClick(window, Qt::Key_End);
    require(following() && near(number("viewStart"), duration - number("visibleDuration") / 2),
            "Follow or End failed to center the playhead.");
    wheel({120, 0}, Qt::NoModifier);
    require(!following() && number("viewStart") <= duration - number("visibleDuration") + 1e-6,
            "Horizontal panning did not release Follow and clamp the view.");
    const double beforeScrollbar = number("viewStart");
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point(.04, item("timelineScrollBar")->y() + 6));
    require(number("viewStart") < beforeScrollbar, "The timeline scrollbar did not pan.");
    QTest::keyClick(window, Qt::Key_Z);
    require(number("visibleDuration") < duration, "Fit did not zoom to the selected clip.");
    ready();

    preview.selectClips({}, 0);
    QTest::keyClick(window, Qt::Key_Z);
    require(near(number("visibleDuration"), duration), "Fit without a selection did not restore the full timeline.");
    preview.unlinkAudio();
    ready();
    checkSeekSnap();
    const auto videoY = number("videoLaneY");
    const auto audioY = number("audioLaneY");
    const auto audioCenter = audioY + number("audioLaneHeight") / 2;
    const auto laneSeparator = audioY - 2;
    const auto positionBeforeBox = preview.position();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, point(.7, laneSeparator));
    require(near(preview.position(), positionBeforeBox) && preview.selectionCount() == 0,
            "Clicking between lanes changed the playhead or selection.");
    dragBox(point(.03, 10), point(.97, audioCenter));
    require(preview.selectionCount() == 4 && near(preview.selectedLength(), duration),
            "The rectangle missed a lane or counted overlapping lane time twice.");
    dragBox(point(.97, number("lanesBottom") + 8), point(.03, videoY + 10), Qt::NoModifier, true);
    require(preview.selectionCount() == 4 && near(preview.position(), positionBeforeBox),
            "Dragging up from below the lanes did not select both lanes without seeking.");
    dragBox(point(.03, laneSeparator), point(.97, audioCenter));
    require(preview.selectionCount() == 2 && preview.activeLane() == 1,
            "A rectangle starting between lanes reached the video lane or missed the audio lane.");
    dragBox(point(.03, 10), point(.97, audioCenter));
    dragBox(point(.03, 10), point(splitPosition / duration * .9, audioCenter), Qt::ControlModifier);
    require(preview.selectionCount() == 2 && near(preview.selectedLength(), duration - splitPosition),
            "Ctrl rectangle did not toggle against the original selection.");

    QTest::keyClick(window, Qt::Key_Z);
    // Pan toward the start while a ruler drag is held at the left edge.
    const auto beforeDrag = number("viewStart");
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, point(.3, 10));
    QTest::mouseMove(window, point(.005, 10));
    QTest::qWait(160);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, point(.005, 10));
    require(number("viewStart") < beforeDrag, "A ruler drag at the viewport edge did not scroll.");
    require(window->grabWindow().save(folder + "/timeline.png"), "Could not save the navigation screenshot.");

    preview.seek(splitPosition);
    ready();
    auto* playhead = item("timelinePlayhead");
    require(playhead->antialiasing(), "The playhead line is not antialiased.");
    for (const int zoom : {2,5}) {
        timeline->setProperty("zoomDuration",duration/zoom);
        const auto fractionalX = std::floor(timeline->width()*.35)+.35;
        timeline->setProperty("viewStart",preview.position()-fractionalX*number("secondsPerPixel"));
        QTest::qWait(50);
        require(playhead->isVisible() && near(playhead->x(),fractionalX),
                "The zoomed playhead lost its fractional position.");
        require(window->grabWindow().save(folder + QString("/playhead-%1x.png").arg(zoom)),
                "Could not save the zoomed playhead screenshot.");
    }
    timeline->setProperty("zoomDuration", 0);
    preview.moveClip(1, splitPosition + duration * .2, 0);
    ready();
    auto* gap = item("gap_0_0");
    const auto gapPoint = gap->mapToScene({gap->width() / 2, 4}).toPoint();
    const auto clipPoint = point(.97, videoY + 20);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, gapPoint);
    const auto gapSeek = preview.position();
    require(gapSeek > splitPosition, "A gap click did not seek inside the gap.");
    dragBox(gapPoint, clipPoint);
    require(preview.selectionCount() == 1 && preview.activeLane() == 0
                && near(preview.position(), gapSeek),
            "Dragging from inside a gap did not select the adjacent video clip without seeking.");
    preview.selectClips({}, 0);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, clipPoint);
    require(preview.selectionCount() == 1 && near(preview.position(), gapSeek),
            "A clip click did not select the clip without seeking.");
    QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, clipPoint);
    require(preview.position() > gapSeek, "A clip double-click did not seek.");
    ready();
}
void projectSmoke(Preview& preview, QQuickWindow* window, const QStringList& files, const QString& folder) {
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    const auto ready = [&] {
        QElapsedTimer timeout;
        timeout.start();
        while (preview.busy() && timeout.elapsed() < 15000) QTest::qWait(20);
        if (preview.busy()) throw std::runtime_error(("Project smoke timed out: " + preview.status()).toStdString());
    };
    const auto local = [](const QString& path) { return QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()); };
    const auto read = [](const QUrl& url) {
        QFile file(url.toLocalFile());
        if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read saved project.");
        return file.readAll();
    };
    require(files.size() == 3,"Project smoke needs three media files.");
    const auto second = folder + "/second." + QFileInfo(files[1]).suffix();
    require(QFile::copy(files[1],second),"Cannot copy smoke media.");
    preview.importUrls({local(files[0]),local(second),local(files[2])});
    ready();
    require(preview.importedSources().size() == 3,"Source import failed.");
    const auto cacheDirectory = folder+"/source-index";
    const auto never = [] { return false; };
    const auto cachedFile = [&](const QString& path) {
        return QDir(cacheDirectory).filePath(QString::fromLatin1(
            QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex())+".index");
    };
    const auto checkIndex = [&](const QString& file) {
        const auto path = QFileInfo(file).canonicalFilePath();
        const auto identity = project::sourceIdentity(path);
        require(identity.has_value(),"Cannot identify cache fixture.");
        const auto cached = project::readCachedIndex(cacheDirectory,path,*identity,never);
        const auto fresh = media::inspect(path.toStdString(),never);
        require(cached == fresh && edit::Model(*cached).takeGrid() == edit::Model(fresh).takeGrid(),
            "Cached index or exact source edges differ from fresh inspection.");
        auto different = *identity;
        ++different.size;
        require(!project::readCachedIndex(cacheDirectory,path,different,never),
            "A changed source identity reused a cache entry.");
        return cachedFile(path);
    };
    checkIndex(files[0]);
    const auto corruptIndex = checkIndex(second);
    const auto warmIndex = checkIndex(files[2]);
    const auto marker = QDateTime(QDate(2000,1,1),QTime(0,0),QTimeZone::utc());
    {
        QFile entry(warmIndex);
        require(entry.open(QIODevice::ReadWrite) && entry.setFileTime(marker,QFileDevice::FileModificationTime),
            "Cannot mark the warm cache entry.");
    }

    const auto click = [&](const QString& objectName, QFlags<Qt::KeyboardModifier> modifiers = {}) {
        auto* item = findVisual(window->contentItem(),objectName);
        if (!item) throw std::runtime_error(("Cannot find " + objectName).toStdString());
        const auto point = item->mapToScene(QPointF(item->width()/2,item->height()/2)).toPoint();
        QTest::mouseClick(window,Qt::LeftButton,modifiers,point);
    };
    const double originalDuration = preview.duration();
    click("propertiesTab");
    click("clipNameField");
    QTest::keyClick(window,Qt::Key_A);
    QTest::keyClick(window,Qt::Key_D);
    require(preview.clips().size() == 1,"D duplicated while the clip-name field had focus.");
    click("clip_0_0");
    require(preview.selectedFades().value("customName").toString() == "ad",
        "Clicking the timeline did not commit the edited clip name.");
    QTest::keyClick(window,Qt::Key_D);
    ready();
    require(preview.clips().size() == 2 && preview.duration() == 2*originalDuration &&
        preview.selectedFades().value("customName").toString() == "ad",
        "D did not duplicate the named clip into adjacent space.");
    preview.undo();
    ready();

    const auto enterSpace = [&](const char* actionName, const QString& seconds) {
        auto* action = window->findChild<QObject*>(actionName);
        require(action && QMetaObject::invokeMethod(action,"trigger",Q_ARG(QObject*,nullptr)),
            "Cannot trigger Add space.");
        QTest::qWait(50);
        auto* field = findVisual(window->contentItem(),"spaceSeconds");
        require(field && field->hasActiveFocus(),"Add space did not focus the duration field.");
        field->setProperty("text","0");
        QTest::keyClick(window,Qt::Key_Return);
        require(field->hasActiveFocus(),"Invalid space unexpectedly closed the dialog.");
        field->setProperty("text",seconds);
        QTest::keyClick(window,Qt::Key_Return);
        ready();
    };
    enterSpace("addStartSpaceAction","0.375");
    require(preview.clips().first().toMap().value("start").toDouble() == .375 &&
        std::abs(preview.position()-.375) < 1e-8,"Adding space at the start did not shift the clip and playhead.");
    const auto trailing = int(std::ceil(originalDuration))+2;
    enterSpace("addEndSpaceAction",QString::number(trailing));
    require(std::abs(preview.duration()-originalDuration-trailing-.375) < 1e-8,
        "Adding space at the end did not preserve the extent.");
    auto* clip = findVisual(window->contentItem(),"clip_0_0");
    require(clip,"Cannot find the clip for Ctrl-drag.");
    const auto point = clip->mapToScene(QPointF(clip->width()/2,clip->height()/2));
    const auto destination = point+QPointF(clip->width(),0);
    QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point.toPoint());
    QTest::mouseMove(window,destination.toPoint());
    require(window->cursor().shape() == Qt::ClosedHandCursor,"Move cursor disappeared outside the original clip.");
    QTest::keyPress(window,Qt::Key_Control);
    require(window->cursor().shape() == Qt::DragCopyCursor,"Pressing Ctrl mid-drag did not show the copy cursor.");
    QTest::keyRelease(window,Qt::Key_Control);
    require(window->cursor().shape() == Qt::ClosedHandCursor,"Releasing Ctrl mid-drag did not restore the move cursor.");
    QTest::keyPress(window,Qt::Key_Control);
    QTest::mouseRelease(window,Qt::LeftButton,Qt::ControlModifier,destination.toPoint());
    QTest::keyRelease(window,Qt::Key_Control);
    ready();
    require(window->cursor().shape() != Qt::DragCopyCursor,"The copy cursor remained after release.");
    require(preview.clips().size() == 2 && preview.selectedFades().value("customName").toString() == "ad" &&
        preview.clips().first().toMap().value("start").toDouble() == .375,"Ctrl-drag did not copy the clip.");
    for (int i = 0; i < 3; ++i) {
        preview.undo();
        ready();
    }
    require(preview.clips().size() == 1 && preview.duration() == originalDuration &&
        std::abs(preview.position()) < 1e-8,"Undo did not restore the extent and playhead.");
    preview.deleteSelected();
    ready();
    preview.removeSource(0);
    preview.appendSource(1);
    ready();
    require(preview.hasAudio() && preview.duration() >= 3,"Project smoke needs a second source with audio and at least three seconds.");
    const auto length = preview.duration();
    const auto aspect = preview.displayAspect();
    preview.seek(length/2);
    ready();
    preview.split();
    ready();
    preview.selectClip(0);
    preview.selectClip(1,true);
    preview.joinSelected();
    ready();
    const auto compound = preview.selectedFades().value("id").toString();
    require(preview.clips().size() == 1 && !compound.isEmpty(),"Cannot join the project smoke clips.");
    preview.setClipName(compound,QString::fromUtf8("Opening shot — a & b"));
    preview.setSelectedFade(compound,true,true,length*.75);
    ready();
    preview.setSelectedFade(compound,false,false,length*.75);
    ready();
    preview.appendSource(1);
    ready();
    preview.selectClip(1);
    preview.moveClip(1,length+.5);
    ready();
    preview.unlinkAudio();
    ready();
    preview.selectClip(1,false,false,1);
    preview.deleteSelected();
    ready();
    require(preview.addSpace(true,"0.125"),"Cannot add space at the start of both independent lanes.");
    ready();
    require(preview.addSpace(false,"0.375"),"Cannot add space at the end of both independent lanes.");
    ready();
    preview.moveSource(2,1);
    const auto first = local(folder+"/first.splicelet");
    const auto copy = local(folder+"/copy.splicelet");
    const auto legacy = local(folder+"/legacy.splicelet");
    require(preview.dirty() && preview.saveProject(first) && !preview.dirty(),"Initial project save failed.");
    const auto expected = read(first);
    const auto saved = project::read(first.toLocalFile());
    require(saved.sourceOrder == std::vector<size_t>{2,1} && !saved.sources[0].identity &&
        saved.timeline.audioClips && saved.timeline.audioClips->size() == 1 && saved.timeline.clips.size() == 2 &&
        saved.timeline.clips[0].start == edit::Time(1,8) && saved.timeline.audioClips->front().start == edit::Time(1,8) &&
        saved.timeline.clips[0].name == "Opening shot — a & b" &&
        saved.timeline.clips[0].children.size() == 2 && edit::Time{} < saved.timeline.clips[0].fades.video.in &&
        edit::Time{} < saved.timeline.clips[0].fades.audio.out && !saved.timeline.clips[0].children[1].leftReserve.empty() &&
        length < saved.timeline.clips[1].start.seconds(),"Smoke project did not exercise the intended timeline and effects.");
    preview.undo();
    ready();
    require(preview.dirty(),"Undo should differ from the saved project.");
    preview.redo();
    ready();
    require(!preview.dirty(),"Redo should return to the saved project.");
    save(corruptIndex,"incomplete cache entry");
    preview.openProject(first);
    preview.cancelImport();
    preview.openRecentProject(first.toLocalFile());
    ready();
    if (preview.dirty() || preview.canUndo() || preview.lanesLinked() || preview.clips().size() != 2 ||
        preview.displayAspect() != aspect)
        throw std::runtime_error(("Reopening the saved montage failed: " + preview.status()).toStdString());
    require(QFileInfo(warmIndex).lastModified() == marker,"Reopening rewrote an unchanged index.");
    checkIndex(second);
    require(preview.saveProject(copy) && read(copy) == expected &&
        preview.recentProjects().size() == 2 && preview.recentProjects().front() == copy.toLocalFile(),
        "Save As did not round-trip the project or update recents.");
    preview.selectClip(0);
    QTest::qWait(50);
    auto* nameField = findVisual(window->contentItem(),"clipNameField");
    require(nameField && nameField->isVisible() &&
        nameField->property("text").toString() == QString::fromUtf8("Opening shot — a & b"),
        "Properties did not display the name after reopening.");
    require(window->grabWindow().save(folder+"/timeline-editing.png"),"Cannot save the timeline screenshot.");
    preview.selectClip(1);
    preview.deleteSelected();
    ready();
    QTest::keyClick(window,Qt::Key_O,Qt::ControlModifier);
    auto* confirmation = window->findChild<QObject*>("discardChangesDialog");
    require(confirmation && confirmation->property("visible").toBool(),"Ctrl+O did not prompt about unsaved changes.");
    QTest::keyClick(window,Qt::Key_Escape);
    QTest::qWait(150);
    require(!confirmation->property("visible").toBool() && preview.dirty(),"Cancelling the prompt changed the project.");
    QTest::keyClick(window,Qt::Key_S,Qt::ControlModifier);
    require(!preview.dirty() && read(copy) != expected,"Ctrl+S did not save to the current file.");
    preview.selectClip(0);
    preview.deleteSelected();
    ready();
    const auto verifyRejected = [&](const QUrl& url, const QString& message) {
        preview.openProject(url);
        ready();
        auto* dialog = window->findChild<QObject*>("projectErrorDialog");
        require(dialog && dialog->property("visible").toBool() && dialog->property("message").toString().contains(message),
            "The failed open did not show the expected project error.");
        require(preview.projectUrl() == copy && preview.dirty() && preview.clips().empty(),
            "Failed open replaced the current project.");
        QTest::keyClick(window,Qt::Key_Escape);
        QTest::qWait(150);
    };
    save(legacy.toLocalFile(),R"({"format":"splicelet","version":4})");
    verifyRejected(legacy,"incompatible format from an earlier version of Splicelet");
    const auto corrupt = local(folder+"/corrupt.splicelet");
    auto invalid = saved;
    invalid.timeline.clips[0].children[0].range.end = SIZE_MAX;
    project::write(corrupt.toLocalFile(),invalid);
    verifyRejected(corrupt,"Invalid project timeline");
    require(QFile::rename(second,second+".moved"),"Cannot move smoke media.");
    verifyRejected(first,"Source is missing or has changed");
    require(QFile::rename(second+".moved",second),"Cannot restore smoke media.");
    const auto newProject = [&] { QTest::keyClick(window,Qt::Key_N,Qt::ControlModifier); };
    const auto promptVisible = [&] { return confirmation->property("visible").toBool(); };
    newProject();
    require(promptVisible(),"Ctrl+N did not prompt about unsaved changes.");
    QTest::keyClick(window,Qt::Key_Escape);
    QTest::qWait(150);
    require(preview.dirty() && preview.projectUrl()==copy && !promptVisible(),"Cancel replaced the current project.");
    const auto beforeDiscard = read(copy);
    newProject();
    require(promptVisible() && QMetaObject::invokeMethod(confirmation,"discarded"),"Cannot discard changes.");
    QTest::qWait(150);
    require(!preview.loaded() && !preview.dirty() && preview.projectUrl().isEmpty() && !preview.canUndo() &&
        preview.importedSources().empty() && read(copy)==beforeDiscard,"Discard did not start a blank project.");
    preview.openProject(copy);
    ready();
    preview.setVolume(preview.volume()==.5 ? .75 : .5);
    newProject();
    require(promptVisible() && QMetaObject::invokeMethod(confirmation,"accept") &&
        !preview.loaded() && preview.clips().empty() && read(copy)!=beforeDiscard,"Save before New project failed.");
    QTest::qWait(150);
    preview.openProject(copy);
    ready();
    newProject();
    require(!promptVisible() && !preview.loaded() && preview.projectUrl().isEmpty(),"Clean project prompted on Ctrl+N.");
    preview.openProject(copy);
    ready();
    preview.setVolume(preview.volume()==.5 ? .75 : .5);
    window->close();
    require(confirmation->property("visible").toBool(),"Closing did not prompt about unsaved changes.");
    require(QMetaObject::invokeMethod(confirmation,"accept") && !preview.dirty() && !window->isVisible(),
        "Saving from the close prompt did not complete the pending close.");
}
int probe(const QCommandLineParser& parser) {
    const auto output = parser.value("output");
    if (output.isEmpty()) throw std::runtime_error("--probe requires --output (a new directory).");
    if (QFileInfo::exists(output)) throw std::runtime_error("Probe output already exists. Choose a new directory.");
    if (!QDir().mkpath(output)) throw std::runtime_error("Cannot create probe directory.");
    const double position = parser.value("position").toDouble();
    const int frameLimit = parser.value("count").toInt();
    const double audioSeconds = parser.value("audio-seconds").toDouble();
    if (!std::isfinite(position) || position < 0 || frameLimit < 1 || frameLimit > 100 ||
        !std::isfinite(audioSeconds) || audioSeconds <= 0 || audioSeconds > 30)
        throw std::runtime_error("Invalid probe limits.");
    QElapsedTimer timer; timer.start();
    const auto source = media::inspect(parser.value("probe").toStdString(), []{return false;});
    const auto indexMs = timer.elapsed();
    QJsonArray pts, anchors;
    for (auto stamp : source.pts) pts.append(QString::number(stamp));
    for (auto anchor : source.anchors) anchors.append(QJsonArray{QString::number(anchor.pts),QString::number(anchor.sample)});
    QJsonArray frames;
    timer.restart();
    double firstFrameMs = -1;
    media::video(source,position,true,[]{return false;},[&](media::Frame&& frame) {
        if (firstFrameMs < 0) firstFrameMs = double(timer.nsecsElapsed()) / 1e6;
        const QByteArrayView bytes(reinterpret_cast<const char*>(frame.rgb.data()),qsizetype(frame.rgb.size()));
        frames.append(QJsonObject{{"position",frame.position},{"end",frame.end},{"width",frame.width},{"height",frame.height},
            {"sha256",QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex())}});
        return frames.size() < frameLimit;
    });
    std::vector<float> audio;
    const size_t limit = size_t(std::llround(audioSeconds * 48000)) * 2;
    media::audio(source,position,[]{return false;},[&](std::vector<float>&& samples) {
        samples.resize(std::min(samples.size(),limit-audio.size()));
        audio.insert(audio.end(),samples.begin(),samples.end());
        return audio.size() < limit;
    });
    save(output + "/audio.f32",QByteArray(reinterpret_cast<const char*>(audio.data()),qsizetype(audio.size()*sizeof(float))));
    QJsonObject report{{"version",BUILD_LABEL},{"path",QString::fromStdString(source.path)},
        {"position",position},{"origin",source.origin},{"duration",source.duration},
        {"hasVideo",source.video},{"hasAudio",source.audio},{"audioRate",source.audioRate},
        {"videoTimeBase",QJsonArray{source.videoTimeBase.num,source.videoTimeBase.den}},
        {"pts",pts},{"anchors",anchors},{"audioEnd",QString::number(source.audioEnd)},
        {"frames",frames},{"indexMs",double(indexMs)},{"firstFrameMs",firstFrameMs},
        {"audioFrames",double(audio.size()/2)}, {"ffmpegMode","linked libraries"}};
    save(output + "/report.json",QJsonDocument(report).toJson());
    std::cout << "Probe saved: " << output.toStdString() << '\n';
    return 0;
}
}
int main(int argc, char** argv) {
    try {
        qInstallMessageHandler([](QtMsgType type,const QMessageLogContext&,const QString& message) {
            std::cerr<<message.toStdString()<<'\n';
            if(type==QtFatalMsg)std::abort();
        });
        if (argc == 2 && QByteArray(argv[1]) == "--version") {
            std::cout << BUILD_LABEL << '\n';
            return 0;
        }
        QLocale::setDefault(QLocale::c());
        bool headless = false;
        for (int i=1;i<argc;++i) if (QByteArray(argv[i])=="--probe" || QByteArray(argv[i])=="--edit-probe" || QByteArray(argv[i])=="--self-test") headless = true;
        if (headless && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM","offscreen");
        QGuiApplication app(argc,argv);
        app.setApplicationName("Splicelet");
        app.setOrganizationName("Splicelet");
        app.setApplicationDisplayName("Splicelet");
        app.setApplicationVersion(APP_DISPLAY_VERSION);
        app.setWindowIcon(QIcon(":/assets/splicelet.svg"));
        QQuickStyle::setStyle("Basic");
        if (QFontDatabase::families().isEmpty()) {
            const auto fonts = qEnvironmentVariable("SystemRoot") + "/Fonts/";
            QFontDatabase::addApplicationFont(fonts+"segoeui.ttf");
            QFontDatabase::addApplicationFont(fonts+"consola.ttf");
        }
        QCommandLineParser parser;
        parser.setApplicationDescription("Splicelet video editor");
        parser.addHelpOption(); parser.addVersionOption();
        parser.addPositionalArgument("source","Optional local media or .splicelet project file.");
        parser.addOption({"muted","Disable device output and use the wall clock."});
        parser.addOption({"self-test","Check sample rounding and PTS navigation."});
        parser.addOption({"probe","Write native decoder comparison data.","source"});
        parser.addOption({"edit-probe","Exercise montage edits and export without a window.","source"});
        parser.addOption({"script","JSON operation script for edit-probe.","path"});
        parser.addOption({"output","New output directory for probe/smoke evidence.","directory"});
        parser.addOption({"position","Probe seek position in seconds.","seconds","0"});
        parser.addOption({"count","Probe video frame limit.","frames","8"});
        parser.addOption({"audio-seconds","Probe PCM length.","seconds","1"});
        parser.addOption({"smoke-test","Exercise the real QML window automatically."});
        parser.addOption({"edit-smoke","Also exercise timeline editing and export (source at most 30 s)."});
        parser.addOption({"unlink-smoke","Exercise Unlink audio and lane-specific editing in the real QML window."});
        parser.addOption({"join-smoke","Also join the overlapping clips and apply a fade in the real QML window."});
        parser.addOption({"crossfade-smoke","Exercise two-source import, move and trim crossfades, and export."});
        parser.addOption({"sources-smoke","Exercise the Sources library with three local media files."});
        parser.addOption({"project-smoke","Exercise native projects and prompts with three local media files."});
        parser.addOption({"navigation-smoke","Exercise timeline navigation and selection with one local video."});
        parser.addOption({"marker-smoke","Check shared manual markers with one local video."});
        parser.addOption({"visuals-smoke","Check timeline previews, waveform zoom, and cache reuse."});
        parser.addOption({"playback-controls-smoke","Check listening settings, full screen and shortcut help."});
        parser.process(app);
        std::cout << "Starting " << BUILD_LABEL << '\n';
        if (parser.isSet("self-test")) {auto result=media::selfTest();return result?result:editingSelfTest();}
        if (parser.isSet("probe")) return probe(parser);
        if (parser.isSet("edit-probe"))return editingProbe(parser.value("edit-probe"),parser.value("script"),parser.value("output"));
        const auto files = parser.positionalArguments();
        const auto projectOutput = QFileInfo(parser.value("output")).absoluteFilePath();
        const bool isolated = parser.isSet("project-smoke") || parser.isSet("navigation-smoke") ||
            parser.isSet("visuals-smoke") || parser.isSet("playback-controls-smoke") || parser.isSet("marker-smoke");
        if (isolated) {
            if (parser.value("output").isEmpty() || QFileInfo::exists(projectOutput) || !QDir().mkpath(projectOutput))
                throw std::runtime_error("Smoke requires a new --output directory.");
            QSettings::setDefaultFormat(QSettings::IniFormat);
            QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,projectOutput);
        }
        auto* provider = new FrameProvider;
        Preview preview(provider,parser.isSet("muted"),
            isolated ? projectOutput+"/source-index" : project::indexCacheDirectory());
        QQmlApplicationEngine engine;
        engine.addImageProvider("frames",provider);
        engine.setInitialProperties({{"preview",QVariant::fromValue(&preview)}});
        engine.load(QUrl("qrc:/qml/Main.qml"));
        if (engine.rootObjects().isEmpty()) throw std::runtime_error("QML startup failed.");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().front());
        EditorKeys editorKeys(window,&preview);app.installEventFilter(&editorKeys);
        QObject::connect(&app,&QCoreApplication::aboutToQuit,&preview,&Preview::close);
        if (parser.isSet("playback-controls-smoke")) {
            if (files.size() != 1) throw std::runtime_error("Playback smoke requires one local video with audio.");
            QTest::qWait(150);
            playbackControlsSmoke(preview,window,files.front(),projectOutput);
            std::cout << "Playback controls smoke passed.\n";
            return 0;
        }
        if (parser.isSet("visuals-smoke")) {
            if (files.size() != 1) throw std::runtime_error("Visuals smoke requires one local video with audio.");
            QTest::qWait(150);
            visualsSmoke(preview,window,files.front(),projectOutput);
            std::cout << "Timeline visuals smoke passed.\n";
            return 0;
        }
        if (parser.isSet("marker-smoke")) {
            if (files.size() != 1) throw std::runtime_error("Marker smoke requires one local video.");
            QTest::qWait(150);
            markerSmoke(preview,window,files.front(),projectOutput);
            std::cout << "Marker smoke passed.\n";
            return 0;
        }
        if (parser.isSet("navigation-smoke")) {
            if (files.size() != 1) throw std::runtime_error("Navigation smoke requires one local video with audio.");
            QTest::qWait(150);
            navigationSmoke(preview, window, files.front(), projectOutput);
            std::cout << "Navigation smoke passed.\n";
            return 0;
        }
        if (parser.isSet("project-smoke")) {
            QTest::qWait(150);
            projectSmoke(preview,window,files,projectOutput);
            std::cout << "Project smoke passed.\n";
            return 0;
        }
        if (!files.isEmpty()) QTimer::singleShot(0,&preview,[&preview,files] {
            const QFileInfo file(files.front());
            const auto url = QUrl::fromLocalFile(file.absoluteFilePath());
            if (file.suffix().compare("splicelet",Qt::CaseInsensitive) == 0) preview.openProject(url);
            else preview.open(url);
        });
        QTimer smokeTimer;
        int phase = 0, oldRevision = 0;
        QElapsedTimer total, phaseTime;
        double previous = 0;
        if (parser.isSet("smoke-test")) {
            if (files.isEmpty() || parser.value("output").isEmpty()) throw std::runtime_error("Smoke requires a source and --output.");
            if (QFileInfo::exists(parser.value("output"))) throw std::runtime_error("Smoke output already exists.");
            QDir().mkpath(parser.value("output"));
            total.start(); phaseTime.start();
            QObject::connect(&smokeTimer,&QTimer::timeout,&app,[&] {
                try {
                    if (total.elapsed()>120000) throw std::runtime_error("Smoke timed out: " + preview.status().toStdString());
                    const auto folder = parser.value("output");
                    auto dragCrossfadeEdge = [&](int direction) {
                        auto* handle = findVisual(window->contentItem(), "trim_right_0_0");
                        auto* timeline = findVisual(window->contentItem(), "editTimeline");
                        if (!handle || !timeline) throw std::runtime_error("Crossfade trim handle is missing.");
                        const auto outgoingEnd = preview.clips()[0].toMap()["end"].toDouble();
                        const auto incomingStart = preview.clips()[1].toMap()["start"].toDouble();
                        const auto press = handle->mapToScene(QPointF(handle->width()/2,handle->height()/2)).toPoint();
                        const auto drag = press + QPoint(direction*qRound(timeline->width()*.38*previous/preview.duration()),0);
                        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,press);
                        QTest::mouseMove(window,drag);
                        const auto trimEnd = timeline->property("trimEnd").toDouble();
                        if (timeline->property("trimIndex").toInt() != 0 ||
                            (direction < 0 ? trimEnd >= incomingStart : trimEnd <= incomingStart) ||
                            preview.clips()[0].toMap()["end"].toDouble() != outgoingEnd)
                            throw std::runtime_error("Crossfade trim did not preview the new edge before release.");
                        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,drag);
                    };
                    auto finishSmoke=[&] {
                        save(folder+"/report.json",QJsonDocument(QJsonObject{{"passed",true},{"elapsedMs",double(total.elapsed())},
                            {"importMs",preview.importMs()},{"seekMs",preview.seekMs()},{"audioStatus",preview.audioStatus()},
                            {"editing",parser.isSet("edit-smoke")},{"joining",parser.isSet("join-smoke")},{"unlinking",parser.isSet("unlink-smoke")},{"sources",parser.isSet("sources-smoke")},{"checks",QJsonArray{"import","seek","clock","pause","rapid seeks","end","cancel import","failed import","shortcuts","compact layout","shutdown"}}}).toJson());
                        smokeTimer.stop();preview.close();app.exit(0);
                    };
                    if (preview.status().startsWith("Playback failed") ||
                        (phase != 60 && preview.status().startsWith("Import failed")))
                        throw std::runtime_error(preview.status().toStdString());
                    if (phase==0 && preview.loaded() && !preview.busy()) {
                        window->grabWindow().save(folder+"/loaded.png");
                        oldRevision=preview.frameRevision(); preview.seek(std::min(180.,preview.duration()/2)); ++phase;
                    } else if (phase==1 && !preview.busy() && (!preview.hasVideo() || preview.frameRevision()>oldRevision)) {
                        window->grabWindow().save(folder+"/seek.png");
                        previous=preview.position(); preview.toggle(); phaseTime.restart(); ++phase;
                    } else if (phase==2 && phaseTime.elapsed()>1200 && !preview.busy()) {
                        if (preview.position()<=previous+.1) throw std::runtime_error("Transport clock did not advance.");
                        preview.toggle(); ++phase;
                    } else if (phase==3 && !preview.busy()) {
                        preview.seek(0.); preview.seek(preview.duration()*.2); preview.seek(preview.duration()*.8); ++phase;
                    } else if (phase==4 && !preview.busy()) {
                        if (std::abs(preview.position()-preview.duration()*.8)>1.) throw std::runtime_error("Stale seek was published.");
                        preview.seek(std::max(0.,preview.duration()-.12)); preview.toggle(); phaseTime.restart(); ++phase;
                    } else if (phase==5 && !preview.playing() && !preview.busy()) {
                        window->grabWindow().save(folder+"/end.png");
                        window->resize(760,560);
                        QTest::keyClick(window,Qt::Key_Home); phaseTime.restart(); ++phase;
                    } else if (phase==6 && !preview.busy() && phaseTime.elapsed()>300) {
                        if (preview.position()>.001) throw std::runtime_error("Home shortcut failed.");
                        window->grabWindow().save(folder+"/compact.png");
                        QTest::keyClick(window,Qt::Key_Greater); phaseTime.restart(); ++phase;
                    } else if (phase==7 && !preview.busy() && phaseTime.elapsed()>300) {
                        if (preview.position()<=0) throw std::runtime_error("Frame-step shortcut failed.");
                        QTest::keyClick(window,Qt::Key_Space); phaseTime.restart(); ++phase;
                    } else if (phase==8 && !preview.busy() && phaseTime.elapsed()>600) {
                        if (!preview.playing()) throw std::runtime_error("Play shortcut failed.");
                        if (parser.isSet("sources-smoke")) window->resize(1120,790);
                        QTest::keyClick(window,Qt::Key_Space); phaseTime.restart(); ++phase;
                    } else if (phase==9 && !preview.busy() && phaseTime.elapsed()>100) {
                        if (preview.playing()) throw std::runtime_error("Pause shortcut failed.");
                        preview.open(QUrl::fromLocalFile(QFileInfo(files.front()).absoluteFilePath())); preview.cancelImport();
                        if (!preview.loaded()) throw std::runtime_error("Cancelled import discarded the source.");
                        preview.open(QUrl::fromLocalFile(folder+"/does-not-exist.mkv"));
                        if (!preview.loaded()) throw std::runtime_error("Failed import discarded the source.");
                        if (parser.isSet("sources-smoke")) {
                            if (files.size()!=3) throw std::runtime_error("Sources smoke requires three files.");
                            previous = preview.duration();
                            const auto second = QUrl::fromLocalFile(QFileInfo(files[1]).absoluteFilePath());
                            const auto third = QUrl::fromLocalFile(QDir(folder).absoluteFilePath("restore-fixture.mkv"));
                            const auto invalid = QUrl::fromLocalFile(QDir(folder).absoluteFilePath("invalid-media.mkv"));
                            if (!QFile::copy(files[2],third.toLocalFile()))
                                throw std::runtime_error("Cannot prepare the source restore fixture.");
                            save(invalid.toLocalFile(),"Invalid media for the Sources smoke.");
                            preview.importUrls({second,third});
                            if (preview.pendingSources().size()!=2 || !preview.pendingSources().front().toMap().value("active").toBool())
                                throw std::runtime_error("Missing pending sources.");
                            preview.cancelImport();
                            if (preview.importing() || !preview.pendingSources().isEmpty() || preview.clips().size()!=1)
                                throw std::runtime_error("Cancelling a batch did not preserve the timeline.");
                            auto* timeline = findVisual(window->contentItem(),"editTimeline");
                            if (!timeline) throw std::runtime_error("Timeline is missing.");
                            QMimeData mediaFiles;
                            mediaFiles.setUrls({second,invalid,third,second});
                            const auto point = timeline->mapToScene({timeline->width()/2,25}).toPoint();
                            QDragEnterEvent enter(point,Qt::CopyAction,&mediaFiles,Qt::LeftButton,Qt::NoModifier);
                            QCoreApplication::sendEvent(window,&enter);
                            QDropEvent drop(point,Qt::CopyAction,&mediaFiles,Qt::LeftButton,Qt::NoModifier);
                            QCoreApplication::sendEvent(window,&drop);
                            if (!drop.isAccepted()) throw std::runtime_error("Timeline did not accept the external file drop.");
                            window->grabWindow().save(folder+"/sources-pending.png");
                            phase = 60;
                        } else if (parser.isSet("crossfade-smoke") || parser.isSet("join-smoke")) {
                            if (files.size()!=2) throw std::runtime_error("Crossfade and join smoke require two files.");
                            previous = preview.duration();
                            preview.open(QUrl::fromLocalFile(QFileInfo(files[1]).absoluteFilePath()));
                            phase = 30;
                        } else if (parser.isSet("unlink-smoke")) {
                            auto* action = window->findChild<QObject*>("unlinkAudioAction");
                            if (!action || !action->property("enabled").toBool() ||
                                !QMetaObject::invokeMethod(action,"trigger",Q_ARG(QObject*,nullptr)))
                                throw std::runtime_error("The Edit menu Unlink audio action is unavailable.");
                            if (preview.lanesLinked() || action->property("enabled").toBool())
                                throw std::runtime_error("Unlink audio did not disable the action after separating the lanes.");
                            preview.seek(preview.duration()/2);
                            phase = 40;
                        } else if(parser.isSet("edit-smoke")) {
                            if(preview.duration()>30)throw std::runtime_error("Edit smoke requires a source at most 30 seconds long.");
                            previous=preview.duration();preview.seek(previous*.2);phase=10;
                        }else finishSmoke();
                    } else if (phase>=60 && phase<=67 && !preview.busy()) {
                        auto point = [&](const QString& name, double x = .35, double y = .5) {
                            auto* item = findVisual(window->contentItem(),name);
                            if (!item || !item->isVisible()) throw std::runtime_error("Missing source control: "+name.toStdString());
                            return item->mapToScene({item->width()*x,item->height()*y}).toPoint();
                        };
                        auto drag = [&](QPoint from,QPoint to) {
                            QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,from);
                            if (phase==60) {
                                QTest::mouseMove(window,point("sourceEntry0",.5,.75));
                                window->grabWindow().save(folder+"/sources-insertion.png");
                            }
                            QTest::mouseMove(window,to);
                            QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,to);
                        };
                        auto click = [&](const QString& name) { QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point(name)); };
                        const auto catalog = preview.importedSources();
                        if (phase==60) {
                            if (catalog.size()!=3 || catalog[1].toMap().value("name").toString()!=QFileInfo(files[1]).fileName() ||
                                preview.clips().size()!=1 || preview.duration()!=previous ||
                                !preview.status().contains("Import failed for invalid-media.mkv"))
                                throw std::runtime_error("File drop did not add the unique sources in order and report the unreadable file.");
                            window->grabWindow().save(folder+"/sources.png");
                            click("removeSource0");
                            if (preview.importedSources().size()!=3)
                                throw std::runtime_error("Removing a used source succeeded.");
                            drag(point("sourceEntry2"),point("sourceEntry0",.5,.25));
                            ++phase;
                        } else if (phase==61) {
                            if (catalog.front().toMap().value("index").toInt()!=2 || preview.duration()!=previous)
                                throw std::runtime_error("Source row drag did not reorder just the catalog.");
                            preview.unlinkAudio();
                            ++phase;
                        } else if (phase==62) {
                            if (preview.lanesLinked()) throw std::runtime_error("Sources smoke needs independent lanes.");
                            drag(point("sourceEntry1"),point("editTimeline",.92,.92));
                            ++phase;
                        } else if (phase==63) {
                            if (preview.clips().size()!=2 || preview.audioClips().size()!=2 ||
                                preview.activeLane()!=1 || preview.clips()[1].toMap().value("start").toDouble()>=previous)
                                throw std::runtime_error("Source drag did not place a partial overlap on both lanes.");
                            click("appendSource1");
                            ++phase;
                        } else if (phase==64) {
                            if (preview.clips().size()!=3 || preview.audioClips().size()!=3)
                                throw std::runtime_error("Append did not place a second instance on both lanes.");
                            preview.undo();
                            if (preview.clips().size()!=2 || preview.audioClips().size()!=2)
                                throw std::runtime_error("Placement did not undo in one step.");
                            ++phase;
                        } else if (phase==65) {
                            click("removeSource2");
                            ++phase;
                        } else if (phase==66) {
                            if (catalog.size()!=2) throw std::runtime_error("Unused source was not removed.");
                            const auto path = folder+"/restore-fixture.mkv";
                            if (!QFile::rename(path,path+".held")) throw std::runtime_error("Cannot move the restore fixture.");
                            preview.undo();
                            const bool rejected = preview.importedSources().size()==2 && preview.status().startsWith("Cannot restore");
                            if (!QFile::rename(path+".held",path)) throw std::runtime_error("Cannot replace the restore fixture.");
                            preview.undo();
                            if (!rejected || preview.importedSources().size()!=3)
                                throw std::runtime_error("Source removal Undo did not support a missing-file retry.");
                            preview.redo();
                            if (preview.importedSources().size()!=2 || preview.clips().size()!=2)
                                throw std::runtime_error("Redo did not remove just the source.");
                            window->resize(760,560);
                            ++phase;
                        } else {
                            window->grabWindow().save(folder+"/sources-compact.png");
                            finishSmoke();
                        }
                    } else if (phase==30&&!preview.busy()) {
                        if (preview.clips().size()!=1 || preview.importedSources().size()!=2)
                            throw std::runtime_error("Second import did not stay in the Sources library.");
                        preview.appendSource(1);
                        phase = 29;
                    } else if (phase==29&&!preview.busy()) {
                        if (preview.clips().size()!=2)
                            throw std::runtime_error("Placing the second source did not append a clip.");
                        auto* clip = findVisual(window->contentItem(),"clip_0_1");
                        auto* timeline = findVisual(window->contentItem(),"editTimeline");
                        if (!clip || !timeline) throw std::runtime_error("Second timeline clip is missing.");
                        const auto press = clip->mapToScene(QPointF(clip->width()/2,clip->height()/2)).toPoint();
                        const auto drag = press - QPoint(qRound(timeline->width()*.3*previous/preview.duration()),0);
                        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,press);
                        QTest::mouseMove(window,drag);
                        window->grabWindow().save(folder+"/crossfade-drag.png");
                        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,drag);
                        phase = 31;
                    } else if (phase==31&&!preview.busy()) {
                        const auto incoming = preview.clips()[1].toMap()["start"].toDouble();
                        if (incoming >= previous-.1 || incoming <= .1)
                            throw std::runtime_error("Clip drag did not create a partial overlap.");
                        if (parser.isSet("crossfade-smoke")) {
                            dragCrossfadeEdge(-1);
                            phase = 310;
                        } else {
                            preview.seek((incoming+previous)/2);
                            phase = 32;
                        }
                    } else if (phase==310&&!preview.busy()) {
                        if (preview.gaps().size()!=1)
                            throw std::runtime_error("Shortening the outgoing clip did not remove the crossfade.");
                        dragCrossfadeEdge(1);
                        phase = 311;
                    } else if (phase==311&&!preview.busy()) {
                        const auto outgoingEnd = preview.clips()[0].toMap()["end"].toDouble();
                        const auto incomingStart = preview.clips()[1].toMap()["start"].toDouble();
                        if (outgoingEnd <= incomingStart || !preview.gaps().isEmpty())
                            throw std::runtime_error("Extending the outgoing clip did not restore the crossfade.");
                        preview.seek((incomingStart+outgoingEnd)/2);
                        phase = 32;
                    } else if (phase==32&&!preview.busy()) {
                        window->grabWindow().save(folder+"/crossfade.png");
                        if (parser.isSet("join-smoke")) {
                            preview.appendSource(1);
                            phase = 36;
                        } else {
                            preview.exportTo(QUrl::fromLocalFile(folder+"/crossfade.mp4"));
                            phase = 33;
                        }
                    } else if (phase==33&&!preview.isExporting()) {
                        if (!QFileInfo::exists(folder+"/crossfade.mp4") || !preview.exportStatus().startsWith("Exported:"))
                            throw std::runtime_error("Crossfade export failed: "+preview.exportStatus().toStdString());
                        finishSmoke();
                    } else if (phase==36 && !preview.busy()) {
                        if (preview.clips().size()!=3)
                            throw std::runtime_error("Could not prepare three clips for the Join shortcut.");
                        preview.selectClip(0);
                        preview.selectClip(2,false,true);
                        QTest::keyClick(window,Qt::Key_J);
                        phase = 34;
                    } else if (phase==34 && !preview.busy()) {
                        if (preview.clips().size()!=1 || preview.selectionCount()!=1)
                            throw std::runtime_error("Join shortcut did not select a single joined clip.");
                        auto revealFadeControl = [](QQuickItem* control, const QPointF& point) {
                            auto* viewport = control->parentItem();
                            while (viewport && viewport->metaObject()->indexOfProperty("contentY") < 0)
                                viewport = viewport->parentItem();
                            if (!viewport) throw std::runtime_error("The Properties panel is not scrollable.");
                            const auto position = control->mapToItem(viewport, point);
                            if (!viewport->contains(position)) {
                                const auto origin = viewport->property("originY").toDouble();
                                const auto limit = std::max(origin, origin +
                                    viewport->property("contentHeight").toDouble() - viewport->height());
                                const auto offset = viewport->property("contentY").toDouble();
                                viewport->setProperty("contentY", std::clamp(
                                    offset + position.y() - viewport->height()/2, origin, limit));
                            }
                            if (!viewport->contains(control->mapToItem(viewport, point)))
                                throw std::runtime_error("A fade control is outside the Properties viewport.");
                            return control->mapToScene(point).toPoint();
                        };
                        auto editFade = [&](const QString& name, std::initializer_list<Qt::Key> keys) {
                            auto* field = findVisual(window->contentItem(),name);
                            if (!field || !field->isVisible()) throw std::runtime_error("Fade field is missing.");
                            const auto center = revealFadeControl(field, {field->width()/2,field->height()/2});
                            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center);
                            QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);
                            for (auto key : keys) QTest::keyClick(window,key);
                            QTest::keyClick(window,Qt::Key_Return);
                        };
                        editFade("videoFadeIn",{Qt::Key_6});
                        if (preview.selectedFades().value("audioIn").toDouble()!=0.)
                            throw std::runtime_error("A video fade changed the audio fade.");
                        editFade("audioFadeIn",{Qt::Key_2});
                        editFade("audioFadeOut",{Qt::Key_0,Qt::Key_Period,Qt::Key_0,Qt::Key_1});
                        auto* slider = findVisual(window->contentItem(),"videoFadeOutSlider");
                        if (!slider || !slider->isVisible()) throw std::runtime_error("Fade slider is missing.");
                        const auto press = revealFadeControl(slider, {slider->width()/4,slider->height()/2});
                        const auto drag = slider->mapToScene(QPointF(slider->width()*.65,slider->height()/2)).toPoint();
                        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,press);
                        QTest::mouseMove(window,drag);
                        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,drag);
                        phase = 35;
                    } else if (phase==35 && !preview.busy()) {
                        window->grabWindow().save(folder+"/joined-properties.png");
                        const auto fades = preview.selectedFades();
                        if (fades.value("videoIn").toDouble()!=6. || fades.value("audioIn").toDouble()!=2.)
                            throw std::runtime_error("The Properties panel did not apply independent fades.");
                        if (fades.value("audioOut").toDouble()!=.01)
                            throw std::runtime_error("The fade field did not accept 0.01 seconds.");
                        if (fades.value("videoOut").toDouble()<=0.)
                            throw std::runtime_error("The video fade slider did not commit independently.");
                        window->grabWindow().save(folder+"/joined.png");
                        finishSmoke();
                    } else if (phase==40 && !preview.busy()) {
                        auto* clip = findVisual(window->contentItem(),"clip_1_0");
                        if (!clip) throw std::runtime_error("The independent audio clip is missing.");
                        const auto point = clip->mapToScene(QPointF(clip->width()/2,clip->height()/2)).toPoint();
                        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point);
                        QTest::keyClick(window,Qt::Key_S);
                        phase = 41;
                    } else if (phase==41 && !preview.busy()) {
                        if (preview.clips().size()!=1 || preview.audioClips().size()!=2 ||
                            preview.selectedFades().value("video").toBool() ||
                            !preview.selectedFades().value("audio").toBool())
                            throw std::runtime_error("Split or Properties changed the wrong lane.");
                        window->grabWindow().save(folder+"/unlinked.png");
                        auto* clip = findVisual(window->contentItem(),"clip_1_0");
                        if (!clip) throw std::runtime_error("The first audio fragment is missing.");
                        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,
                            clip->mapToScene(QPointF(clip->width()/2,clip->height()/2)).toPoint());
                        QTest::keyClick(window,Qt::Key_Delete);
                        phase = 42;
                    } else if (phase==42 && !preview.busy()) {
                        auto* gap = findVisual(window->contentItem(),"gap_1_0");
                        if (!gap || !preview.gaps().isEmpty())
                            throw std::runtime_error("Delete left a gap on the wrong lane.");
                        QTest::mouseMove(window,gap->mapToScene(QPointF(gap->width()/2,gap->height()/2)).toPoint());
                        phaseTime.restart();
                        phase = 43;
                    } else if (phase==43 && phaseTime.elapsed()>150) {
                        auto* closeGap = findVisual(window->contentItem(),"gapRemove_1_0");
                        if (!closeGap || !closeGap->isVisible())
                            throw std::runtime_error("The audio gap control is unavailable.");
                        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,
                            closeGap->mapToScene(QPointF(closeGap->width()/2,closeGap->height()/2)).toPoint());
                        phase = 44;
                    } else if (phase==44 && !preview.busy()) {
                        if (preview.clips().size()!=1 || preview.audioClips().size()!=1 ||
                            preview.audioClips().first().toMap().value("start").toDouble()!=0. ||
                            !preview.gaps().isEmpty())
                            throw std::runtime_error("Audio gap closure changed the wrong interval.");
                        window->grabWindow().save(folder+"/audio-gap-closed.png");
                        for (int edit = 0; edit < 4; ++edit)
                            QTest::keyClick(window,Qt::Key_Z,Qt::ControlModifier);
                        if (!preview.lanesLinked() || preview.audioClips().size()!=1)
                            throw std::runtime_error("Undo did not restore linked clips.");
                        QTest::keyClick(window,Qt::Key_Y,Qt::ControlModifier);
                        if (preview.lanesLinked()) throw std::runtime_error("Redo did not restore unlinked mode.");
                        finishSmoke();
                    } else if(phase==10&&!preview.busy()) {
                        QTest::keyClick(window,Qt::Key_S);phase=11;
                    } else if(phase==11&&!preview.busy()) {
                        if(preview.clips().size()!=2)throw std::runtime_error("Split shortcut failed.");
                        preview.seek(previous*.5);phase=12;
                    } else if(phase==12&&!preview.busy()) {
                        QTest::keyClick(window,Qt::Key_S);phase=13;
                    } else if(phase==13&&!preview.busy()) {
                        if(preview.clips().size()!=3)throw std::runtime_error("Second split failed.");
                        auto* clip=findVisual(window->contentItem(),"clip_0_1");
                        if(!clip)throw std::runtime_error("Timeline clip not found.");
                        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,clip->mapToScene(QPointF(clip->width()/2,clip->height()/2)).toPoint());
                        QTest::keyClick(window,Qt::Key_Delete);phase=14;
                    } else if(phase==14&&!preview.busy()) {
                        if(preview.clips().size()!=2||preview.gaps().size()!=1)throw std::runtime_error("Delete did not leave a gap.");
                        window->grabWindow().save(folder+"/gap.png");
                        auto gap=preview.gaps().first().toMap();preview.seek((gap["start"].toDouble()+gap["end"].toDouble())/2);phase=15;
                    } else if(phase==15&&!preview.busy()) {
                        auto image=provider->requestImage({},nullptr,{});
                        if(image.pixelColor(image.width()/2,image.height()/2)!=QColor(Qt::black))throw std::runtime_error("Gap preview is not black.");
                        QTest::keyClick(window,Qt::Key_Z,Qt::ControlModifier);QTest::keyClick(window,Qt::Key_Y,Qt::ControlModifier);
                        auto* gap=findVisual(window->contentItem(),"gap_0");
                        if(!gap)throw std::runtime_error("Gap disappeared after Undo/Redo.");
                        QTest::mouseMove(window,gap->mapToScene(QPointF(gap->width()/2,gap->height()/2)).toPoint());
                        phaseTime.restart();phase=16;
                    } else if(phase==16&&!preview.busy()&&phaseTime.elapsed()>200) {
                        auto* button=findVisual(window->contentItem(),"gapRemove_0");
                        if(!button||!button->isVisible())throw std::runtime_error("Gap removal control is not reachable.");
                        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(QPointF(button->width()/2,button->height()/2)).toPoint());phase=17;
                    } else if(phase==17&&!preview.busy()) {
                        if(!preview.gaps().isEmpty()||preview.duration()>=previous)throw std::runtime_error("Gap removal failed.");
                        auto* handle = findVisual(window->contentItem(), "trim_right_0_0");
                        if (!handle) throw std::runtime_error("Timeline trim handle not found.");
                        const auto press = handle->mapToScene(QPointF(handle->width()/2, handle->height()/2)).toPoint();
                        const auto drag = press - QPoint(40, 0);
                        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, press);
                        QTest::mouseMove(window, drag);
                        if (!preview.gaps().isEmpty()) throw std::runtime_error("Trim committed before release.");
                        window->grabWindow().save(folder+"/trim-drag.png");
                        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, drag);
                        phase = 176;
                    } else if (phase==176&&!preview.busy()) {
                        if (preview.gaps().size()!=1) throw std::runtime_error("Trim drag did not leave a gap.");
                        window->grabWindow().save(folder+"/trimmed.png");
                        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
                        phase = 177;
                    } else if (phase==177&&!preview.busy()) {
                        if (!preview.gaps().isEmpty()) throw std::runtime_error("Undo did not restore the trimmed edge.");
                        QTest::keyClick(window, Qt::Key_Y, Qt::ControlModifier);
                        phase = 178;
                    } else if (phase==178&&!preview.busy()) {
                        if (preview.gaps().size()!=1) throw std::runtime_error("Redo did not restore the trim.");
                        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
                        window->grabWindow().save(folder+"/edited.png");
                        QTest::keyClick(window,Qt::Key_E,Qt::ControlModifier);phaseTime.restart();phase=171;
                    } else if(phase==171&&phaseTime.elapsed()>150) {
                        auto* scope=window->findChild<QObject*>("exportScopeAll");
                        if(!scope||!scope->property("checked").toBool())throw std::runtime_error("Export did not default to All.");
                        auto* normalize=window->findChild<QObject*>("normalizeAudioCheck");
                        auto* level=window->findChild<QObject*>("normalizationLevel");
                        if (!normalize || normalize->property("checked").toBool() ||
                            !level || level->property("enabled").toBool() || level->property("text").toString() != "-1")
                            throw std::runtime_error("Normalization defaults are incorrect.");
                        window->grabWindow().save(folder+"/export-options.png");
                        QTest::keyClick(window,Qt::Key_Escape);preview.selectClip(0);phaseTime.restart();phase=172;
                    } else if(phase==172&&phaseTime.elapsed()>150) {
                        if(preview.isExporting())throw std::runtime_error("Cancelled options started an export.");
                        QTest::keyClick(window,Qt::Key_E,Qt::ControlModifier);phaseTime.restart();phase=173;
                    } else if(phase==173&&phaseTime.elapsed()>150) {
                        auto* selected=qobject_cast<QQuickItem*>(window->findChild<QObject*>("exportScopeSelected"));
                        if(!selected||!selected->isEnabled())throw std::runtime_error("Selected export is unavailable with selected clips.");
                        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,selected->mapToScene(QPointF(selected->width()/2,selected->height()/2)).toPoint());
                        if(!selected->property("checked").toBool())throw std::runtime_error("Cannot choose Selected export.");
                        const auto sourceStem = QFileInfo(files.front()).completeBaseName();
                        if (preview.exportFileUrl(false).fileName() != sourceStem+"_exported.mp4" ||
                            preview.exportFileUrl(true).fileName() != sourceStem+"_clip-1.mp4")
                            throw std::runtime_error("Export filenames did not follow the chosen scope.");
                        if (preview.hasAudio()) {
                            auto* normalize = window->findChild<QQuickItem*>("normalizeAudioCheck");
                            auto* level = window->findChild<QObject*>("normalizationLevel");
                            auto* independent = window->findChild<QQuickItem*>("normalizeChannelsCheck");
                            auto* proceed = window->findChild<QQuickItem*>("continueExportButton");
                            auto* dialog = window->findChild<QObject*>("exportOptionsDialog");
                            if (!normalize || !level || !independent || !proceed || !dialog)
                                throw std::runtime_error("Normalization controls are missing.");
                            const auto click = [&](QQuickItem* item) {
                                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                                    item->mapToScene({item->width()/2, item->height()/2}).toPoint());
                            };
                            click(normalize);
                            click(independent);
                            window->grabWindow().save(folder+"/normalize-export.png");
                            level->setProperty("text", "-1,5");
                            click(proceed);
                            if (!level->property("enabled").toBool() || !independent->property("checked").toBool() ||
                                !dialog->property("visible").toBool() || dialog->property("error").toString().isEmpty())
                                throw std::runtime_error("Invalid normalization level was not rejected.");
                        }
                        QTest::keyClick(window,Qt::Key_Escape);phaseTime.restart();phase=174;
                    } else if(phase==174&&phaseTime.elapsed()>150) {
                        QTest::keyClick(window,Qt::Key_E,Qt::ControlModifier);phaseTime.restart();phase=175;
                    } else if(phase==175&&phaseTime.elapsed()>150) {
                        auto* scope=window->findChild<QObject*>("exportScopeAll");
                        if(!scope||!scope->property("checked").toBool())throw std::runtime_error("Export scope was not reset to All.");
                        auto* normalize=window->findChild<QObject*>("normalizeAudioCheck");
                        auto* independent=window->findChild<QObject*>("normalizeChannelsCheck");
                        auto* level=window->findChild<QObject*>("normalizationLevel");
                        if (!normalize || normalize->property("checked").toBool() ||
                            !independent || independent->property("checked").toBool() ||
                            !level || level->property("text").toString() != "-1")
                            throw std::runtime_error("Normalization options were not reset.");
                        QTest::keyClick(window,Qt::Key_Escape);
                        save(folder+"/edited.mp4", "Previous export");
                        preview.exportTo(QUrl::fromLocalFile(folder+"/edited.mp4"));
                        phaseTime.restart();phase=180;
                    } else if ((phase==180 || phase==182 || phase==184) && phaseTime.elapsed()>150) {
                        auto* overwrite = window->findChild<QObject*>("exportOverwriteDialog");
                        auto* confirm = findVisual(window->contentItem(), "confirmExportOverwrite");
                        if (!overwrite || !overwrite->property("visible").toBool() || !confirm ||
                            !confirm->isVisible() || preview.isExporting())
                            throw std::runtime_error("Replacing an existing export did not ask for confirmation.");
                        if (phase==180) {
                            window->grabWindow().save(folder+"/export-overwrite.png");
                            QTest::keyClick(window, Qt::Key_Escape);
                        } else {
                            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                                confirm->mapToScene({confirm->width()/2, confirm->height()/2}).toPoint());
                            if (!preview.isExporting())
                                throw std::runtime_error("Confirming the replacement did not start the export.");
                            if (phase==182) preview.cancelExport();
                        }
                        if (phase!=184) {
                            phaseTime.restart();
                            ++phase;
                            return;
                        }
                        auto* exportStatus = findVisual(window->contentItem(), "exportStatusText");
                        auto* exportProgress = findVisual(window->contentItem(), "exportProgressBar");
                        if (!preview.isExporting() || !exportStatus || !exportProgress ||
                            !exportStatus->isVisible() || !exportProgress->isVisible() ||
                            exportStatus->parentItem() != exportProgress->parentItem())
                            throw std::runtime_error("Export progress and its message did not appear together.");
                        window->grabWindow().save(folder+"/export-progress.png");
                        phase=18;
                    } else if ((phase==181 || phase==183) && !preview.isExporting() && phaseTime.elapsed()>150) {
                        QFile previousExport(folder+"/edited.mp4");
                        if (!previousExport.open(QIODevice::ReadOnly) || previousExport.readAll()!="Previous export")
                            throw std::runtime_error("Declining or cancelling the export changed the existing file.");
                        previousExport.close();
                        if (phase==183 && preview.exportStatus()!="Export cancelled.")
                            throw std::runtime_error("The replacement export did not report cancellation.");
                        preview.exportTo(QUrl::fromLocalFile(folder+"/edited.mp4"));
                        phaseTime.restart();
                        ++phase;
                    } else if(phase==18&&!preview.isExporting()) {
                        if(QFileInfo(folder+"/edited.mp4").size()<=QByteArray("Previous export").size()||
                           !preview.exportStatus().startsWith("Exported:"))
                            throw std::runtime_error("GUI export failed: "+preview.exportStatus().toStdString());
                        auto* editorStatus = findVisual(window->contentItem(), "statusText");
                        auto* exportStatus = findVisual(window->contentItem(), "exportStatusText");
                        auto* exportProgress = findVisual(window->contentItem(), "exportProgressBar");
                        if (!editorStatus || !exportStatus || !exportProgress || !exportStatus->isVisible() ||
                            exportProgress->isVisible() || editorStatus->property("text").toString() != preview.status() ||
                            exportStatus->property("text").toString() != preview.exportStatus() ||
                            exportStatus->mapToScene({0, 0}).x() <= editorStatus->mapToScene({0, 0}).x())
                            throw std::runtime_error("The export result did not replace the progress controls on the right.");
                        window->grabWindow().save(folder+"/export-status.png");
                        window->close();phaseTime.restart();phase=19;
                    } else if(phase==19&&phaseTime.elapsed()>200) {
                        auto* dialog=window->findChild<QObject*>("discardChangesDialog");
                        if(!dialog||!dialog->property("visible").toBool())throw std::runtime_error("Unsaved-close confirmation missing.");
                        window->grabWindow().save(folder+"/discard-confirmation.png");
                        QTest::keyClick(window,Qt::Key_Escape);phaseTime.restart();phase=20;
                    } else if(phase==20&&phaseTime.elapsed()>150) {
                        if(!window->isVisible())throw std::runtime_error("Cancel closed the edited window.");finishSmoke();
                    }
                } catch (const std::exception& error) {
                    save(parser.value("output")+"/report.json",QJsonDocument(QJsonObject{{"passed",false},{"error",error.what()}}).toJson());
                    smokeTimer.stop(); app.exit(1);
                }
            });
            smokeTimer.start(50);
        }
        return app.exec();
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
