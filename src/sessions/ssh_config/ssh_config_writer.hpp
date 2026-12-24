#pragma once

#include "ssh_config_edit.hpp"
#include <QDateTime>

namespace muxora::ssh {

struct WriteOptions {
    QString backupDirectory;
    int backupCount;
    QDateTime now;
    QStringList protectedFiles = {};
};

enum class Status { Written, Conflict, Blocked, BackupFailed, ReplaceFailed, RestoreFailed };
struct Result {
    Status status;
    Plan current;
    QStringList written;
};

Result write(const Documents& original, const QList<Operation>& operations, const WriteOptions& options);
// Replaces the root file as a whole, unless it has changed since it was read.
Result writeManaged(const Documents& original, const QByteArray& bytes, const WriteOptions& options);
QStringList backups(const QString& target, const QString& directory);
// What the files held before the last write to one of them; more than one
// when it wrote to several. Empty when there are no backups.
QMap<QString, QByteArray> beforeLastWrite(const Documents& docs, const QString& directory);
// Gives these files the bytes, unless one has changed since it was read.
Result replace(const Documents& original, const QMap<QString, QByteArray>& bytes, const WriteOptions& options);

} // namespace muxora::ssh
