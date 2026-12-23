#pragma once

#include <QObject>
#include <QStringList>
#include <map>
#include <memory>

namespace muxora::windows {

// Tells when a file in a directory changes, appears or goes. QFileSystemWatcher
// opens the files to see which one it was, on a thread of its own, and a file
// that is open cannot be replaced: saving a watched file failed now and then.
// This one never touches them.
class DirectoryWatcher final : public QObject {
    Q_OBJECT

public:
    explicit DirectoryWatcher(QObject* parent = nullptr);
    ~DirectoryWatcher() override;

    void addPaths(const QStringList& paths);
    void removePaths(const QStringList& paths);
    // One that was removed from the disk is not among them any more.
    [[nodiscard]] QStringList directories() const;

signals:
    void directoryChanged();

private:
    struct Watch;
    std::map<QString, std::unique_ptr<Watch>> watches_;
};

} // namespace muxora::windows
