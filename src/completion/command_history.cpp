#include "command_history.hpp"

#include "common/json_file.hpp"
#include "fuzzy_match.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <span>
#include <tuple>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

namespace {

// A pasted script must not push out everything else.
constexpr qsizetype longestCommand = 64 * 1024;
constexpr double msPerHour = 3'600'000.0;
constexpr double sameDirectoryBonus = 1.0;
constexpr double zeroExitCodeBonus = 0.5;
constexpr double sequenceWeight = 1.5;

// Encodes uppercase letters too so case-distinct host keys do not share a file
// on Windows or macOS.
QString encodeHostKey(const QString& host)
{
    return QString::fromLatin1(host.toUtf8().toPercentEncoding("@", "ABCDEFGHIJKLMNOPQRSTUVWXYZ"));
}

QString renameInvalidFile(const QString& path, const QString& encodedHost, const QDateTime& nowUtc)
{
    const QDir dir = QFileInfo(path).dir();
    const QString stem = u"invalid-"_s + encodedHost + u'-' + nowUtc.toString(u"yyyyMMdd-HHmmss"_s);
    QString backup = dir.filePath(stem + u".json"_s);
    for (int index = 1; QFileInfo::exists(backup); ++index)
        backup = dir.filePath(stem + u"-%1.json"_s.arg(index));
    return QFile::rename(path, backup) ? QDir::toNativeSeparators(backup) : QString();
}

} // namespace

bool isRecordableCommand(QStringView command) noexcept
{
    if (command.isEmpty() || command.size() > longestCommand || command.front().isSpace())
        return false;
    return std::ranges::none_of(command, [](QChar ch) {
        return ch != u'\n' && ch.category() == QChar::Other_Control;
    });
}

double CommandHistory::historyScore(int count, const QDateTime& lastUsed, qint64 nowMs,
                                    bool sameDirectory, bool zeroExitCode, int followedPrevious) noexcept
{
    const double frequency = 1.0 + std::log2(double(std::max(1, count)));
    const double ageHours = double(std::max<qint64>(0, nowMs - lastUsed.toMSecsSinceEpoch())) / msPerHour;
    double score = frequency / (1.0 + std::sqrt(ageHours));
    if (sameDirectory)
        score += sameDirectoryBonus;
    if (zeroExitCode)
        score += zeroExitCodeBonus;
    if (followedPrevious > 0)
        score += sequenceWeight * (1.0 + std::log2(double(followedPrevious)));
    return score;
}

CommandHistory::CommandHistory(QString directory, int maximumEntries, Clock clock, Persistence persistence)
    : directory_(std::move(directory))
    , maximumEntries_(maximumEntries)
    , clock_(std::move(clock))
    , persistence_(std::move(persistence))
{
    Q_ASSERT(maximumEntries_ > 0);
    Q_ASSERT(bool(clock_));
}

QString CommandHistory::hostFilePath(const QString& directory, const QString& host)
{
    return QDir(directory).filePath(u"host-"_s + encodeHostKey(host) + u".json"_s);
}

QString CommandHistory::removeHostFile(const QString& directory, const QString& host)
{
    QFile file(hostFilePath(directory, host));
    return !file.exists() || file.remove() ? QString() : file.errorString();
}

QString CommandHistory::removeAllHostFiles(const QString& directory)
{
    const QDir dir(directory);
    QString firstError;
    for (const QString& name : dir.entryList({u"host-*.json"_s}, QDir::Files)) {
        QFile file(dir.filePath(name));
        if (!file.remove() && firstError.isEmpty())
            firstError = file.errorString();
    }
    return firstError;
}

bool CommandHistory::isLoaded(const QString& host) const
{
    return hosts_.contains(host);
}

void CommandHistory::installLoaded(const QString& host, const LoadedHost& data)
{
    hosts_.insert(host, data ? std::move(*data) : Host{});
}

QString CommandHistory::pathFor(const QString& host) const
{
    return hostFilePath(directory_, host);
}

