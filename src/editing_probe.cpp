#include "editing_probe.h"
#include "exporting.h"
#include "listening_audio.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>

namespace {
void save(const QString& path,const QByteArray& data){QFile f(path);if(!f.open(QIODevice::WriteOnly|QIODevice::NewOnly)||f.write(data)!=data.size())throw std::runtime_error("Cannot write probe evidence.");}
QJsonArray ranges(const std::vector<edit::Range>& data){QJsonArray a;for(auto r:data)a.append(QJsonArray{double(r.first),double(r.end)});return a;}
QJsonArray clipState(const edit::Model& model,edit::Lane lane) {
    QJsonArray clips;
    for (const auto& c : model.state().forLane(lane))
        clips.append(QJsonObject{{"id",double(c.id)},{"start",c.start.seconds()},{"end",model.end(c).seconds()},
            {"source",double(c.source)},{"first",double(c.range.first)},{"last",double(c.range.end)},
            {"left",ranges(c.leftReserve)},{"right",ranges(c.rightReserve)}});
    return clips;
}
QJsonArray gapState(const edit::Model& model,edit::Lane lane) {
    QJsonArray gaps;
    for (auto [a,b] : model.gaps(lane)) gaps.append(QJsonArray{a.seconds(),b.seconds()});
    return gaps;
}
QJsonObject snapshot(const edit::Model& model) {
    QJsonArray selected;
    for (auto id : model.state().selected) selected.append(double(id));
    QJsonObject state{{"clips",clipState(model,edit::Lane::Video)},{"selected",selected},
        {"gaps",gapState(model,edit::Lane::Video)},{"duration",model.state().extent.seconds()},
        {"nextId",double(model.state().nextId)},{"canUndo",model.canUndo()},{"canRedo",model.canRedo()},{"dirty",model.dirty()}};
    if (!model.state().linked()) {
        state["audioClips"] = clipState(model,edit::Lane::Audio);
        state["audioGaps"] = gapState(model,edit::Lane::Audio);
        state["activeLane"] = model.state().active == edit::Lane::Audio ? "audio" : "video";
    }
    return state;
}
}
int editingSelfTest() {
    if(!(edit::Time(1,3)+edit::Time(1,6)==edit::Time(1,2)))return 10;
    if(!(edit::Time(INT64_MAX,2)<edit::Time(INT64_MAX,1)))return 11;
    bool rejected=false;try{auto impossible=edit::Time(INT64_MAX)*2;(void)impossible;}catch(const std::overflow_error&){rejected=true;}
    if (!rejected) return 12;

    media::Index source;
    source.video = true;
    source.videoTimeBase = {1,1};
    source.pts = {0,1,2,3,4,5};
    source.videoEndPts = 6;
    edit::Model model(source);
    model.rename(0,"Scene");
    if (!model.split(2) || model.singleSelection()->name != "Scene") return 13;
    model.select(0);
    model.select(0,true);
    // At the playhead with no selection, the occupied right side forces a left extension.
    if (!model.duplicate(1)) return 14;
    const auto& clips = model.state().clips;
    if (clips.size() != 3 || clips[0].start != edit::Time{} || clips[1].start != edit::Time(2) ||
        clips[2].start != edit::Time(4) || clips[0].range != clips[1].range ||
        clips[0].rightReserve != clips[1].rightReserve || clips[0].name != "Scene" ||
        model.state().extent != edit::Time(8)) return 15;
    if (!model.undo() || model.state().leadingShift != edit::Time{} || !model.redo() ||
        model.state().leadingShift != edit::Time(2) || !model.undo()) return 16;

    model.select(0);
    model.select(1,true);
    if (!model.join() || !model.setFades(edit::Lane::Video,1.,2.) || !model.duplicate(0)) return 17;
    const auto& joined = model.state().clips;
    if (joined[1].name != joined[0].name || joined[1].fades != joined[0].fades ||
        joined[1].children[0].id == joined[0].children[0].id ||
        joined[1].children[1].id == joined[0].children[1].id) return 18;

    edit::Model independent(source);
    if (!independent.unlink() || !independent.move(0,1.,edit::Lane::Audio)) return 19;
    independent.select(0,false,false,edit::Lane::Video);
    independent.select(0,true,false,edit::Lane::Audio);
    if (!independent.move(0,8.,edit::Lane::Video,true)) return 20;
    const auto& copied = independent.state();
    if (copied.clips.size() != 2 || copied.audioClips->size() != 2 || copied.selected.size() != 2 ||
        copied.clips.back().start != edit::Time(8) || copied.audioClips->back().start != edit::Time(9)) return 21;
    const auto before = copied;
    if (independent.move(1,0.,edit::Lane::Video,true) || independent.state().clips != before.clips ||
        independent.state().audioClips != before.audioClips || !independent.undo() ||
        independent.state().clips.size() != 1 || independent.state().audioClips->size() != 1) return 22;

    std::array<float, 4> raw{.5f, -.25f, -.75f, .125f};
    auto device = raw;
    listening::boost({reinterpret_cast<char*>(device.data()), sizeof(device)}, false, 2.);
    if (device != std::array<float, 4>{1.f, -.5f, -1.f, .25f}) return 23;
    std::array<int16_t, 4> integers{16384, -8192, -20000, 4000};
    auto integerBytes = std::span(reinterpret_cast<char*>(integers.data()), sizeof(integers));
    listening::Meter meter;
    meter.append(integerBytes.first(3), true);
    meter.append(integerBytes.subspan(3, 1), true);
    meter.update(0.);
    if (meter.levels()[0] != -60.) return 24;
    meter.update(1. / 48000.);
    if (std::abs(meter.levels()[0] - 20. * std::log10(.5)) > 1e-8 ||
        std::abs(meter.levels()[1] - 20. * std::log10(.25)) > 1e-8) return 25;
    listening::boost(integerBytes, true, 2.);
    if (integers != std::array<int16_t, 4>{32767, -16384, -32768, 8000}) return 26;
    meter.reset();
    meter.append({reinterpret_cast<const char*>(raw.data()), sizeof(raw)}, false);
    meter.update(.01);
    const auto peak = meter.peaks();
    meter.update(.4);
    if (meter.peaks() != peak || !(meter.levels()[0] < peak[0])) return 27;
    meter.update(.8);
    if (!(meter.peaks()[0] < peak[0])) return 28;
    meter.reset();
    if (meter.levels() != listening::Levels{-60., -60.} || meter.peaks() != meter.levels()) return 29;
    return 0;
}
int editingProbe(const QString& path,const QString& scriptPath,const QString& output) {
    if(output.isEmpty()||QFileInfo::exists(output)||!QDir().mkpath(output))throw std::runtime_error("Choose a new probe output directory.");
    QFile script(scriptPath);if(!script.open(QIODevice::ReadOnly))throw std::runtime_error("Cannot read edit probe script.");
    QJsonParseError parse;auto doc=QJsonDocument::fromJson(script.readAll(),&parse);
    if(parse.error!=QJsonParseError::NoError||!doc.isObject())throw std::runtime_error("Invalid edit probe script.");
    auto settings=doc.object();auto source=std::make_shared<media::Index>(media::inspect(path.toStdString(),[]{return false;}));
    montage::Sources sources{source};
    edit::Model model(*source);QJsonArray states;states.append(snapshot(model));
    for(auto value:settings["operations"].toArray()) {
        auto op=value.toObject();QString name=op["op"].toString();
        const auto lane = op["lane"].toString() == "audio" ? edit::Lane::Audio : edit::Lane::Video;
        if(name=="append") {
            auto added = std::make_shared<media::Index>(media::inspect(op["path"].toString().toStdString(),[]{return false;}));
            edit::Model prepared(*added);
            if (!model.place(model.addSource(prepared.takeGrid()),std::nullopt,model.state().active))
                throw std::runtime_error("Cannot append probe source.");
            sources.push_back(std::move(added));
        }
        else if (name == "unlink") model.unlink();
        else if (name == "join") model.join();
        else if (name == "fade") {
            const auto target = op["lane"].toString();
            if (target != "audio") model.setFades(edit::Lane::Video,op["in"].toDouble(),op["out"].toDouble());
            if (target != "video") model.setFades(edit::Lane::Audio,op["in"].toDouble(),op["out"].toDouble());
        }
        else if(name=="move")model.move(size_t(op["index"].toInt()),op["position"].toDouble(),lane);
        else if(name=="split")model.split(op["position"].toDouble());
        else if(name=="trim")model.trim(size_t(op["index"].toInt()),
            op["side"].toString()=="left"?edit::Edge::Left:edit::Edge::Right,op["position"].toDouble(),lane);
        else if(name=="select")model.select(size_t(op["index"].toInt()),op["toggle"].toBool(),op["extend"].toBool(),lane);
        else if(name=="delete")model.erase();else if(name=="gap")model.removeGap(size_t(op["index"].toInt()),lane);
        else if(name=="undo")model.undo();else if(name=="redo")model.redo();
        else throw std::runtime_error("Unknown edit probe operation: " + name.toStdString());
        states.append(snapshot(model));
    }
    QJsonArray frames,exports,navigation;
    for(double position:{0.,model.state().extent.seconds()*.2,model.state().extent.seconds()*.4,model.state().extent.seconds()*.8,model.state().extent.seconds()})
        navigation.append(QJsonObject{{"position",position},{"previous",model.step(position,-1)},{"next",model.step(position,1)}});
    if(settings["render"].toBool(true)&&model.state().extent.seconds()>0) {
        if(model.state().extent.seconds()>30)throw std::runtime_error("Rendering probes are limited to 30 seconds.");
        const auto parts = model.parts();
        const auto duration = model.state().extent.seconds();
        const auto cancel = []{return false;};
        const auto publishVideo = [&](media::Frame&& f) {
            const QByteArrayView bytes(reinterpret_cast<const char*>(f.rgb.data()),qsizetype(f.rgb.size()));
            auto hash=QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex();
            QJsonObject frame{{"position",f.position},{"sha256",QString::fromLatin1(hash)}};
            if (settings["samplePixels"].toBool()) {
                const auto center = (size_t(f.height/2)*f.width + f.width/2)*3;
                frame["pixel"] = QJsonArray{f.rgb.at(center),f.rgb.at(center+1),f.rgb.at(center+2)};
            }
            frames.append(frame);
            return true;
        };
        if (sources.size() > 1 || montage::composed(parts,edit::Lane::Video)) montage::compositeVideo(sources,montage::canvas(sources),parts,duration,0,true,cancel,publishVideo);
        else montage::video(*source,parts,duration,0,true,cancel,publishVideo);
        QFile pcm(output+"/audio.f32");if(!pcm.open(QIODevice::WriteOnly|QIODevice::NewOnly))throw std::runtime_error("Cannot write probe PCM.");
        const auto publishAudio = [&](std::vector<float>&& samples) {
            auto size=qint64(samples.size()*4);if(pcm.write(reinterpret_cast<const char*>(samples.data()),size)!=size)throw std::runtime_error("PCM probe write failed.");return true;
        };
        const auto audio = model.parts(edit::Lane::Audio);
        if (sources.size() > 1 || montage::composed(audio,edit::Lane::Audio))
            montage::compositeAudio(sources,audio,duration,0,duration,cancel,publishAudio);
        else montage::audio(*source,audio,duration,0,duration,cancel,publishAudio);
    }
    for(auto value:settings["exports"].toArray()) {
        auto options=value.toObject();double start=0,end=model.state().extent.seconds();
        if(options["selected"].toBool()) {auto window=model.selectionWindow();if(!window)throw std::runtime_error("No selected interval.");start=window->first;end=window->second;}
        if(options.contains("start"))start=options["start"].toDouble();if(options.contains("end"))end=options["end"].toDouble();
        exporting::Spec spec{source,model.parts(),model.state().extent.seconds(),start,end,sources};
        if (!model.state().linked()) spec.audioParts = model.parts(edit::Lane::Audio);
        if (options["normalize"].toBool())
            spec.normalization = exporting::Normalization{options["level"].toDouble(-1.),options["independent"].toBool()};
        QString name=QFileInfo(options["name"].toString("export.mp4")).fileName(),dest=output+"/"+name;
        if(options["destination"].isString())dest=options["destination"].toString();
        std::atomic<bool> cancel{false};std::mutex lock;bool raced=false,snapshotEdited=false;
        const auto executable = exporting::ffmpegExecutable();
        auto result=exporting::render(spec,dest,executable,cancel,lock,[&](double progress,const QString&) {
            if(options.contains("cancelAt")&&progress>=options["cancelAt"].toDouble())cancel=true;
            if(options["race"].toBool()&&progress>=.1&&!raced){save(dest,"racing destination");raced=true;}
            if(options["snapshotEdit"].toBool()&&progress>=.1&&!snapshotEdited){model.select(0);model.erase();snapshotEdited=true;}
        });
        auto args=spec.parts.empty()||sources.size()>1||montage::composed(spec.parts,edit::Lane::Video)?QStringList{}:exporting::command(spec,executable,"audio.f32le","render.mp4");
        exports.append(QJsonObject{{"name",name},{"state",result.state},{"message",result.message},{"snapshotEdited",snapshotEdited},{"command",QJsonArray::fromStringList(args)}});
    }
    save(output+"/report.json",QJsonDocument(QJsonObject{{"states",states},{"frames",frames},{"exports",exports},{"navigation",navigation}}).toJson());
    return 0;
}
