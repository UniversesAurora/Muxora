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
    connect(&watcher_, &decltype(watcher_)::directoryChanged, this, &WatchedFiles::wait);
#ifndef Q_OS_WIN
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, &WatchedFiles::wait);
#endif
    connect(&settle_, &QTimer::timeout, this, &WatchedFiles::changed);
}

void WatchedFiles::wait()
{
    if (!settle_.isActive())
        unsettled_.start();
    // Something else in the directory may be written again and again.
    if (unsettled_.elapsed() < 1000)
        settle_.start();
}

bool WatchedFiles::watch(const QStringList& files)
{
    // The directory tells about new and replaced files, and one above it when
    // it is itself still to come.
    QStringList paths;
    for (const QString& file : files) {
        const QFileInfo info(file);
#ifndef Q_OS_WIN // Elsewhere a directory does not tell about what is written into its files.
        if (info.exists())
            paths << info.absoluteFilePath();
#endif
        QString directory = info.absolutePath();
        while (!QFileInfo::exists(directory) && !QDir(directory).isRoot())
            directory = QFileInfo(directory).absolutePath();
        if (QFileInfo::exists(directory))
            paths << directory;
    }
    paths.removeDuplicates();
    QStringList watched = watcher_.directories();
#ifndef Q_OS_WIN
    watched += watcher_.files();
#endif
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
