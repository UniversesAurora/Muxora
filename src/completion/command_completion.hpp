#pragma once

#include "common/background_jobs.hpp"
#include "completion/command_history.hpp"
#include "completion/command_specs.hpp"
#include "completion/fuzzy_match.hpp"
#include "completion/shell_history.hpp"
#include "files/file_system.hpp"

#include <terminal_core/terminal.hpp>

#include <QByteArrayView>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QFlags>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>

namespace muxora {

// Merges recorded history, remote shell history, what commands are known to
// take and directory entries for terminal sessions without depending on UI types
// or libssh. All file reads, JSON parsing, disk writes, directory listings and
// dynamic commands run off the calling thread; per-host caches drop with the
// last session of that host, and all in-memory data drops once no sessions remain.
class CommandCompletion final : public QObject {
    Q_OBJECT

public:
    using SessionId = quint64;
    using Clock = CommandHistory::Clock;

    static constexpr int maximumDirectoryEntries = 500;
    static constexpr int maximumCommandValues = 500;
    static constexpr int directoryCacheSeconds = 30;
    static constexpr int commandCacheSeconds = 15;
    static constexpr auto defaultCommandTimeout = std::chrono::seconds(5);

    enum class Source : quint8 {
        History = 1 << 0,
        RemoteHistory = 1 << 1,
        Paths = 1 << 2,
        Specs = 1 << 3,
        Lua = 1 << 4,
        Snippets = 1 << 5,
    };
    Q_DECLARE_FLAGS(Sources, Source)

    struct DirectoryEntry {
        QString name;
        bool isDirectory = false;
        bool executable = true;

        friend bool operator==(const DirectoryEntry&, const DirectoryEntry&) = default;
    };

    struct DirectoryResult {
        QList<DirectoryEntry> entries;
        QString notice;
        bool ok = true;
    };

    struct RemoteHistoryResult {
        QList<ShellHistoryEntry> entries;
        QString notice;
    };

    struct CommandResult {
        QStringList lines;
        QString notice;
        bool ok = true;
    };

    struct Acceptance {
        qsizetype backspaces = 0;
        QString text;

        friend bool operator==(const Acceptance&, const Acceptance&) = default;
    };

    using ListDirectory = std::function<void(const QString& directory,
                                             const QString& workingDirectory,
                                             const std::stop_token& stop,
                                             std::function<void(DirectoryResult)> done)>;
    using FetchRemoteHistory = std::function<void(const std::stop_token& stop,
                                                  std::function<void(RemoteHistoryResult)> done)>;
    using RunCommand = std::function<void(const QStringList& command,
                                          const QString& workingDirectory,
                                          const std::stop_token& stop,
                                          std::function<void(CommandResult)> done)>;

    struct Session {
        // Empty for connections whose commands are neither recorded nor completed (Telnet, serial, CMD).
        std::function<QString()> host;
        // Opaque pane identifier passed to external (Lua) completion providers.
        QString paneId;
        // Maps a shell path (for example "/etc/ssh" in WSL) to a path for `files`.
        // Must be thread-safe and capture only immutable value copies.
        std::function<QString(const QString&)> toLocalPath;
        std::shared_ptr<FileSystem> files;
        ListDirectory listDirectory;
        FetchRemoteHistory fetchRemoteHistory;
        RunCommand runCommand;
    };

    // Saved by the user; may have several lines.
    struct Snippet {
        QString name;
        QString text;
    };

    struct Request {
        std::optional<terminal_core::CommandLine> commandLine;
        QString textAfterCursor;
        QString directory;
        Sources sources{Source::History, Source::RemoteHistory, Source::Paths, Source::Specs, Source::Lua, Source::Snippets};
        QList<Snippet> snippets;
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
            Snippet, // `text` is its name, `insertText` what it says.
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

    struct ExternalCandidate {
        Candidate::Kind kind = Candidate::Kind::Value;
        QString text;
        QString insertText; // Empty defaults to `text`.
        QString detail;
        std::optional<qsizetype> replaceStart; // 0-based offset in ExternalRequest::line (<= cursor).

        friend bool operator==(const ExternalCandidate&, const ExternalCandidate&) = default;
    };

    struct ExternalRequest {
        QString paneId;
        QString line;
        qsizetype cursor = 0;
        QString directory;
        QString host;

        friend bool operator==(const ExternalRequest&, const ExternalRequest&) = default;
    };

    // Returns true when an asynchronous query started (or delivered synchronously);
    // false when no external provider matches the request. `deliver` may be called
    // incrementally with done=false as individual providers finish, and once with
    // done=true when all matching providers have finished or timed out.
    using QueryExternal = std::function<bool(const ExternalRequest& request,
                                             const std::stop_token& stop,
                                             std::function<void(QList<ExternalCandidate>, bool done)> deliver)>;

    struct Result {
        QList<Candidate> candidates;
        QString notice;
        bool pending = false;

        friend bool operator==(const Result&, const Result&) = default;
    };

    // Audited direct-argv read-only commands allowed from bundled specs.
    [[nodiscard]] static const QList<QStringList>& allowedDynamicCommands();
    [[nodiscard]] static bool isAllowedDynamicCommand(const QStringList& command);
    // Offset immediately after a leading shell prompt (`$ `, `# `, `% `, or non-redirection `> `), or 0 when absent.
    [[nodiscard]] static qsizetype manualPromptEnd(QStringView line) noexcept;
    // Parses UTF-8 newline-delimited command output, dropping empty, control-char and duplicate lines.
    [[nodiscard]] static QStringList parseCommandOutputLines(QByteArrayView bytes,
                                                             int maximumLines = maximumCommandValues);

