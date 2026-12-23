#include "user_directory.hpp"

#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace muxora {

QString resolveUserDirectory(const QString& explicitStateDirectory, const QString& executableDirectory)
{
    if (!explicitStateDirectory.isEmpty()) return QDir(explicitStateDirectory).filePath(QStringLiteral("User"));
    const auto portable = QDir(executableDirectory).filePath(QStringLiteral("data"));
    if (QFileInfo(portable).isDir()) return QDir(portable).filePath(QStringLiteral("User"));
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)).filePath(QStringLiteral("User"));
}

} // namespace muxora
