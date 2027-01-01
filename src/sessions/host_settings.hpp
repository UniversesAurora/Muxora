#pragma once

#include "common/overrides_file.hpp"
#include "common/watched_files.hpp"

#include <QObject>

namespace muxora {

class SshHosts;

// The settings that hosts of the OpenSSH configuration have in Muxora alone.
// They go when the host does.
class HostSettings final : public QObject {
    Q_OBJECT

public:
    // `hosts` has to live longer.
    HostSettings(const QString& userDirectory, const SshHosts& hosts, QObject* parent = nullptr);

    // By the ID of the setting.
    [[nodiscard]] QJsonObject of(const QString& host) const;
    // What the user chose for this host; empty for automatic.
    [[nodiscard]] QString icon(const QString& host) const;
    [[nodiscard]] QString color(const QString& host) const;
    [[nodiscard]] bool favorite(const QString& host) const;
    // Why the file cannot be used, for the user to read. What it had stays.
    [[nodiscard]] const QString& problem() const { return problem_; }

    bool setSetting(const QString& host, const QString& key, const QJsonValue& value, QString* error);
    bool setIcon(const QString& host, const QString& icon, QString* error);
    bool setColor(const QString& host, const QString& color, QString* error);
    bool setFavorite(const QString& host, bool favorite, QString* error);
    bool rename(const QString& from, const QString& to, QString* error);

signals:
    void changed();

private:
    bool setField(const QString& host, const QString& field, const QJsonValue& value, QString* error);
    void read();
    void forgetMissing();

    const SshHosts& hosts_;
    OverridesFile file_;
    QString problem_;
    WatchedFiles watched_;
};

} // namespace muxora
