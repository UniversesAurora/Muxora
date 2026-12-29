#include "ssh_config_writer.hpp"

#include "keys/key_protection.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QRegularExpression>
#include <QUuid>
#include <optional>
#ifdef Q_OS_WIN
#include "platform/windows/file_replace.hpp"
#endif

using namespace Qt::StringLiterals;

namespace muxora::ssh {
namespace {

#ifdef Q_OS_WIN
using windows::Replaced;
using windows::replaceFile;
#else
enum class Replaced { Yes, No, Changed };

Replaced replaceFile(const QString& path, const QByteArray& bytes, const QByteArray& expected)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
        return Replaced::No;
    QFile current(path);
    if (!current.open(QIODevice::ReadOnly) || current.readAll() != expected)
        return Replaced::Changed;
    return file.commit() ? Replaced::Yes : Replaced::No;
}
#endif

// Appears with all that is in it: what reads an empty one in between takes it
// for the wish of the user. ssh gives up on a configuration that others may
// write or, on Windows, even read.
Replaced createFile(const QString& path, const QByteArray& bytes)
{
    const QString name = path + u'.' + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (QString error; !createPrivateFile(name, &error))
        return Replaced::No;
    QFile file(name);
    const bool complete = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
    file.close();
    if (complete && file.rename(path))
        return Replaced::Yes;
    file.remove();
    return QFile::exists(path) ? Replaced::Changed : Replaced::No;
}

// Keep identically named files in separate directories without relying on timestamps.
QDir backupDir(const QString& target, const QString& directory)
{
    const auto parent = QFileInfo(target).absolutePath().toUtf8().toBase64(QByteArray::Base64UrlEncoding);
    return QDir(QDir(directory).filePath(QString::fromLatin1(parent)));
}

bool readBytes(const QString& file, QByteArray& bytes)
{
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly))
        return false;
    bytes = input.readAll();
    return input.error() == QFile::NoError;
}

Result commit(const Documents& docs, Plan current, const WriteOptions& options)
{
    Result result{Status::Written, std::move(current), {}};
    const auto& changes = result.current.changes;
    // Of files that stay as they are; else undoing would do nothing.
    QStringList made;
    const auto forget = [&made] {
        for (const auto& backup : std::as_const(made))
            QFile::remove(backup);
    };
    // What a file held before; nothing for a new one.
    const auto before = [&](const QString& file) {
        return docs.targets.contains(file) ? std::optional(docs.files.value(file).toText()) : std::nullopt;
    };
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        const QString target = docs.targets.value(it.key());
        if (target.isEmpty())
            continue;
        const auto dir = backupDir(target, options.backupDirectory);
        const auto base = QFileInfo(target).fileName() + u'-' + options.now.toUTC().toString(u"yyyyMMddHHmmsszzz");
        int sequence = 0;
        QString name;
        do {
            name = dir.filePath(base + u"-%1.bak"_s.arg(sequence++, 8, 10, QChar(u'0')));
        } while (QFile::exists(name));
        const auto bytes = docs.files.value(it.key()).toText();
        QFile backup(name);
        if (!dir.mkpath(u"."_s) || !backup.open(QIODevice::WriteOnly | QIODevice::NewOnly,
                QFile::ReadOwner | QFile::WriteOwner)) {
            forget();
            return {Status::BackupFailed, result.current, {}};
        }
        made << name;
        if (backup.write(bytes) != bytes.size() || !backup.flush()) {
            backup.close();
            forget();
            return {Status::BackupFailed, result.current, {}};
        }
    }
    for (auto it = changes.begin(); it != changes.end(); ++it) {
        const QString target = docs.targets.value(it.key(), it.key());
        const auto old = before(it.key());
        const auto replaced = old ? replaceFile(target, it.value(), *old) : createFile(target, it.value());
        if (replaced != Replaced::Yes) {
            result.status = replaced == Replaced::Changed ? Status::Conflict : Status::ReplaceFailed;
            break;
        }
        result.written << it.key();
    }
    if (result.status != Status::Written) {
        for (const auto& file : std::as_const(result.written)) {
            // One that somebody has changed since is theirs now.
            const auto old = before(file);
            const bool restored = old ? replaceFile(docs.targets.value(file), *old, changes.value(file)) != Replaced::No
                                      : QFile::remove(file);
            if (!restored)
                result.status = Status::RestoreFailed;
        }
        if (result.status != Status::RestoreFailed)
            forget();
        return result;
    }
    for (const auto& file : std::as_const(result.written)) {
        const auto names = backups(docs.targets.value(file, file), options.backupDirectory);
        for (auto i = options.backupCount; i < names.size(); ++i) {
            if (!QFile::remove(names[i]))
                result.status = Status::BackupFailed;
        }
    }
    return result;
}

