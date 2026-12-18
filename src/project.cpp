#include "project.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace project {
namespace {
[[noreturn]] void invalid() { throw std::runtime_error("Invalid Splicelet project data."); }

QJsonArray array(const QJsonValue& value) {
    if (!value.isArray()) invalid();
    return value.toArray();
}
QJsonObject object(const QJsonValue& value) {
    if (!value.isObject()) invalid();
    return value.toObject();
}
QJsonArray pair(const QJsonValue& value) {
    auto values = array(value);
    if (values.size() != 2) invalid();
    return values;
}
qulonglong unsignedInteger(const QJsonValue& value) {
    bool ok = false;
    const auto number = value.toString().toULongLong(&ok);
    if (!ok || value.toString() != QString::number(number)) invalid();
    return number;
}
qlonglong signedInteger(const QJsonValue& value) {
    bool ok = false;
    const auto number = value.toString().toLongLong(&ok);
    if (!ok || value.toString() != QString::number(number)) invalid();
    return number;
}
QJsonArray encodeTime(edit::Time time) {
    return {QString::number(qlonglong(time.num)), QString::number(qlonglong(time.den))};
}
edit::Time decodeTime(const QJsonValue& value) {
    const auto values = pair(value);
    return {signedInteger(values[0]), signedInteger(values[1])};
}
QJsonArray encodeRange(edit::Range range) {
    return {QString::number(qulonglong(range.first)), QString::number(qulonglong(range.end))};
}
edit::Range decodeRange(const QJsonValue& value) {
    const auto values = pair(value);
    return {unsignedInteger(values[0]), unsignedInteger(values[1])};
}

template<typename T, typename Encode>
QJsonArray encodeList(const std::vector<T>& items, Encode encode) {
    QJsonArray result;
    for (const auto& item : items) result.append(encode(item));
    return result;
}
template<typename Decode>
auto decodeList(const QJsonValue& value, Decode decode) {
    const auto items = array(value);
    std::vector<decltype(decode(QJsonValue{}))> result;
    result.reserve(items.size());
    for (const auto& item : items) result.push_back(decode(item));
    return result;
}
QJsonObject encodeClip(const edit::Clip& clip) {
    QJsonObject item{{"id", QString::number(qulonglong(clip.id))}, {"start", encodeTime(clip.start)},
        {"source", QString::number(qulonglong(clip.source))}, {"range", encodeRange(clip.range)},
        {"leftReserve", encodeList(clip.leftReserve,encodeRange)},
        {"rightReserve", encodeList(clip.rightReserve,encodeRange)},
        {"fades", QJsonArray{encodeTime(clip.fades.video.in), encodeTime(clip.fades.video.out),
                            encodeTime(clip.fades.audio.in), encodeTime(clip.fades.audio.out)}},
        {"children", encodeList(clip.children,encodeClip)}};
    if (!clip.name.empty()) item["name"] = QString::fromStdString(clip.name);
    return item;
}
edit::Clip decodeClip(const QJsonValue& value) {
    const auto item = object(value);
    const auto fades = array(item["fades"]);
    if (fades.size() != 4) invalid();
    edit::Clip clip;
    clip.id = unsignedInteger(item["id"]);
    clip.start = decodeTime(item["start"]);
    clip.source = unsignedInteger(item["source"]);
    clip.range = decodeRange(item["range"]);
    clip.leftReserve = decodeList(item["leftReserve"],decodeRange);
    clip.rightReserve = decodeList(item["rightReserve"],decodeRange);
    clip.fades = {{decodeTime(fades[0]), decodeTime(fades[1])}, {decodeTime(fades[2]), decodeTime(fades[3])}};
    clip.children = decodeList(item["children"],decodeClip);
    if (item.contains("name")) {
        const auto name = item["name"].toString();
        if (!item["name"].isString() || !validClipName(name)) invalid();
        clip.name = name.toStdString();
    }
    return clip;
}
QJsonObject encodeSource(const Source& source) {
    const auto& index = source.index;
    QJsonObject item{{"video",index.video}, {"audio",index.audio}, {"width",index.width}, {"height",index.height},
        {"fps",index.fps}, {"videoDen",index.videoTimeBase.den}, {"audioRate",index.audioRate}};
    if (source.identity) {
        item["path"] = QString::fromStdString(index.path);
        item["size"] = QString::number(qulonglong(source.identity->size));
        item["modified"] = QString::number(qlonglong(source.identity->modified.time_since_epoch().count()));
    }
    return item;
}
Source decodeSource(const QJsonValue& value) {
    const auto item = object(value);
    Source source;
    auto& index = source.index;
    if (!item["video"].isBool() || !item["audio"].isBool()) invalid();
    index.video = item["video"].toBool();
    index.audio = item["audio"].toBool();
    index.width = item["width"].toInt();
    index.height = item["height"].toInt();
    index.fps = item["fps"].toDouble();
    index.videoTimeBase.den = item["videoDen"].toInt();
    index.audioRate = item["audioRate"].toInt(-1);
    if ((!index.video && !index.audio) || index.width <= 0 || index.height <= 0 ||
        !std::isfinite(index.fps) || index.fps <= 0 || index.videoTimeBase.den <= 0 ||
        index.audioRate < 0 || (index.audio && index.audioRate == 0)) invalid();
    if (item.contains("path")) {
        const auto path = item["path"].toString();
        if (!QFileInfo(path).isAbsolute() || path.contains(QChar::Null)) invalid();
        index.path = path.toStdString();
        using FileTime = std::filesystem::file_time_type;
        source.identity = SourceIdentity{unsignedInteger(item["size"]),
            FileTime(FileTime::duration(signedInteger(item["modified"])))};
    }
    return source;
}
}

