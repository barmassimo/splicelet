#include "exporting.h"
#include "transition_video.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <numeric>
#include <windows.h>

namespace exporting {
QString ffmpegExecutable() {
    const auto bundled = QDir(QCoreApplication::applicationDirPath()).filePath("ffmpeg.exe");
    if (QFileInfo(bundled).isFile())
        return bundled;
    return qEnvironmentVariable("SPLICELET_FFMPEG");
}

namespace {
QString number(double value,int decimals=12) {return QString::number(value,'f',decimals);}
void error(const QString& text) {throw std::runtime_error(text.toStdString());}
QString sixDecimals(double value) {
    // Fixed decimal formatting rounds like the reference and accommodates finite dBFS inputs.
    char buffer[320];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed, 6);
    if (result.ec != std::errc{}) error("Could not format the normalization gain.");
    return QString::fromLatin1(buffer, result.ptr - buffer);
}
QString normalizationFilter(const Normalization& settings, const std::array<double,2>& peaks) {
    const auto target = std::min(settings.level, -.0001);
    const auto gain = [&](double peak) {
        return sixDecimals(peak == 0. ? 0. : target - sixDecimals(20. * std::log10(peak)).toDouble());
    };
    if (!settings.independent)
        return QString("volume=%1dB:precision=double").arg(gain(std::max(peaks[0], peaks[1])));
    return QString("aformat=sample_fmts=dbl,channelsplit=channel_layout=stereo[nl][nr];"
                   "[nl]volume=%1dB:precision=double[nlg];"
                   "[nr]volume=%2dB:precision=double[nrg];"
                   "[nlg][nrg]join=inputs=2:channel_layout=stereo:map=0.0-FL|1.0-FR")
        .arg(gain(peaks[0]), gain(peaks[1]));
}
void mapAudio(QStringList& args, bool present, int input, const QString& filter) {
    if (!present) {
        args << "-an";
        return;
    }
    args << "-map" << QString("%1:a:0").arg(input) << "-c:a" << "aac" << "-b:a" << "320k";
    if (!filter.isEmpty()) args << "-af" << filter;
}
std::vector<edit::Part> visible(const Spec& spec) {
    std::vector<edit::Part> result;
    for(const auto& p:spec.parts)if(p.end.seconds()>spec.start+1e-6&&p.start.seconds()<spec.end-1e-6)result.push_back(p);
    return result;
}
QString graph(const Spec& spec,const std::vector<edit::Part>& parts) {
    auto& s=*spec.source;QStringList chains,labels;double cursor=spec.start;
    auto black=[&](double start,double end) {
        QString label=QString("g%1").arg(labels.size());
        chains<<QString("color=c=black:s=%1x%2:r=%3:d=%4,settb=AVTB,setpts=PTS+%5/TB[%6]")
            .arg(s.width).arg(s.height).arg(number(s.fps)).arg(number(end-start)).arg(number(start)).arg(label);
        labels<<"["+label+"]";
    };
    double tb=double(s.videoTimeBase.num)/s.videoTimeBase.den;
    for(size_t i=0;i<parts.size();++i) {
        const auto& p=parts[i];double start=p.start.seconds(),end=p.end.seconds();
        if(start>cursor+1e-6)black(cursor,std::min(start,spec.end));
        if(!s.video) {black(std::max(start,spec.start),std::min(end,spec.end));cursor=end;continue;}
        int64_t last=static_cast<int64_t>(std::nearbyint((p.sourceEnd.seconds()+s.origin)/tb));
        double target=(p.sourceStart.seconds()+s.origin+std::max(0.,spec.start-start))/tb;
        auto it=std::upper_bound(s.pts.begin(),s.pts.end(),target);
        auto frame=std::max(p.range.first,it==s.pts.begin()?size_t(0):size_t(it-s.pts.begin()-1));
        int64_t first=s.pts[std::min(p.range.end-1,frame)];
        double limit=(p.sourceStart.seconds()+s.origin+spec.end-start)/tb;
        last=std::min(last,static_cast<int64_t>(std::ceil(limit-1e-6)));
        double sw=s.width*double(s.aspect.num)/s.aspect.den,sh=s.height;
        if(s.rotation==90||s.rotation==270)std::swap(sw,sh);
        double scale=std::min(s.width/sw,s.height/sh);
        int w=std::max(1,int(std::nearbyint(sw*scale))),h=std::max(1,int(std::nearbyint(sh*scale)));
        QString rotation=s.rotation==90?",transpose=clock":s.rotation==270?",transpose=cclock":s.rotation==180?",hflip,vflip":"";
        QString fit=rotation+QString(",scale=%1:%2:flags=bilinear,setsar=1,pad=%3:%4:%5:%6:black")
            .arg(w).arg(h).arg(s.width).arg(s.height).arg((s.width-w)/2).arg((s.height-h)/2);
        QString label=QString("p%1").arg(i);
        chains<<QString("[%1:v:0]trim=start_pts=%2:end_pts=%3,settb=AVTB,setpts='max(PTS-%4/TB+%5/TB,%6/TB)'%7[%8]")
            .arg(i).arg(first).arg(last).arg(number(p.sourceStart.seconds()+s.origin)).arg(number(start)).arg(number(spec.start)).arg(fit).arg(label);
        labels<<"["+label+"]";cursor=end;
    }
    if(cursor<spec.end-1e-6)black(cursor,spec.end);
    if(labels.isEmpty())error("The export window is empty.");
    QString result=chains.join(';')+";"+labels.join("");
    result+=labels.size()==1?"null":QString("interleave=nb_inputs=%1:duration=longest").arg(labels.size());
    return result+QString(",trim=start=%1:end=%2,setpts=PTS-%1/TB").arg(number(spec.start)).arg(number(spec.end));
}
bool composite(const Spec& spec, edit::Lane lane) {
    return spec.sources.size() > 1 || montage::composed(spec.partsFor(lane),lane);
}
bool hasAudio(const Spec& spec) {
    if (spec.audioParts)
        return std::ranges::any_of(spec.sources,[](const auto& source) { return source->audio; });
    return spec.sources.size() > 1 ? std::ranges::any_of(spec.parts,[&](const auto& part) {
        return spec.sources.at(part.source)->audio;
    }) : spec.source->audio;
}
bool hasProcessedVideo(const Spec& spec) {
    const auto intervals = montage::intervals(spec.parts,spec.duration);
    return std::ranges::any_of(intervals,[&](const auto& span) {
        return span.processed && span.end.seconds() > spec.start + 1e-9
            && span.start.seconds() < spec.end - 1e-9;
    });
}
void addInput(QStringList& args,const media::Index& source,const edit::Part* part,double start) {
    args << "-threads" << "1" << "-noautorotate";
    if (part && source.video) {
        const double tb = double(source.videoTimeBase.num)/source.videoTimeBase.den;
        const double target = (part->sourceStart.seconds()+source.origin+std::max(0.,start-part->start.seconds()))/tb;
        auto it = std::upper_bound(source.pts.begin(),source.pts.end(),target);
        const auto index = std::clamp(it == source.pts.begin() ? size_t(0) : size_t(it-source.pts.begin()-1),
                                      part->range.first,part->range.end-1);
        const double first = source.pts[index]*tb - source.containerOrigin;
        const double last = part->sourceEnd.seconds()+source.origin-source.containerOrigin;
        if (first >= 0.) {
            const auto seek = int64_t(std::floor(first));
            args << "-ss" << QString::number(seek) << "-t"
                 << QString::number(std::max<int64_t>(1,int64_t(std::ceil(last))+1-seek));
        }
    }
    args << "-i" << QString::fromStdString(source.path);
}
QStringList compositeCommand(const Spec& spec,const QString& executable,const QString& pcm,
                             const QString& rendered,const QString& transitions,const QString& audioFilter) {
    QStringList args{executable,"-hide_banner","-v","error","-nostats","-n","-copyts"};
    const auto output = montage::canvas(spec.sources);
    const auto spans = montage::intervals(spec.parts,spec.duration);
    std::vector<int> inputs(spec.parts.size(),-1);
    int inputCount = 0;
    for (size_t i = 0; i < spec.parts.size(); ++i) {
        const auto& part = spec.parts[i];
        if (part.end.seconds() <= spec.start+1e-9 || part.start.seconds() >= spec.end-1e-9) continue;
        inputs[i] = inputCount++;
        addInput(args,*spec.sources.at(part.source),&part,spec.start);
    }
    if (inputCount == 0) {
        addInput(args,*spec.source,nullptr,spec.start);
        ++inputCount;
    }
    QStringList chains,labels;
    for (const auto& span : spans) {
        const double start = std::max(spec.start,span.start.seconds());
        const double end = std::min(spec.end,span.end.seconds());
        if (end <= start+1e-9 || span.processed) continue;
        const auto label = QString("r%1").arg(labels.size());
        QString chain;
        if (!span.count || !spec.sources.at(spec.parts[span.parts[0]].source)->video) {
            chain = QString("color=c=black:s=%1x%2:r=%3:d=%4,settb=AVTB,setpts=PTS+%5/TB")
                .arg(output.width).arg(output.height).arg(number(output.fps)).arg(number(end-start)).arg(number(start));
        } else {
            const auto index = span.parts[0];
            const auto& part = spec.parts[index];
            const auto& source = *spec.sources.at(part.source);
            const double tb = double(source.videoTimeBase.num)/source.videoTimeBase.den;
            const double offset = part.sourceStart.seconds()+source.origin;
            const double target = (offset+start-part.start.seconds())/tb;
            const auto after = std::upper_bound(source.pts.begin(),source.pts.end(),target+1e-9);
            const auto frame = std::clamp(after == source.pts.begin() ? size_t(0) : size_t(after-source.pts.begin()-1),
                                          part.range.first,part.range.end-1);
            const int64_t last = std::min(int64_t(std::nearbyint((part.sourceEnd.seconds()+source.origin)/tb)),
                int64_t(std::ceil((offset+end-part.start.seconds())/tb-1e-6)));
            const auto [w,h,x,y] = montage::fit(source,output);
            const QString rotation = source.rotation==90?",transpose=clock":source.rotation==270?",transpose=cclock":
                                     source.rotation==180?",hflip,vflip":"";
            chain = QString("[%1:v:0]trim=start_pts=%2:end_pts=%3,settb=AVTB,setpts='max(PTS-%4/TB+%5/TB,%6/TB)'%7")
                .arg(inputs[index]).arg(source.pts[frame]).arg(last).arg(number(offset))
                .arg(number(part.start.seconds())).arg(number(start)).arg(rotation);
            chain += QString(",scale=%1:%2:flags=bilinear,setsar=1,pad=%3:%4:%5:%6:black")
                .arg(w).arg(h).arg(output.width).arg(output.height).arg(x).arg(y);
        }
        chains << chain + ",setsar=1/1[" + label + "]";
        labels << "[" + label + "]";
    }
    if (!transitions.isEmpty()) {
        args << "-threads" << "1" << "-i" << transitions;
        chains << QString("[%1:v:0]settb=AVTB,setsar=1/1,format=yuv420p[mix]").arg(inputCount++);
        labels << "[mix]";
    }
    if (labels.isEmpty()) error("The export window is empty.");
    const bool audio = hasAudio(spec);
    if (audio) args << "-f" << "f32le" << "-ar" << "48000" << "-ac" << "2" << "-i" << pcm;
    auto filter = chains.join(';')+";"+labels.join("");
    filter += labels.size()==1 ? "null" : QString("interleave=nb_inputs=%1:duration=longest").arg(labels.size());
    filter += QString(",trim=start=%1:end=%2,setpts=PTS-%1/TB[v]").arg(number(spec.start)).arg(number(spec.end));
    args << "-filter_complex" << filter << "-map" << "[v]";
    mapAudio(args, audio, inputCount, audioFilter);
    int64_t denominator = 1;
    auto addBase = [&](int64_t base) {
        const int64_t factor = base/std::gcd(denominator,base);
        if (factor > INT_MAX/denominator) return false;
        denominator *= factor;
        return true;
    };
    for (const auto& source : spec.sources) {
        if (!addBase(source->video ? source->videoTimeBase.den : source->audioRate)) {
            denominator = 1000000;
            break;
        }
    }
    args << "-c:v" << "libx264" << "-preset" << "veryfast" << "-crf" << "18" << "-pix_fmt" << "yuv420p" << "-threads" << "4"
         << "-fps_mode" << "vfr" << "-enc_time_base:v" << QString("1:%1").arg(denominator)
         << "-t" << number(spec.end-spec.start,9) << "-movflags" << "+faststart" << "-stats_period" << "0.2"
         << "-progress" << "pipe:1" << rendered;
    return args;
}
void cleanup(const QString& path,const QString& parent) {
    QFileInfo info(path);DWORD attributes=GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()));
    if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT)||info.isSymLink()||
       !info.fileName().startsWith(".video-export-")||
       QFileInfo(info.canonicalFilePath()).dir().canonicalPath().compare(parent,Qt::CaseInsensitive)!=0)
        error("Unexpected temporary path: cleanup stopped.");
    if(!QDir(path).removeRecursively())error("Could not remove the validated export temporary directory.");
}
}
Destination inspectDestination(const Spec& spec,const QString& destination) {
    const QFileInfo dest(destination);
    const auto parent = dest.dir().canonicalPath();
    if (parent.isEmpty()) error("The destination folder does not exist.");
    if (dest.suffix().compare("mp4",Qt::CaseInsensitive) != 0)
        error("Choose a file name with the .mp4 extension.");
    Destination result{QDir(parent).filePath(dest.fileName()), std::nullopt};
    const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(result.path.utf16()), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION info{};
        const bool read = GetFileInformationByHandle(handle, &info);
        CloseHandle(handle);
        if (!read) error("Could not inspect the export destination.");
        if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            error("Choose a regular file as the export destination.");
        const auto combine = [](DWORD high, DWORD low) { return (quint64(high) << 32) | low; };
        result.existing = Destination::ExistingFile{info.dwVolumeSerialNumber,
            combine(info.nFileIndexHigh, info.nFileIndexLow), combine(info.nFileSizeHigh, info.nFileSizeLow),
            combine(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime)};
    } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
        error("Could not inspect the export destination.");
    }

    const std::filesystem::path target(result.path.toStdWString());
    const auto checkSource = [&](const media::Index& source) {
        const QFileInfo original(QString::fromStdString(source.path));
        if (!original.isFile()) error("The original source is unavailable.");
        std::error_code failure;
        if (result.path.compare(original.canonicalFilePath(), Qt::CaseInsensitive) == 0 ||
            (result.existing && std::filesystem::equivalent(target, original.filesystemAbsoluteFilePath(), failure)))
            error("The original file cannot be used as the destination.");
        if (failure) error("Could not check the destination against the original source.");
    };
    checkSource(*spec.source);
    if (spec.activeSources) {
        for (const size_t id : *spec.activeSources) checkSource(*spec.sources.at(id));
    } else {
        for (const auto& source : spec.sources) checkSource(*source);
    }
    return result;
}
QStringList command(const Spec& spec,const QString& executable,const QString& pcm,const QString& rendered,
    const QString& transitions,const QString& audioFilter) {
    if (composite(spec,edit::Lane::Video)) return compositeCommand(spec,executable,pcm,rendered,transitions,audioFilter);
    const auto& s=*spec.source;auto parts=visible(spec);int count=std::max(1,int(parts.size()));
    QStringList args{executable,"-hide_banner","-v","error","-nostats","-n","-copyts"};
    double tb=double(s.videoTimeBase.num)/s.videoTimeBase.den;
    for(int i=0;i<count;++i) {
        args<<"-threads"<<"1"<<"-noautorotate";
        if(i<int(parts.size())&&s.video) {
            auto& p=parts[size_t(i)];double first=p.sourceStart.seconds()+s.origin+std::max(0.,spec.start-p.start.seconds());
            auto it=std::upper_bound(s.pts.begin(),s.pts.end(),first/tb);
            auto frame=std::clamp(it==s.pts.begin()?size_t(0):size_t(it-s.pts.begin()-1),p.range.first,p.range.end-1);
            first=s.pts[frame]*tb;double last=p.sourceEnd.seconds()+s.origin;
            if(first>=s.containerOrigin) {
                auto seek=static_cast<int64_t>(std::floor(first-s.containerOrigin));
                args<<"-ss"<<QString::number(seek)<<"-t"<<QString::number(std::max<int64_t>(1,static_cast<int64_t>(std::ceil(last-s.containerOrigin))+1-seek));
            }
        }
        args<<"-i"<<QString::fromStdString(s.path);
    }
    const bool audio = hasAudio(spec);
    if(audio)args<<"-f"<<"f32le"<<"-ar"<<"48000"<<"-ac"<<"2"<<"-i"<<pcm;
    args<<"-filter_complex"<<graph(spec,parts)+"[v]"<<"-map"<<"[v]";
    mapAudio(args, audio, count, audioFilter);
    args<<"-c:v"<<"libx264"<<"-preset"<<"veryfast"<<"-crf"<<"18"<<"-pix_fmt"<<"yuv420p"<<"-threads"<<"4"
        <<"-fps_mode"<<"vfr"<<"-enc_time_base:v"<<QString("1:%1").arg(s.video?s.videoTimeBase.den:s.audioRate)
        <<"-t"<<number(spec.end-spec.start,9)<<"-movflags"<<"+faststart"<<"-stats_period"<<"0.2"<<"-progress"<<"pipe:1"<<rendered;
    return args;
}
Result render(const Spec& spec,const QString& destination,const QString& executable,std::atomic<bool>& cancelled,
    std::mutex& finalizeLock,const Progress& progress,const std::optional<Destination>& approvedOverwrite) {
    QString directory,parent;Result result;
    try {
        if(!spec.source||(spec.parts.empty()&&spec.partsFor(edit::Lane::Audio).empty())||spec.end<=spec.start)error("Add a clip to the timeline before exporting.");
        if (spec.normalization && (!std::isfinite(spec.normalization->level) || spec.normalization->level > 0.))
            error("Normalization level must be a finite number less than or equal to 0 dBFS.");
        if(!QFileInfo(executable).isFile())error("FFmpeg is unavailable. Start the application with its launcher.");
        const auto target = inspectDestination(spec, destination);
        if (approvedOverwrite) {
            if (target != *approvedOverwrite || !target.existing)
                error("The export destination changed. Choose the destination again.");
        } else if (target.existing) {
            error("The destination already exists. Choose a new name.");
        }
        const auto& dest = target.path;
        parent=QFileInfo(dest).dir().canonicalPath();
        QTemporaryDir temp(QDir(parent).filePath(".video-export-XXXXXX"));temp.setAutoRemove(false);
        if(!temp.isValid())error("Could not create the export temporary directory.");
        directory=temp.path();QString pcm=directory+"/audio.f32le",rendered=directory+"/render.mp4";
        QString transitions;
        QString audioFilter;
        if (composite(spec,edit::Lane::Video) && hasProcessedVideo(spec)) {
            transitions = directory + "/video-effects.nut";
            if (progress) progress(0.,"Preparing transitions...");
            writeTransitions(spec,transitions,[&]{return cancelled.load();});
        }
        if(!cancelled && hasAudio(spec)) {
            QFile file(pcm);
            if(!file.open(QIODevice::WriteOnly|QIODevice::NewOnly))error("Cannot create temporary PCM.");
            int64_t total=std::max<int64_t>(1,int64_t(std::nearbyint(spec.end*48000))-int64_t(std::nearbyint(spec.start*48000))),written=0;
            std::array<double,2> peaks{};
            auto stale = [&]{return cancelled.load();};
            auto write = [&](std::vector<float>&& samples) {
                if (spec.normalization) {
                    for (size_t sample = 0; sample < samples.size(); ++sample) {
                        const double value = samples[sample];
                        if (!std::isfinite(value)) error("Audio contains non-finite samples.");
                        auto& peak = peaks[sample % 2];
                        peak = std::max(peak, std::abs(value));
                    }
                }
                auto bytes=qint64(samples.size()*sizeof(float));
                if(file.write(reinterpret_cast<const char*>(samples.data()),bytes)!=bytes)error("Cannot write temporary PCM.");
                written+=int64_t(samples.size()/2);
                if(progress)progress(std::min(.1,.1*double(written)/total),"Preparing audio...");
                return !cancelled.load();
            };
            if (composite(spec,edit::Lane::Audio))
                montage::compositeAudio(spec.sources,spec.partsFor(edit::Lane::Audio),spec.duration,spec.start,spec.end,stale,write);
            else
                montage::audio(*spec.source,spec.partsFor(edit::Lane::Audio),spec.duration,spec.start,spec.end,stale,write);
            if(!file.flush())error("Cannot flush temporary PCM.");
            if (!cancelled && spec.normalization) audioFilter = normalizationFilter(*spec.normalization, peaks);
        }
        if(!cancelled) {
            auto args=command(spec,executable,pcm,rendered,transitions,audioFilter);args.removeFirst();QProcess process;
            process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments){arguments->flags|=CREATE_NO_WINDOW;});
            process.setStandardErrorFile(directory+"/ffmpeg.log");process.start(executable,args);
            if(!process.waitForStarted(5000))error("Could not start FFmpeg: "+process.errorString());
            if(progress)progress(.1,"Exporting MP4...");
            QElapsedTimer cancelTime;QByteArray pending;
            while(process.state()!=QProcess::NotRunning) {
                if(cancelled) {
                    if(!cancelTime.isValid()) {cancelTime.start();process.write("q\n");}
                    else if(cancelTime.elapsed()>4000)process.kill();
                    else if(cancelTime.elapsed()>2000)process.terminate();
                }
                process.waitForReadyRead(25);pending+=process.readAllStandardOutput();
                while(pending.contains('\n')) {
                    auto end=pending.indexOf('\n');auto line=pending.left(end).trimmed();pending.remove(0,end+1);
                    if(line.startsWith("out_time_us=")&&progress) {
                        bool ok=false;double value=line.mid(12).toDouble(&ok);
                        if(ok)progress(std::min(.99,.1+.89*std::max(0.,value/1e6/(spec.end-spec.start))),"Exporting MP4...");
                    }
                }
            }
            if(!cancelled&&(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0)) {
                QFile log(directory+"/ffmpeg.log");if(!log.open(QIODevice::ReadOnly))error("FFmpeg failed and its log could not be read.");error(QString::fromUtf8(log.readAll().right(4000)));
            }
            std::lock_guard lock(finalizeLock);
            if(!cancelled) {
                if (approvedOverwrite && inspectDestination(spec, dest) != target)
                    error("The export destination changed during rendering. Choose the destination again.");
                const DWORD flags = approvedOverwrite ? MOVEFILE_REPLACE_EXISTING : 0;
                if (!MoveFileExW(reinterpret_cast<LPCWSTR>(rendered.utf16()),
                                 reinterpret_cast<LPCWSTR>(dest.utf16()), flags))
                    error(approvedOverwrite ? "Could not replace the export destination."
                        : "Could not publish the export. The destination may have been created during rendering.");
                result={"success","Exported: "+dest};if(progress)progress(1.,"Completed");
            }
        }
        if(cancelled && result.state.isEmpty())result={"cancelled","Export cancelled."};
    } catch(const std::exception& e) {result={"error",QString::fromUtf8(e.what())};}
    if(!directory.isEmpty())try{cleanup(directory,parent);}catch(const std::exception& e){result={"error",QString::fromUtf8(e.what())};}
    return result;
}
}
