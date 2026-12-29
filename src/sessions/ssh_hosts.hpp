#pragma once

#include "common/watched_files.hpp"

#include <QHash>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QTimer>

namespace muxora {

// What an OpenSSH configuration has to offer, found without running or
// resolving anything it names.
struct SshConfigIndex {
    QStringList hosts; // Names that stand for one host, in the order of the files.
    QStringList files; // Those read, and those named that are not there.
    QStringList unreadable; // Those that are there but could not be read.
    QHash<QString, QStringList> aliasFiles; // Exact host name -> files defining it, in read order.
    QMap<QString, QString> targets; // Resolved file paths at read time.

    // `ignored` is a file in it whose hosts are left out.
    [[nodiscard]] static SshConfigIndex read(const QString& configFile, const QString& ignored = {});
};

// The hosts in the user's OpenSSH configuration, kept up to date.
class SshHosts final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList names READ names NOTIFY changed)
    Q_PROPERTY(QStringList unreadable READ unreadable NOTIFY changed)

public:
    explicit SshHosts(const QString& configFile, const QString& ignored = {}, QObject* parent = nullptr);

    // While a file cannot be read, also those known from before.
    [[nodiscard]] const QStringList& names() const { return index_.hosts; }
    // The files to blame when hosts are missing.
    [[nodiscard]] const QStringList& unreadable() const { return index_.unreadable; }
    // Exact host name -> files defining it, indexed when the configuration was read.
    [[nodiscard]] const QHash<QString, QStringList>& aliasFiles() const { return index_.aliasFiles; }
    // Resolved file targets at read time.
    [[nodiscard]] const QMap<QString, QString>& targets() const { return index_.targets; }

signals:
    void changed();

private:
    void read();

    QString configFile_;
    QString ignored_;
    SshConfigIndex index_;
    WatchedFiles watched_;
    QTimer retry_; // Nothing tells when another program lets go of a file.
};

} // namespace muxora