JsonFileWriter& CommandHistory::writerFor(const QString& path)
{
    auto& slot = writers_[path];
    if (!slot)
        slot = std::make_unique<JsonFileWriter>(path);
    return *slot;
}

void CommandHistory::trim(Host& data, int maximumEntries)
{
    // No more than about what the file can keep.
    const auto isFull = [&] {
        if (int(data.entries.size()) > maximumEntries)
            return true;
        qsizetype characters = 0;
        for (const Entry& entry : data.entries)
            characters += entry.command.size() + entry.lastDirectory.size();
        for (const auto& predecessors : std::as_const(data.after)) {
            for (auto it = predecessors.keyBegin(); it != predecessors.keyEnd(); ++it)
                characters += it->size();
        }
        return characters > JsonFile::maximumBytes;
    };
    while (isFull()) {
        const auto oldest = std::ranges::min_element(data.entries, std::less{}, &Entry::lastUsed);
        data.after.remove(oldest->command);
        for (auto& predecessors : data.after)
            predecessors.remove(oldest->command);
        data.entries.erase(oldest);
    }
}

QString CommandHistory::problem(const QString& host) const
{
    Q_ASSERT(!host.isEmpty());
    if (const auto writer = writers_.find(pathFor(host)); writer != writers_.end()) {
        if (const QString error = writer->second->lastError(); !error.isEmpty())
            return error;
    }
    if (const auto it = hosts_.constFind(host); it != hosts_.cend())
        return it->problem;
    return {};
}

bool CommandHistory::record(const QString& host, const Execution& execution)
{
    Q_ASSERT(!host.isEmpty());
    if (!isRecordableCommand(execution.command))
        return false;

    Host& data = ensureLoaded(host);
    const QDateTime when = (execution.at.isValid() ? execution.at : clock_()).toUTC();
    const QString previous = execution.previousCommand.value_or(data.lastCommand);
    if (!previous.isEmpty() && isRecordableCommand(previous))
        ++data.after[execution.command][previous];
    data.lastCommand = execution.command;

    int count = 1;
    if (const auto existing = std::ranges::find(data.entries, execution.command, &Entry::command);
        existing != data.entries.end()) {
        count = existing->count + 1;
        data.entries.erase(existing);
    }
    data.entries.push_back({{execution.command, count, when, execution.directory, execution.exitCode},
                            execution.command.toCaseFolded()});
    trim(data, maximumEntries_);
    save(host, data);
    return true;
}

QList<CommandHistory::RankedEntry> CommandHistory::rank(const QString& host, const Query& query)
{
    Q_ASSERT(!host.isEmpty());
    Host& data = ensureLoaded(host);
    if (data.entries.empty())
        return {};

    const qint64 nowMs = (query.now.isValid() ? query.now : clock_()).toUTC().toMSecsSinceEpoch();
    const QString foldedInput = query.input.toCaseFolded();
    const auto words = splitFuzzyWords(foldedInput);
    const std::span<const QStringView> wordSpan(words.constData(), size_t(words.size()));

    struct Scored {
        const Entry* entry = nullptr;
        bool prefix = false;
        int fuzzy = 0;
        double history = 0.0;
        bool exactCase = false;
    };

    std::vector<Scored> matches;
    matches.reserve(data.entries.size());
    const auto add = [&](const StoredEntry& entry, bool prefix, int fuzzy) {
        int followed = 0;
        if (!query.previousCommand.isEmpty()) {
            if (const auto it = data.after.constFind(entry.command); it != data.after.cend())
                followed = it->value(query.previousCommand, 0);
        }
        const double history = historyScore(entry.count, entry.lastUsed, nowMs,
                                            !query.directory.isEmpty() && entry.lastDirectory == query.directory,
                                            entry.lastExitCode == 0, followed);
        matches.push_back({&entry, prefix, fuzzy, history, prefix && entry.command.startsWith(query.input)});
    };

    for (const StoredEntry& entry : data.entries) {
        if (entry.folded.startsWith(foldedInput))
            add(entry, true, 0);
    }
    // Any prefix comes before all others, so these may not be needed.
    if (!words.isEmpty() && (query.limit <= 0 || matches.size() < size_t(query.limit))) {
        for (const StoredEntry& entry : data.entries) {
            if (entry.folded.startsWith(foldedInput))
                continue;
            if (const auto score = fuzzyScore(entry.command, entry.folded, wordSpan))
                add(entry, false, *score);
        }
    }

    const auto key = [](const Scored& s) {
        return std::tuple(s.prefix, s.prefix ? 0 : s.fuzzy, s.history, s.exactCase, s.entry->lastUsed, s.entry->count);
    };
    const auto better = [&](const Scored& a, const Scored& b) {
        const auto ka = key(a), kb = key(b);
        return ka != kb ? ka > kb : a.entry->command < b.entry->command;
    };

    const size_t wanted = query.limit > 0 ? std::min(size_t(query.limit), matches.size()) : matches.size();
    if (wanted < matches.size())
        std::partial_sort(matches.begin(), matches.begin() + ptrdiff_t(wanted), matches.end(), better);
    else
        std::sort(matches.begin(), matches.end(), better);

    QList<RankedEntry> result;
    result.reserve(qsizetype(wanted));
    for (size_t i = 0; i < wanted; ++i)
        result.append({*matches[i].entry, matches[i].prefix, matches[i].fuzzy, matches[i].history});
    return result;
}

