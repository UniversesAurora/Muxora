#pragma once

#include "common/watched_files.hpp"
#include "file_copy.hpp"
#include "file_place.hpp"

#include <condition_variable>
#include <list>
#include <map>
#include <mutex>
#include <thread>

namespace muxora {

class RemoteEdits final : public QObject {
    Q_OBJECT

public:
    enum class State { Downloading, Watching, Viewing, Uploading, Conflict, Failed };
    struct Status {
        quint64 id;
        QString place;
        FilePath remote;
        QString localFile;
        State state = State::Downloading;
        QString text;
        bool readOnly = false;
    };

    explicit RemoteEdits(QString baseDirectory, QObject* parent = nullptr);
    ~RemoteEdits() override;

    // To edit it, or to look at a copy as the server has it now. The copies are
    // removed at the end, except for changes that did not get to the server.
    quint64 open(const std::shared_ptr<FilePlace>& place, FilePath file, bool readOnly = false);
    [[nodiscard]] QList<Status> list() const;
    [[nodiscard]] Status status(quint64 id) const;
    void overwrite(quint64 id);
    void reload(quint64 id);
    void retry(quint64 id);

signals:
    void ready(quint64 id, QString localFile);
    void changed(quint64 id);

private:
    enum class Job { Download, Upload, Overwrite, ReadBack };
    struct Edit;
    void start(Edit& edit, Job job);
    void watch();
    void run(const std::stop_token& stop);

    QString base_;
    WatchedFiles watcher_;
    quint64 lastId_ = 0;
    std::map<quint64, Edit> edits_;
    std::mutex mutex_;
    std::condition_variable_any pending_;
    std::list<Edit> jobs_;
    std::jthread worker_;
};

} // namespace muxora
