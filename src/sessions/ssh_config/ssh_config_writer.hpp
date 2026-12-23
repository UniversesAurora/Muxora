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
Result undo(const Documents& original, const QString& file, const WriteOptions& options);

} // namespace muxora::ssh
