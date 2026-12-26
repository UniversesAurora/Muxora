#pragma once

#include "common/json_file_writer.hpp"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringView>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace muxora {

// Rejects empty, whitespace-prefixed, oversized and control-character strings.
[[nodiscard]] bool isRecordableCommand(QStringView command) noexcept;

// Commands run through Muxora, kept in one file per host and read only when a
// host is first touched. Shared across all windows of the process.
class CommandHistory {
public:
    static constexpr int defaultMaximumEntries = 5000;

    using Clock = std::function<QDateTime()>;

    struct Entry {
        QString command;
        int count = 0;
        QDateTime lastUsed;
        QString lastDirectory;
        int lastExitCode = 0;

        friend bool operator==(const Entry&, const Entry&) = default;
    };

    struct Execution {
        QString command;
        QString directory;
        int exitCode = 0;
        QDateTime at; // Uses the history's clock when invalid.
        std::optional<QString> previousCommand;
    };

    struct Query {
        QString input;
        QString directory;
        QString previousCommand;
        QDateTime now; // Uses the history's clock when invalid.
        int limit = 0; // <= 0 returns all matching candidates.
    };

    struct RankedEntry {
        Entry entry;
        bool prefix = false;
        int fuzzy = 0;
        double history = 0.0;
    };

    [[nodiscard]] static double historyScore(int count, const QDateTime& lastUsed, qint64 nowMs,
                                             bool sameDirectory = false, bool zeroExitCode = false,
                                             int followedPrevious = 0) noexcept;

    explicit CommandHistory(QString directory,
                            int maximumEntries = defaultMaximumEntries,
                            Clock clock = [] { return QDateTime::currentDateTimeUtc(); });

    bool record(const QString& host, const Execution& execution);
    [[nodiscard]] QList<RankedEntry> rank(const QString& host, const Query& query);
    [[nodiscard]] QList<Entry> candidates(const QString& host, const Query& query);
    [[nodiscard]] QList<Entry> candidates(const QString& host) { return candidates(host, {}); }

    void clear(const QString& host);
    void clearAll();

    [[nodiscard]] QString problem(const QString& host) const;

private:
    struct StoredEntry : Entry {
        QString folded; // The command, to compare it without case at each key.
    };

    struct Host {
        std::vector<StoredEntry> entries;
        QHash<QString, QHash<QString, int>> after;
        QString lastCommand;
        QString problem;
        bool writable = true;
    };

    Host& ensureLoaded(const QString& host);
    Host loadHost(const QString& host);
    void trim(Host& data) const;
    [[nodiscard]] QString pathFor(const QString& host) const;
    JsonFileWriter& writerFor(const QString& path);
    void save(const QString& host, const Host& data);

    const QString directory_;
    const int maximumEntries_ = defaultMaximumEntries;
    Clock clock_;
    QHash<QString, Host> hosts_;
    std::map<QString, std::unique_ptr<JsonFileWriter>> writers_; // Last: finishes queued writes first.
};

} // namespace muxora