QList<CommandHistory::Entry> CommandHistory::candidates(const QString& host, const Query& query)
{
    const QList<RankedEntry> ranked = rank(host, query);
    QList<Entry> result;
    result.reserve(ranked.size());
    for (const RankedEntry& item : ranked)
        result.append(item.entry);
    return result;
}

void CommandHistory::clearInMemory(const QString& host)
{
    Q_ASSERT(!host.isEmpty());
    hosts_.insert(host, Host{});
}

void CommandHistory::clearAllInMemory()
{
    for (Host& data : hosts_)
        data = Host{};
}

void CommandHistory::clear(const QString& host)
{
    clearInMemory(host);
    if (persistence_.remove)
        persistence_.remove(pathFor(host));
    else
        writerFor(pathFor(host)).removeLater();
}

void CommandHistory::clearAll()
{
    clearAllInMemory();
    if (persistence_.remove) {
        const QDir dir(directory_);
        for (const QString& name : dir.entryList({u"host-*.json"_s}, QDir::Files))
            persistence_.remove(dir.filePath(name));
        return;
    }
    for (const auto& [path, writer] : writers_)
        writer->removeLater();
    // Without a thread for each of the hosts of earlier times.
    const QDir dir(directory_);
    for (const QString& name : dir.entryList({u"host-*.json"_s}, QDir::Files)) {
        const QString path = dir.filePath(name);
        if (!writers_.contains(path) && !QFile::remove(path))
            writerFor(path).removeLater(); // Which keeps the reason.
    }
}

CommandHistory::Host& CommandHistory::ensureLoaded(const QString& host)
{
    if (const auto existing = hosts_.find(host); existing != hosts_.end())
        return *existing;
    return *hosts_.insert(host, loadHost(host));
}