bool validClipName(const QString& name) {
    if (!name.isValidUtf16() || name.size() > 240) return false;
    qsizetype characters = 0;
    for (const auto letter : name) {
        const auto code = letter.unicode();
        if (code < 32 || code == 127) return false;
        if (!letter.isLowSurrogate()) ++characters;
    }
    return characters <= 120;
}

std::optional<SourceIdentity> sourceIdentity(const QString& path) {
    const std::filesystem::path file(path.toStdWString());
    std::error_code error;
    const auto size = std::filesystem::file_size(file,error);
    if (error) return std::nullopt;
    const auto modified = std::filesystem::last_write_time(file,error);
    if (error) return std::nullopt;
    return SourceIdentity{size,modified};
}

Document read(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error(("Cannot read project: " + file.errorString()).toStdString());
    const auto json = QJsonDocument::fromJson(file.readAll());
    if (file.error() != QFileDevice::NoError)
        throw std::runtime_error(("Cannot read project: " + file.errorString()).toStdString());
    const auto root = json.object();
    if (root["format"] == "splicelet")
        throw std::runtime_error("This project uses an incompatible format from an earlier version of Splicelet.");
    if (root["format"] != "splicelet-cpp" || root["version"] != 1)
        throw std::runtime_error("This file is not a supported Splicelet project.");
    Document document;
    if (root.contains("waveformGain")) {
        document.waveformGain = root["waveformGain"].toDouble();
        if (!(document.waveformGain >= 1. && document.waveformGain <= 256.)) invalid();
    }
    if (root.contains("volume")) {
        document.volume = root["volume"].toDouble(-1.);
        if (!(document.volume >= 0. && document.volume <= 2.)) invalid();
    }
    document.sources = decodeList(root["sources"],decodeSource);
    document.sourceOrder = decodeList(root["sourceOrder"],[](const QJsonValue& item) {
        return size_t(unsignedInteger(item));
    });
    const auto timeline = object(root["timeline"]);
    auto& state = document.timeline;
    state.extent = decodeTime(timeline["extent"]);
    state.nextId = unsignedInteger(timeline["nextId"]);
    const auto lane = timeline["activeLane"];
    if (lane != "video" && lane != "audio") invalid();
    state.active = lane == "video" ? edit::Lane::Video : edit::Lane::Audio;
    state.clips = decodeList(timeline["video"],decodeClip);
    if (timeline.contains("markers")) state.markers = decodeList(timeline["markers"],[](const QJsonValue& value) {
        const auto item = object(value);
        const auto title = item["title"].toString();
        if (!item["position"].isDouble() || title.trimmed().isEmpty() || !validClipName(title)) invalid();
        return edit::Marker{size_t(unsignedInteger(item["source"])),item["position"].toDouble(),title.toStdString()};
    });
    if (timeline.contains("audio")) state.audioClips = decodeList(timeline["audio"],decodeClip);
    if (document.sources.empty()) invalid();
    return document;
}

void write(const QString& path, const Document& document) {
    const auto& state = document.timeline;
    QJsonObject timeline{{"extent",encodeTime(state.extent)}, {"nextId",QString::number(qulonglong(state.nextId))},
        {"activeLane",state.active == edit::Lane::Video ? "video" : "audio"}, {"video",encodeList(state.clips,encodeClip)}};
    if (state.audioClips) timeline["audio"] = encodeList(*state.audioClips,encodeClip);
    if (!state.markers.empty()) timeline["markers"] = encodeList(state.markers,[](const edit::Marker& marker) {
        return QJsonObject{{"source",QString::number(qulonglong(marker.source))},
            {"position",marker.position},{"title",QString::fromStdString(marker.title)}};
    });
    const QJsonObject root{{"format","splicelet-cpp"}, {"version",1}, {"timeline",timeline},
        {"waveformGain",document.waveformGain},
        {"volume",document.volume},
        {"sources",encodeList(document.sources,encodeSource)},
        {"sourceOrder",encodeList(document.sourceOrder,[](size_t id) { return QString::number(qulonglong(id)); })}};
    const auto bytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        throw std::runtime_error(("Cannot save project: " + file.errorString()).toStdString());
}
}
