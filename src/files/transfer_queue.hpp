#pragma once

#include "common/retry_waits.hpp"
#include "file_copy.hpp"
#include "file_place.hpp"
#include "speed_limit.hpp"

#include <QJsonArray>
#include <QObject>
#include <QTimer>
#include <deque>
#include <list>
#include <thread>

namespace muxora {

// Everything that is copied between places, for all windows. A few threads
// take the files one by one, those of a folder as well.
class TransferQueue final : public QObject {
    Q_OBJECT

public:
    struct Request {
        std::shared_ptr<FilePlace> source;
        std::shared_ptr<FilePlace> target;
        QList<FilePath> from;
        FilePath to; // The folder they go into, under their own names,
        QList<FilePath> as; // or else what each of them becomes.
        WhenExists whenExists = WhenExists::Ask;
        bool keepTimes = true;
        bool deleteSource = false;
        QString mask;              // FileMasks syntax for folder contents; empty: all.
        QByteArrayList below;      // Where each of them is below the folder the paths in the mask start at, unless there.
        qint64 bytesPerSecond = 0; // Limit for this transfer; 0: none beyond the queue's.
    };
    enum class State { Waiting, Running, Paused, Asking, Retrying, Failed, Done };
    struct Status {
        quint64 id = 0;
        State state = State::Waiting;
        FilePath from; // The first one.
        int roots = 1;
        FilePath to;
        QString toText; // As its place writes it.
        QString source; // The source place.
        QString target; // That place.
        bool upload = false;
        bool deleteSource = false;
        FilePath current; // One of those under way.
        quint64 bytes = 0;
        quint64 allBytes = 0; // As far as it has looked,
        bool counting = true; // for as long as this is so.
        qint64 files = 0;
        qint64 allFiles = 0;
        qint64 skipped = 0;
        QStringList skippedLinks; // Relative names of skipped links to folders, capped.
        qint64 skippedLinkCount = 0;
        qint64 failed = 0;
        QString text; // What went wrong first.
        qint64 bytesPerSecond = 0;
    };
    struct Failure {
        QString file; // As its place writes it.
        QString text;
    };
    struct Question {
        quint64 id = 0;
        FilePath from;
        FilePath to;
        QString toText; // As its place writes it.
        FileInfo source;
        FileInfo target;
    };

    explicit TransferQueue(QObject* parent = nullptr);
    ~TransferQueue() override;

    void setThreads(int count);
    void setLimits(qint64 uploadPerSecond, qint64 downloadPerSecond); // Bytes; 0: none.
    // Whether to connect again for the n-th time in a row.
    void setRetries(std::function<bool(const FilePlace& place, int attempt)> retries);

    quint64 add(const Request& request);
    [[nodiscard]] QList<Status> list() const; // In the order they are done.
    [[nodiscard]] std::optional<Status> status(quint64 id) const;
    [[nodiscard]] QList<Failure> failures(quint64 id) const;

    void pause(quint64 id);
    void resume(quint64 id); // Also tries again what has failed.
    void cancel(quint64 id); // Also takes one that is over from the list.
    void moveTo(quint64 id, int position);
    void pauseAll(bool paused);
    [[nodiscard]] bool allPaused() const;
    void removeDone();

    // The one to ask the user next.
    [[nodiscard]] std::optional<Question> question() const;
    void answer(const Question& question, WhenExists what, bool forAll);

    // For the end of the program: what is under way stops where it can go on.
    void stop();
    // What is left to do. Those that are restored are paused.
    [[nodiscard]] QJsonArray save() const;
    void restore(const QJsonArray& saved, const std::function<std::shared_ptr<FilePlace>(const QString& id)>& find);

signals:
    void changed();         // The list; at most a few times a second.
    void questionChanged();
    void finished(quint64 id); // From another thread.

private:
    struct Task {
        enum class Kind { Root, Directory, File, CleanFolders };
        Kind kind = Kind::File;
        FileCopy copy; // Of a root it goes into the folder `to`,
        bool named = false; // or this is its whole name.
        quint64 size = 0; // Of a file, as counted.
        QString error;
        bool listed = false; // See FileCopy::Options; only until the first try.
        bool newDirectory = false;
        QByteArray relative; // Relative folder below the root, for masks.
        bool copied = false; // Only the original is still to be deleted.
        bool restoredCopied = false; // `copied` came from restore(); require strict verification before deleting.
        struct CopiedTarget {
            quint64 size = 0;
            std::optional<qint64> modified;
        };
        std::optional<CopiedTarget> copiedTarget;
        bool link = false; // Listed as a link inside a folder; directory links are skipped and reported.
    };
    struct Item;
    struct Work;
    class Worker;

    std::optional<Work> takeWork();
    void settle(Work& work, FileCopy::Result result, const FileError& error);
    void settleEnd(Item& item);
    void interrupt(Item& item);
    std::shared_ptr<Item> find(quint64 id) const;
    [[nodiscard]] State state(const Item& item) const;
    [[nodiscard]] Status status(const Item& item) const;
    void tell(); // From any thread.
    void refresh();

    mutable std::mutex mutex_; // For all that follows.
    std::condition_variable_any changed_;
    std::list<std::shared_ptr<Item>> items_;
    std::function<bool(const FilePlace&, int)> retries_ = [](const FilePlace&, int) { return false; };
    quint64 lastId_ = 0;
    int wanted_ = 0; // Threads.
    int running_ = 0;
    bool paused_ = false;
    quint64 changes_ = 0; // That may give the threads something to do.
    std::vector<std::weak_ptr<FileSystem>> open_;

    SpeedLimit upload_;
    SpeedLimit download_;
    std::atomic<bool> told_ = false;
    QTimer refresh_;
    std::optional<FilePath> asked_;
    std::vector<std::jthread> threads_;
};

} // namespace muxora
