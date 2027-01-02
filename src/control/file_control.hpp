#pragma once

#include "files/file_masks.hpp"
#include "files/file_place.hpp"
#include "files/transfer_queue.hpp"

#include <window_system/window_manager.hpp>

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QThreadPool>
#include <QTimer>
#include <QVariantMap>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>

namespace window_system {
class QuickWorkspace;
class SettingsRegistry;
} // namespace window_system

namespace muxora {

struct ResolvedFilePlace {
    std::shared_ptr<FilePlace> place;
    FilePath current;
    window_system::PaneId pane;
};
using FilePlaceLookup = std::function<std::shared_ptr<FilePlace>(const QString& id)>;
enum class FilePlaceError { None, NoFilesInPane, UnknownPlace };

[[nodiscard]] ResolvedFilePlace resolveFilePlace(const QString& wanted,
                                                 window_system::PaneId matchedPane,
                                                 window_system::PaneId defaultPane,
                                                 const window_system::WindowManager& windows,
                                                 const window_system::QuickWorkspace& workspace,
                                                 const FilePlaceLookup& findPlace,
                                                 FilePlaceError* problem);

// What went wrong, for a program or a script to read.
[[nodiscard]] QString fileErrorText(const FileError& error);
[[nodiscard]] QVariantMap describeFileEntryVariant(const FileInfo& info);
[[nodiscard]] QJsonObject describeFileEntry(const FileInfo& info);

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

// What a transfer can do with a file that is there already, by the names in the settings.
struct WayWhenExists {
    WhenExists what;
    QString id;
    QString title;
};
[[nodiscard]] QList<WayWhenExists> waysWhenExists();
[[nodiscard]] std::optional<WhenExists> parseWhenExists(const QString& text);
[[nodiscard]] WhenExists defaultWhenExists(const window_system::SettingsRegistry& settings);
[[nodiscard]] QString defaultTransferMask(const window_system::SettingsRegistry& settings);
[[nodiscard]] QString transferLoginQuestion(const TransferQueue::Status& status,
                                            const std::function<QString(const QString& place)>& questionAbout);
[[nodiscard]] bool isTransferStopped(const TransferQueue& queue, quint64 id,
                                     const std::function<QString(const QString& place)>& questionAbout);
[[nodiscard]] QVariantMap describeTransferVariant(const TransferQueue::Status& status, const TransferQueue& queue,
                                                  const FilePlaceLookup& findPlace);

[[nodiscard]] std::optional<QList<FilePath>> resolveTransferSources(const FilePlace& place, FileSystem& files,
                                                                    const QStringList& from, const FilePath& current,
                                                                    const std::stop_token& stop, FileError* error);

// An existing folder, or for a single source also the name it gets there.
struct ResolvedTransferDestination {
    FilePath folder;
    QList<FilePath> as = {};
};
[[nodiscard]] std::optional<ResolvedTransferDestination> resolveTransferDestination(
    const FilePlace& place, FileSystem& files, const QString& to, const FilePath& current,
    qsizetype sourceCount, FileError* error);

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
