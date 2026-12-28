#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>

// A link to a folder that needs no permission on any system.
inline bool linkFolder(const QString& link, const QString& folder)
{
#ifdef Q_OS_WIN
    QProcess::execute(QStringLiteral("cmd"), {QStringLiteral("/c"), QStringLiteral("mklink"), QStringLiteral("/J"),
                                              QDir::toNativeSeparators(link), QDir::toNativeSeparators(folder)});
#else
    QFile::link(folder, link);
#endif
    return QFileInfo::exists(link);
}
