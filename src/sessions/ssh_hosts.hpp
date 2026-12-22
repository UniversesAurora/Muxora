#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QStringList>
#include <QTimer>

namespace muxora {

// What an OpenSSH configuration has to offer, found without running or
// resolving anything it names.
struct SshConfigIndex {
    QStringList hosts; // Names that stand for one host, in the order of the files.
    QStringList files; // Those read, and those named that are not there.

    [[nodiscard]] static SshConfigIndex read(const QString& configFile);
};

// The hosts in the user's OpenSSH configuration, kept up to date.
class SshHosts final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList names READ names NOTIFY changed)

public:
    explicit SshHosts(const QString& configFile, QObject* parent = nullptr);

    [[nodiscard]] const QStringList& names() const { return index_.hosts; }

signals:
    void changed();

private:
    void read();

    QString configFile_;
    SshConfigIndex index_;
    QFileSystemWatcher watcher_;
    QTimer settle_;
};

} // namespace muxora