    [[nodiscard]] static DirectoryResult listFileSystem(
        FileSystem& files,
        const QString& directory,
        const QString& workingDirectory,
        const std::function<QString(const QString&)>& toLocalPath = {},
        const std::stop_token& stop = {},
        FileError* error = nullptr);
    [[nodiscard]] static CommandResult runLocalCommand(
        const QStringList& command,
        const QString& workingDirectory = {},
        const std::stop_token& stop = {},
        QDeadlineTimer deadline = QDeadlineTimer(defaultCommandTimeout),
        const QProcessEnvironment& environment = {});
    [[nodiscard]] static Acceptance computeAcceptance(QStringView lineText, const Candidate& candidate);

    // Deletes history files on a background thread without instantiating CommandCompletion.
    static void clearHistoryFilesAsync(const QString& directory, const QString& host,
                                       std::function<void(QString error)> done);

    explicit CommandCompletion(QString historyDirectory,
                               int historyLimit = CommandHistory::defaultMaximumEntries,
                               Clock clock = [] { return QDateTime::currentDateTimeUtc(); },
                               QObject* parent = nullptr);
    ~CommandCompletion() override;

    SessionId addSession(Session session, QObject* lifetime = nullptr);
    void removeSession(SessionId id);
    // Cancels in-flight directory, dynamic-command and external queries that no other session awaits.
    void cancelPending(SessionId id);
    // Sets or clears the optional external (Lua) completion query hook; empty incurs zero overhead.
    void setExternalQuery(QueryExternal query);

    bool record(SessionId id, const QString& command, const QString& directory = {},
                int exitCode = 0, const QDateTime& at = {});
    [[nodiscard]] Result complete(SessionId id, const Request& request);

    void clearHistory(std::function<void(QString error)> done = {});
    void clearHostHistory(const QString& host, std::function<void(QString error)> done = {});
    void release();

    [[nodiscard]] QString historyProblem(const QString& host) const;

signals:
    // A late source (history, spec, remote shell history, directory listing or dynamic values) arrived.
    void updated(muxora::CommandCompletion::SessionId session);

private:
    struct PersistQueue;

    struct StoredRemoteEntry : ShellHistoryEntry {
        QString folded;
    };

    struct CachedDirectory {
        QList<DirectoryEntry> entries;
        QDateTime fetchedAt;
    };

    struct CachedValues {
        QStringList values;
        QDateTime fetchedAt;
    };

    struct InFlightQuery {
        std::shared_ptr<std::stop_source> stop;
        QSet<SessionId> waiters;
    };

    struct HostCache {
        std::stop_source stop; // Cancelled when the host's last session leaves.
        bool remoteHistoryFetched = false;
        bool remoteHistoryLoading = false;
        bool remoteDegraded = false;
        std::vector<StoredRemoteEntry> remoteHistory;
        QSet<SessionId> waitingForRemoteHistory;
        QHash<QString, CachedDirectory> directories;
        QHash<QString, InFlightQuery> loadingDirectories;
        QHash<QString, CachedValues> commandValues;
        QHash<QString, InFlightQuery> loadingCommands;
        QString notice;
    };

    struct ExternalCache {
        ExternalRequest request;
        QList<ExternalCandidate> candidates;
    };

    struct SessionState {
        Session config;
        QString lastKnownHost;
        QString previousCommand;
        std::optional<ExternalCache> externalCache;
        std::optional<ExternalRequest> externalPending;
        std::shared_ptr<std::stop_source> externalStop;
    };

    CommandHistory& ensureHistory();
    void flushPendingRecords();
    [[nodiscard]] QString resolveHost(SessionState& state);
    void releaseHostIfUnused(const QString& host);
    void requestHostHistory(SessionId id, const QString& host);
    void applyHostHistory(const QString& host, quint64 generation, const CommandHistory::LoadedHost& loaded);
    void requestSpec(SessionId id, const QString& command);
    void applySpec(const QString& command, CommandSpecs::LoadedSpec spec);
    void requestRemoteHistory(SessionId id, const QString& host, HostCache& cache, const Session& config);
    void applyRemoteHistory(const QString& host, RemoteHistoryResult&& result, bool emitSignal);
    void requestDirectory(SessionId id, const QString& host, HostCache& cache, const Session& config,
                          const QString& cacheKey, const QString& directory, const QString& workingDirectory);
    void applyDirectory(const QString& host, const QString& cacheKey,
                        DirectoryResult&& result, bool emitSignal);
    void requestCommand(SessionId id, const QString& host, HostCache& cache, const Session& config,
                        const QString& cacheKey, const QStringList& command, const QString& workingDirectory);
    void applyCommandValues(const QString& host, const QString& cacheKey,
                            CommandResult&& result, bool emitSignal);
    void applyExternal(SessionId id, const ExternalRequest& request,
                       QList<ExternalCandidate>&& candidates, bool done, bool emitSignal);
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
    QHash<QString, QSet<SessionId>> loadingHistory_;
    QHash<QString, quint64> historyGenerations_;
    QHash<QString, QList<CommandHistory::Execution>> pendingRecords_;
    QHash<QString, QSet<SessionId>> loadingSpecs_;
    std::unique_ptr<CommandHistory> history_;
    CommandSpecs specs_;
    std::shared_ptr<PersistQueue> historyIo_;
    BackgroundJobs queryJobs_;
    QueryExternal externalQuery_;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(CommandCompletion::Sources)

} // namespace muxora
