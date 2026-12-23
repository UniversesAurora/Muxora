#pragma once

#include <QObject>
#include <QStringList>
#include <QTimer>

#ifdef Q_OS_WIN
#include "platform/windows/directory_watcher.hpp"
#else
#include <QFileSystemWatcher>
#endif

namespace muxora {

// Tells when files change, appear or go, once whoever writes them is done.
// Other files of their directories may cause it too: compare what is read.
class WatchedFiles final : public QObject {
    Q_OBJECT

public:
    explicit WatchedFiles(QObject* parent = nullptr);

    // They need not be there. To be called again after each change: a file
    // that is replaced is not watched any more.
    // Whether some were not watched before.
    bool watch(const QStringList& files);

signals:
    void changed();

private:
#ifdef Q_OS_WIN
    windows::DirectoryWatcher watcher_;
#else
    QFileSystemWatcher watcher_;
#endif
    QTimer settle_;
};

} // namespace muxora
