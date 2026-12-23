#include "watched_files.hpp"

#include <QDir>
#include <QFileInfo>
#include <algorithm>

namespace muxora {

WatchedFiles::WatchedFiles(QObject* parent)
    : QObject(parent)
{
    settle_.setSingleShot(true);
    settle_.setInterval(200); // Editors write a file in several steps.
    connect(&watcher_, &QFileSystemWatcher::fileChanged, &settle_, qOverload<>(&QTimer::start));
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, &settle_, qOverload<>(&QTimer::start));
    connect(&settle_, &QTimer::timeout, this, &WatchedFiles::changed);
}

bool WatchedFiles::watch(const QStringList& files)
{
    // The directory tells about new and replaced files, and one above it when
    // it is itself still to come.
    QStringList paths;
    for (const QString& file : files) {
        const QFileInfo info(file);
        if (info.exists())
            paths << info.absoluteFilePath();
        QString directory = info.absolutePath();
        while (!QFileInfo::exists(directory) && !QDir(directory).isRoot())
            directory = QFileInfo(directory).absolutePath();
        if (QFileInfo::exists(directory))
            paths << directory;
    }
    paths.removeDuplicates();
    const QStringList watched = watcher_.files() + watcher_.directories();
    QStringList added, gone;
    std::ranges::copy_if(paths, std::back_inserter(added), [&](const QString& path) { return !watched.contains(path); });
    std::ranges::copy_if(watched, std::back_inserter(gone), [&](const QString& path) { return !paths.contains(path); });
    if (!gone.isEmpty())
        watcher_.removePaths(gone);
    if (!added.isEmpty())
        watcher_.addPaths(added);
    return !added.isEmpty();
}

} // namespace muxora
