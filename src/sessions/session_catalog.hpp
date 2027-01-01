#pragma once

#include "app_session_store.hpp"
#include "host_settings.hpp"
#include "session_keys.hpp"
#include "ssh_hosts.hpp"

namespace muxora {

// The servers and devices that the user can open, whoever defines them:
// sessions made here, hosts of the OpenSSH configuration, and any address. Tabs, tunnels
// and others keep a reference, also over a restart: "session:" with the ID,
// "host::" with what one types to connect to such a host, or an address.
class SessionCatalog final : public QObject {
    Q_OBJECT

public:
    struct Server {
        QString name;
        SessionTarget target;
        QJsonObject settings; // Those that its terminals have for themselves, by ID.
        QString icon = {}; // What the user chose; empty for automatic.
        QString color = {}; // Effective tag color ID (own or ancestor folder's); empty for none.
    };

    // `sshDirectory` is that of the OpenSSH configuration; empty for the user's.
    SessionCatalog(const QString& userDirectory, const QString& sshDirectory, QObject* parent = nullptr);

    [[nodiscard]] AppSessionStore& sessions() { return sessions_; }
    [[nodiscard]] const AppSessionStore& sessions() const { return sessions_; }
    [[nodiscard]] SessionKeys& keys() { return keys_; }
    // That of OpenSSH, and the one in it that has the sessions made here for
    // others to use, while the user wants that. Its hosts are not in hosts().
    [[nodiscard]] QString configFile() const { return sshDirectory_ + u"/config"; }
    [[nodiscard]] QString managedConfigFile() const { return sshDirectory_ + u"/muxora/config"; }
    [[nodiscard]] bool usesSystemConfig() const { return ownSshDirectory_.isEmpty(); }
    [[nodiscard]] const SshHosts& hosts() const { return hosts_; }
    // Why something may be missing, for the user to read.
    [[nodiscard]] QStringList problems() const;

    [[nodiscard]] static QString reference(const QString& sessionId);
    // To a host of the OpenSSH configuration.
    [[nodiscard]] static QString hostReference(const QString& host);
    // The ID in it; empty when it is not that of a session.
    [[nodiscard]] static QString sessionId(const QString& reference);
    // To something for SSH, as far as one can tell without looking for it.
    [[nodiscard]] static bool isSshReference(const QString& text);
    // The same, unless it is to the host `from`: then to `to`.
    [[nodiscard]] static QString withHost(const QString& reference, const QString& from, const QString& to);
    // To be told before the hosts are read again: what Muxora keeps for one
    // goes along to its new name.
    bool renameHost(const QString& from, const QString& to, QString* error) { return hostSettings_.rename(from, to, error); }
    [[nodiscard]] QJsonObject hostSettings(const QString& host) const { return hostSettings_.of(host); }
    [[nodiscard]] QString hostIcon(const QString& host) const { return hostSettings_.icon(host); }
    [[nodiscard]] QString hostColor(const QString& host) const { return hostSettings_.color(host); }
    [[nodiscard]] bool hostFavorite(const QString& host) const { return hostSettings_.favorite(host); }
    // Only sessions and hosts keep one, not an address.
    [[nodiscard]] static bool keepsIcon(const QString& reference);
    // The alias, if the reference is to exactly one of the SSH configuration.
    [[nodiscard]] QString configuredHost(const QString& reference) const;
    // Whether another session or an OpenSSH host already uses `alias`.
    [[nodiscard]] bool aliasTaken(const QString& alias, const QString& ignoreSessionId = {}) const;
    // Effective tag color ID (including ancestor folder color for app sessions).
    [[nodiscard]] QString effectiveColor(const QString& reference) const;
    // Empty for the usual one.
    bool setIcon(const QString& reference, const QString& icon, QString* error);
    bool setColor(const QString& reference, const QString& color, QString* error);
    // Undefined removes the override for `id`.
    bool setSetting(const QString& reference, const QString& id, const QJsonValue& value, QString* error);
    bool setFavorite(const QString& reference, bool favorite, QString* error);
    // Of what the user typed, the name of a session or an address. Empty when
    // it is neither.
    [[nodiscard]] QString referenceTo(const QString& text) const;

    // Nothing for a session or a host that is not there any more: the name of
    // the host could mean another server then.
    [[nodiscard]] std::optional<Server> find(const QString& reference) const;

signals:
    void changed();

private:
    [[nodiscard]] QString hostKeyFor(const QString& reference) const;

    QString userDirectory_;
    QString sshDirectory_; // Of the OpenSSH configuration.
    QString ownSshDirectory_; // Empty for that of the user, which goes with that of the system.
    AppSessionStore sessions_;
    SessionKeys keys_;
    SshHosts hosts_;
    HostSettings hostSettings_;
};

} // namespace muxora