QList<Conflict> findConflicts(const Documents& original, const Documents& latest, const QList<Operation>& operations)
{
    const auto valuesOf = [](const Documents& docs, const QString& alias, const QByteArray& keyword) {
        const auto lowered = keyword.toLower();
        for (const Option& opt : ownOptions(docs, alias)) {
            if (opt.keyword.toLower() == lowered)
                return opt.values;
        }
        return QList<QByteArray>{};
    };
    QList<Conflict> conflicts;
    for (const Operation& op : operations) {
        QString alias;
        QByteArray keyword;
        if (const auto* set = std::get_if<SetOption>(&op)) {
            alias = set->alias;
            keyword = set->option.keyword;
        } else if (const auto* remove = std::get_if<RemoveOption>(&op)) {
            alias = remove->alias;
            keyword = remove->keyword;
        } else {
            continue;
        }
        if (analyze(latest, alias, {}).definitions.isEmpty())
            continue;
        const QList<QByteArray> was = valuesOf(original, alias, keyword);
        const QList<QByteArray> now = valuesOf(latest, alias, keyword);
        if (was != now) {
            const Conflict item{alias, keyword, was, now};
            if (!conflicts.contains(item))
                conflicts << item;
        }
    }
    return conflicts;
}

} // namespace

QStringList backups(const QString& target, const QString& directory)
{
    const auto dir = backupDir(target, directory);
    const auto pattern = QRegularExpression(QRegularExpression::anchoredPattern(
        QRegularExpression::escape(QFileInfo(target).fileName()) + uR"(-\d{17}-\d{8}\.bak)"_s));
    QStringList paths;
    for (const auto& name : dir.entryList({u"*.bak"_s}, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDir::Name | QDir::Reversed)) {
        if (pattern.match(name).hasMatch())
            paths << dir.filePath(name);
    }
    return paths;
}

Result write(const Documents& original, const QList<Operation>& operations, const WriteOptions& options)
{
    const auto before = plan(original, operations, options.protectedFiles);
    if (before.issue != Issue::None)
        return {Status::Blocked, before, {}, {}};
    const auto latest = Documents::read(original.root);
    auto current = plan(latest, operations, options.protectedFiles);
    if (current.issue != Issue::None || current.conditions.size() != before.conditions.size()
        || current.previous != before.previous
        || current.shared != before.shared || current.changes.keys() != before.changes.keys())
        return {Status::Conflict, current, {}, findConflicts(original, latest, operations)};
    for (const auto& file : current.changes.keys()) {
        if (original.targets.value(file) != latest.targets.value(file))
            return {Status::Conflict, current, {}, findConflicts(original, latest, operations)};
    }
    Result committed = commit(latest, std::move(current), options);
    if (committed.status == Status::Conflict)
        committed.conflicts = findConflicts(original, Documents::read(original.root), operations);
    return committed;
}

Result writeManaged(const Documents& original, const QByteArray& bytes, const WriteOptions& options)
{
    if (protectedFile(original, original.root, options.protectedFiles))
        return {Status::Blocked, {}, {}};
    return commit(original, {.changes = {{original.root, bytes}}}, options);
}

QMap<QString, QByteArray> beforeLastWrite(const Documents& docs, const QString& directory)
{
    QMap<QString, QByteArray> result;
    QString last; // When.
    for (auto it = docs.targets.begin(); it != docs.targets.end(); ++it) {
        const QString newest = backups(it.value(), directory).value(0);
        QByteArray bytes;
        if (newest.isEmpty() || !readBytes(newest, bytes))
            continue;
        const QString when = newest.section(u'-', -2, -2);
        if (when > last)
            result.clear();
        if (when >= last) {
            last = when;
            result.insert(it.key(), bytes);
        }
    }
    return result;
}

Result replace(const Documents& original, const QMap<QString, QByteArray>& bytes, const WriteOptions& options)
{
    const auto latest = Documents::read(original.root);
    for (auto it = bytes.begin(); it != bytes.end(); ++it) {
        if (protectedFile(latest, it.key(), options.protectedFiles))
            return {Status::Blocked, {}, {}};
        if (!latest.targets.contains(it.key()) || original.targets.value(it.key()) != latest.targets.value(it.key())
            || original.files.value(it.key()).toText() != latest.files.value(it.key()).toText())
            return {Status::Conflict, {}, {}};
    }
    return commit(latest, {.changes = bytes}, options);
}

} // namespace muxora::ssh