CommandHistory::LoadedHost CommandHistory::readHostFile(const QString& directory, const QString& host,
                                                        int maximumEntries, const QDateTime& nowUtc)
{
    const QString path = hostFilePath(directory, host);
    auto data = std::make_shared<Host>();
    JsonFile file;
    QString error;
    const bool readOk = file.read(path, &error);
    if (readOk && file.value.isUndefined())
        return data;

    if (!readOk || !file.value.isObject() || !file.value["entries"_L1].isArray()) {
        if (readOk)
            error = QCoreApplication::translate("Muxora", "The command history file does not contain an entry list.");
        const QString backup = renameInvalidFile(path, encodeHostKey(host), nowUtc);
        if (backup.isEmpty()) {
            data->writable = false;
            data->problem = QCoreApplication::translate("Muxora",
                "The command history file could not be read (%1) and could not be renamed, so it will not be overwritten.")
                .arg(error);
        } else {
            data->problem = QCoreApplication::translate("Muxora",
                "The command history file could not be read (%1). It was kept as %2.")
                .arg(error, backup);
        }
        return data;
    }

    QSet<QString> seen;
    for (const QJsonValue item : file.value["entries"_L1].toArray()) {
        const QJsonObject obj = item.toObject();
        const QString command = obj["command"_L1].toString();
        const int count = obj["count"_L1].toInt();
        if (!isRecordableCommand(command) || count <= 0 || seen.contains(command))
            continue;
        seen.insert(command);
        const QJsonObject afterObj = obj["after"_L1].toObject();
        QHash<QString, int> predecessors;
        for (auto it = afterObj.begin(); it != afterObj.end(); ++it) {
            if (const int times = it.value().toInt(); times > 0 && isRecordableCommand(it.key()))
                predecessors.insert(it.key(), times);
        }
        if (!predecessors.isEmpty())
            data->after.insert(command, std::move(predecessors));
        data->entries.push_back({{
            command,
            count,
            QDateTime::fromMSecsSinceEpoch(obj["lastUsedMs"_L1].toInteger(), QTimeZone::UTC),
            obj["lastDirectory"_L1].toString(),
            obj["lastExitCode"_L1].toInt(),
        }, command.toCaseFolded()});
    }
    trim(*data, maximumEntries);
    return data;
}

CommandHistory::Host CommandHistory::loadHost(const QString& host)
{
    const QString path = pathFor(host);
    if (const auto writer = writers_.find(path); writer != writers_.end())
        writer->second->finish();
    return std::move(*readHostFile(directory_, host, maximumEntries_, clock_().toUTC()));
}

void CommandHistory::save(const QString& host, const Host& data)
{
    if (!data.writable)
        return;
    const QString path = pathFor(host);
    if (data.entries.empty()) {
        if (persistence_.remove)
            persistence_.remove(path);
        else
            writerFor(path).removeLater();
        return;
    }

    auto buildJson = [entries = data.entries, afterMap = data.after] {
        std::vector<const Entry*> ordered;
        ordered.reserve(entries.size());
        for (const Entry& entry : entries)
            ordered.push_back(&entry);
        std::ranges::stable_sort(ordered, [](const Entry* a, const Entry* b) { return a->lastUsed > b->lastUsed; });

        QJsonArray array;
        qsizetype bytes = 14; // {"entries":[]}
        for (const Entry* entry : ordered) {
            QJsonObject item{
                {"command"_L1, entry->command},
                {"count"_L1, entry->count},
                {"lastDirectory"_L1, entry->lastDirectory},
                {"lastExitCode"_L1, entry->lastExitCode},
                {"lastUsedMs"_L1, entry->lastUsed.toMSecsSinceEpoch()},
            };
            if (const auto transitions = afterMap.constFind(entry->command);
                transitions != afterMap.cend() && !transitions->isEmpty()) {
                QJsonObject after;
                for (auto it = transitions->cbegin(); it != transitions->cend(); ++it)
                    after.insert(it.key(), it.value());
                item.insert("after"_L1, after);
            }
            const qsizetype itemBytes = QJsonDocument(item).toJson(QJsonDocument::Compact).size();
            if (14 + itemBytes > JsonFile::maximumBytes)
                continue;
            const qsizetype added = itemBytes + (!array.isEmpty() ? 1 : 0);
            if (bytes + added > JsonFile::maximumBytes)
                break;
            bytes += added;
            array.append(std::move(item));
        }
        return QJsonObject{{"entries"_L1, std::move(array)}};
    };

    if (persistence_.write) {
        persistence_.write(path, [buildJson = std::move(buildJson)] {
            return QJsonDocument(buildJson()).toJson(QJsonDocument::Compact);
        });
    } else {
        writerFor(path).writeLater(std::move(buildJson));
    }
}

} // namespace muxora
