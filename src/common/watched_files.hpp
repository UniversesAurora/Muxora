#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QStringList>
#include <QTimer>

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
    QFileSystemWatcher watcher_;
    QTimer settle_;
};

} // namespace muxora
