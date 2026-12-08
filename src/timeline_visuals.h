#pragma once
#include "montage.h"
#include "project.h"
#include <QObject>
#include <QVariantList>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

class TimelineVisuals final : public QObject {
    Q_OBJECT
public:
    explicit TimelineVisuals(QString directory);
    ~TimelineVisuals() override;
    void sync(const montage::Sources& sources, const std::vector<std::optional<project::SourceIdentity>>& identities,
              const std::vector<size_t>& visible);
    void close();
    QVariantList waveform(const std::vector<edit::Part>& parts, double start, double end, int columns) const;
    QVariantList thumbnails(const std::vector<edit::Part>& parts, double clipStart, double tileDuration,
                            qint64 firstTile, int columns) const;
Q_SIGNALS:
    void changed();
private:
    struct Data;
    struct Entry;
    void run(std::stop_token stop);
    const Data* data(size_t source) const;
    const QString directory_;
    std::vector<std::shared_ptr<Entry>> entries_;
    std::mutex mutex_;
    std::condition_variable_any condition_;
    std::deque<std::pair<size_t,std::shared_ptr<Entry>>> pending_;
    std::jthread worker_;
};
