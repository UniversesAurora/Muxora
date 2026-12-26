#pragma once

#include "common/background_jobs.hpp"
#include "completion/command_history.hpp"
#include "completion/command_specs.hpp"
#include "completion/fuzzy_match.hpp"
#include "completion/shell_history.hpp"
#include "files/file_system.hpp"

#include <terminal_core/terminal.hpp>

#include <QDateTime>
#include <QFlags>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>

namespace muxora {

// Merges recorded history, remote shell history, what commands are known to
// take and directory entries for terminal sessions without depending on UI types or libssh. Nothing is read
// from disk or requested over the network until a session records a command or
// asks for completions; per-host caches drop with the last session of that
// host, and all in-memory data drops once no sessions remain.
class CommandCompletion final : public QObject {
    Q_OBJECT

public:
    using SessionId = quint64;
    using Clock = CommandHistory::Clock;

    static constexpr int maximumDirectoryEntries = 500;
    static constexpr int directoryCacheSeconds = 30;

    enum class Source : quint8 {
        History = 1 << 0,
        RemoteHistory = 1 << 1,
        Paths = 1 << 2,
        Specs = 1 << 3,
    };
    Q_DECLARE_FLAGS(Sources, Source)

    enum class PathStyle : quint8 {
        Unix,
        Windows,
    };

    struct DirectoryEntry {
        QString name;
        bool isDirectory = false;
        bool executable = true;

        friend bool operator==(const DirectoryEntry&, const DirectoryEntry&) = default;
    };

    struct DirectoryResult {
        QList<DirectoryEntry> entries;
        QString notice;
    };

    struct RemoteHistoryResult {
        QList<ShellHistoryEntry> entries;
        QString notice;
    };

    using ListDirectory = std::function<void(const QString& directory,
                                             const QString& workingDirectory,
                                             const std::stop_token& stop,
                                             std::function<void(DirectoryResult)> done)>;
    using FetchRemoteHistory = std::function<void(const std::stop_token& stop,
                                                  std::function<void(RemoteHistoryResult)> done)>;

    struct Session {
        // Empty for connections whose commands are neither recorded nor completed (Telnet, serial).
        std::function<QString()> host;
        PathStyle pathStyle = PathStyle::Unix;
        // Maps a shell path (for example "/etc/ssh" in WSL) to a path for `files`.
        std::function<QString(const QString&)> toLocalPath;
        std::shared_ptr<FileSystem> files;
        ListDirectory listDirectory;
        FetchRemoteHistory fetchRemoteHistory;
    };

    struct Request {
        std::optional<terminal_core::CommandLine> commandLine;
        QString directory;
        Sources sources{Source::History, Source::RemoteHistory, Source::Paths, Source::Specs};
        bool manual = false;
        bool broadcasting = false;
        int limit = 0; // <= 0 returns all matching candidates.
    };

    struct Candidate {
        enum class Kind : quint8 {
            History,
            Directory,
            File,
            Subcommand,
            Option,
            Value,
        };

        Kind kind = Kind::History;
        QString text;
        QString insertText;
        QString detail;
        qsizetype replaceOffset = 0;
        qsizetype replaceLength = 0;
        QList<FuzzyRange> matchRanges;

        friend bool operator==(const Candidate&, const Candidate&) = default;
    };

    struct Result {
        QList<Candidate> candidates;
        QString notice;
        bool pending = false;

        friend bool operator==(const Result&, const Result&) = default;
    };

    [[nodiscard]] static DirectoryResult listFileSystem(
        FileSystem& files,
        const QString& directory,
        const QString& workingDirectory,
        PathStyle style = PathStyle::Unix,
        const std::function<QString(const QString&)>& toLocalPath = {},
        const std::stop_token& stop = {},
        FileError* error = nullptr);

    explicit CommandCompletion(QString historyDirectory,
                               int historyLimit = CommandHistory::defaultMaximumEntries,
                               Clock clock = [] { return QDateTime::currentDateTimeUtc(); },
                               QObject* parent = nullptr);
    ~CommandCompletion() override;

    SessionId addSession(Session session, QObject* lifetime = nullptr);
    void removeSession(SessionId id);

    bool record(SessionId id, const QString& command, const QString& directory = {},
                int exitCode = 0, const QDateTime& at = {});
    [[nodiscard]] Result complete(SessionId id, const Request& request);

    void clearHistory();
    void clearHostHistory(const QString& host);
    void release();

    [[nodiscard]] QString historyProblem(const QString& host) const;

signals:
    // A late source (remote shell history or directory listing) arrived for this session.
    void updated(muxora::CommandCompletion::SessionId session);

private:
    struct StoredRemoteEntry : ShellHistoryEntry {
        QString folded;
    };

    struct CachedDirectory {
        QList<DirectoryEntry> entries;
        QDateTime fetchedAt;
    };

    struct HostCache {
        std::stop_source stop; // What was asked for before must not get into a new one.
        bool remoteHistoryFetched = false;
        bool remoteHistoryLoading = false;
        std::vector<StoredRemoteEntry> remoteHistory;
        QSet<SessionId> waitingForRemoteHistory;
        QHash<QString, CachedDirectory> directories;
        QHash<QString, QSet<SessionId>> loadingDirectories;
        QString notice;
    };

    struct SessionState {
        Session config;
        QString lastKnownHost;
        QString previousCommand;
    };

    CommandHistory& ensureHistory();
    [[nodiscard]] QString resolveHost(SessionState& state);
    void releaseHostIfUnused(const QString& host);
    void requestRemoteHistory(SessionId id, const QString& host, HostCache& cache, const Session& config);
    void applyRemoteHistory(const QString& host, RemoteHistoryResult&& result, bool emitSignal);
    void requestDirectory(SessionId id, const QString& host, HostCache& cache, const Session& config,
                          const QString& cacheKey, const QString& directory, const QString& workingDirectory);
    void applyDirectory(const QString& host, const QString& cacheKey,
                        DirectoryResult&& result, bool emitSignal);
    // From any thread, and also when the host or all of this is gone.
    static void deliver(const QPointer<CommandCompletion>& self, const std::stop_token& stop,
                        std::function<void(CommandCompletion& self, bool emitSignal)> apply);
    void notifySessions(const QSet<SessionId>& sessions);

    const QString historyDirectory_;
    const int historyLimit_ = CommandHistory::defaultMaximumEntries;
    Clock clock_;
    SessionId nextSessionId_ = 1;
    bool inComplete_ = false;
    QHash<SessionId, SessionState> sessions_;
    QHash<QString, HostCache> hostCaches_;
    std::unique_ptr<CommandHistory> history_;
    CommandSpecs specs_;
    BackgroundJobs directoryJobs_;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(CommandCompletion::Sources)

} // namespace muxora
