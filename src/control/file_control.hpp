#pragma once

#include "files/file_masks.hpp"
#include "files/file_place.hpp"

#include <QHash>
#include <QObject>
#include <QRegularExpression>
#include <QThreadPool>
#include <QTimer>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>

namespace muxora {

struct DirectorySlice {
    FilePath folder;
    QList<FileInfo> entries;
    qsizetype total = 0;
};
[[nodiscard]] std::optional<DirectorySlice> listDirectory(const FilePlace& place, FileSystem& files, const QString& path,
                                                          const FilePath& current, const std::optional<FileMasks>& masks,
                                                          qsizetype from, qsizetype limit, const std::stop_token& stop,
                                                          FileError* error);

struct FileSlice {
    FilePath file;
    quint64 fileSize = 0;
    bool binary = false;
    bool fromEnd = false;
    QString mimeType;
    QString text;
    qint64 firstLine = 1;
    qint64 lastLine = 0;
    qint64 column = 0;
    std::optional<qint64> nextLine;
    std::optional<qint64> lineLength;
    std::optional<qint64> nextColumn;
    std::optional<qint64> cutLine; // One so long that only its beginning was looked at.
    bool damaged = false;          // Not all of it is UTF-8.
};
[[nodiscard]] std::optional<FileSlice> readFileLines(const FilePlace& place, FileSystem& files, const QString& path,
                                                     const FilePath& current, qint64 fromLine, qint64 maxLines,
                                                     qint64 column, qsizetype maxChars, const std::stop_token& stop,
                                                     FileError* error);

struct FileLine {
    qint64 line = 1;
    QString text;
    qint64 column = 0;
    std::optional<qint64> lineLength;
    std::optional<qint64> nextColumn;
};

struct FileMatch {
    FileLine match;
    QList<FileLine> before;
    QList<FileLine> after;
};

struct FileMatches {
    FilePath file;
    quint64 fileSize = 0;
    bool binary = false;
    bool fromEnd = false;
    bool timedOut = false;
    QString mimeType;
    QList<FileMatch> matches;
    std::optional<qint64> nextLine;
    std::optional<qint64> cutLine; // The first so long that only its beginning was looked at.
};

struct FileSearch {
    QRegularExpression pattern;
    qint64 fromLine = 1;
    int before = 0;
    int after = 0;
    qsizetype most = 50;
    qsizetype maxChars = 20'000;
    std::chrono::milliseconds timeLimit{50'000};
};
[[nodiscard]] std::optional<FileMatches> findFileLines(const FilePlace& place, FileSystem& files, const QString& path,
                                                       const FilePath& current, const FileSearch& search,
                                                       const std::stop_token& stop, FileError* error);

bool writeBytes(FileSystem& target, const FilePath& to, QByteArrayView bytes, bool overwrite,
                const std::stop_token& stop, FileError* error);
bool replaceInTextFile(FileSystem& files, const FilePath& path, const QString& oldText, const QString& newText,
                       const std::stop_token& stop, FileError* error);
[[nodiscard]] std::optional<FilePath> moveEntry(const FilePlace& place, FileSystem& files, const FilePath& from,
                                                const QString& to, const FilePath& current, FileError* error);

enum class DeleteOutcome : quint8 { Failed, Trashed, RemovedPermanently };
[[nodiscard]] DeleteOutcome deleteEntry(const FilePlace& place, FileSystem& files, const FilePath& path,
                                        const std::stop_token& stop, FileError* error);

// Runs blocking file calls off the GUI thread. When the user has to log in to
// a server on the screen first, answers at once without stopping the login, and
// keeps the connection for the next call.
class FileRunner final : public QObject {
    Q_OBJECT

public:
    // `question`: what the user is asked now about this place; empty when nothing.
    explicit FileRunner(std::function<QString(const QString& place)> question, QObject* parent = nullptr);
    ~FileRunner() override;

    void clear(); // Without waiting: what runs may need this thread to end.

    template <typename T>
    void run(QObject& owner, std::shared_ptr<FilePlace> place,
             std::function<std::optional<T>(FileSystem& files, const std::stop_token& stop, FileError* error)> work,
             std::function<void(std::optional<T> value, const QString& asksUser, const FileError& error)> done)
    {
        const auto value = std::make_shared<std::optional<T>>();
        submit(owner, std::move(place),
               [value, work = std::move(work)](FileSystem& files, const std::stop_token& stop, FileError* error) { *value = work(files, stop, error); },
               [value, done = std::move(done)](const QString& asksUser, const FileError& error) { done(std::move(*value), asksUser, error); });
    }

signals:
    void placeAsks(const QString& place); // For others to emit, when there is a question now.
    void stopping();

private:
    struct Place {
        std::shared_ptr<FilePlace> place;
        std::shared_ptr<FileSystem> files;
    };

    void submit(QObject& owner, std::shared_ptr<FilePlace> place,
                std::function<void(FileSystem& files, const std::stop_token& stop, FileError* error)> work,
                std::function<void(const QString& asksUser, const FileError& error)> done);
    void armIdle();

    std::function<QString(const QString& place)> question_;
    std::unique_ptr<QThreadPool> pool_;
    QTimer* idle_ = nullptr;
    QHash<QString, Place> places_;
    int running_ = 0;
    quint64 generation_ = 0;
};

} // namespace muxora
