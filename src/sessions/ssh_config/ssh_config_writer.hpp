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

enum class Status { Written, Conflict, Blocked, BackupFailed, ReplaceFailed, VerificationFailed, RestoreFailed };
struct Result {
    Status status;
    Plan current;
    QStringList written;
};

using Replace = bool (*)(const QString& target, const QByteArray& bytes, bool exists);
Result write(const Documents& original, const QList<Operation>& operations, const WriteOptions& options,
             Replace replace = nullptr);
QStringList backups(const QString& target, const QString& directory);
Result undo(const Documents& original, const QString& file, const WriteOptions& options);

} // namespace muxora::ssh
