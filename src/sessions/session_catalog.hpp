#pragma once

#include "app_session_store.hpp"
#include "host_settings.hpp"
#include "session_keys.hpp"
#include "ssh_hosts.hpp"

#include <QSet>

namespace muxora {

// The servers that the user can open, whoever defines them: sessions made
// here, hosts of the OpenSSH configuration, and any address. Tabs, tunnels
// and others keep a reference: "session:" with the ID, or what one types to
// connect.
class SessionCatalog final : public QObject {
    Q_OBJECT

public:
    struct Server {
        QString name;
        SshTarget target;
        QJsonObject settings; // Those that its terminals have for themselves, by ID.
    };

    // `sshDirectory` is that of the OpenSSH configuration; empty for the user's.
    SessionCatalog(const QString& userDirectory, const QString& sshDirectory, QObject* parent = nullptr);

    [[nodiscard]] AppSessionStore& sessions() { return sessions_; }
    [[nodiscard]] SessionKeys& keys() { return keys_; }
    // That of OpenSSH, and the one in it that has the sessions made here for
    // others to use, while the user wants that. Its hosts are not in hosts().
    [[nodiscard]] QString configFile() const { return sshDirectory_ + u"/config"; }
    [[nodiscard]] QString managedConfigFile() const { return sshDirectory_ + u"/muxora/config"; }
    [[nodiscard]] const SshHosts& hosts() const { return hosts_; }
    // Why something may be missing, for the user to read.
    [[nodiscard]] QStringList problems() const;

    [[nodiscard]] static QString reference(const QString& sessionId);
    // The ID in it; empty when it is not that of a session.
    [[nodiscard]] static QString sessionId(const QString& reference);
    [[nodiscard]] static bool isReference(const QString& text);
    // Of what the user typed, the name of a session or an address. Empty when
    // it is neither.
    [[nodiscard]] QString referenceTo(const QString& text) const;

    // Nothing for a session that is not there any more.
    [[nodiscard]] std::optional<Server> find(const QString& reference) const;
    // Whether what it names was deleted. A name could mean another server then.
    [[nodiscard]] bool gone(const QString& reference) const;

signals:
    void changed();

private:
    void remember();

    QString userDirectory_;
    QString sshDirectory_; // Of the OpenSSH configuration.
    AppSessionStore sessions_;
    SessionKeys keys_;
    SshHosts hosts_;
    HostSettings hostSettings_;
    QSet<QString> seen_; // The hosts that were ever in the configuration.
};

} // namespace muxora
