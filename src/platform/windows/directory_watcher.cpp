#include "directory_watcher.hpp"

#include <QDir>
#include <QWinEventNotifier>
#include <qt_windows.h>
#include <ranges>

namespace muxora::windows {

struct DirectoryWatcher::Watch {
    explicit Watch(HANDLE change) : change(change), notifier(change) {}
    ~Watch()
    {
        notifier.setEnabled(false);
        FindCloseChangeNotification(change);
    }

    HANDLE change;
    QWinEventNotifier notifier;
};

DirectoryWatcher::DirectoryWatcher(QObject* parent) : QObject(parent) {}
DirectoryWatcher::~DirectoryWatcher() = default;

void DirectoryWatcher::addPaths(const QStringList& paths)
{
    for (const QString& path : paths) {
        const HANDLE change = FindFirstChangeNotificationW(
            QDir::toNativeSeparators(path).toStdWString().c_str(), FALSE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE
                | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (change == INVALID_HANDLE_VALUE)
            continue;
        auto watch = std::make_unique<Watch>(change);
        connect(&watch->notifier, &QWinEventNotifier::activated, this, [this, path, change] {
            if (!FindNextChangeNotification(change)) // The directory is gone.
                watches_.erase(path);
            emit directoryChanged();
        });
        watches_[path] = std::move(watch);
    }
}

void DirectoryWatcher::removePaths(const QStringList& paths)
{
    for (const QString& path : paths)
        watches_.erase(path);
}

QStringList DirectoryWatcher::directories() const
{
    const auto paths = watches_ | std::views::keys;
    return {paths.begin(), paths.end()};
}

} // namespace muxora::windows
