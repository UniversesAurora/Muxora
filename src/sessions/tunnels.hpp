#pragma once

#include "common/retry_waits.hpp"
#include "common/secret_store.hpp"
#include "ssh/ssh_tunnel.hpp"
#include "tunnel_store.hpp"

#include <QHash>
#include <QTimer>
#include <map>

namespace muxora {

// Runs the tunnels of the user, and connects them again when the network has
// failed.
class Tunnels final : public QObject {
    Q_OBJECT

public:
    struct State {
        enum class Step { Stopped, Connecting, Open, Waiting, Failed }; // Waiting: for the next try.
        Step step = Step::Stopped;
        QString text; // What it is doing, or what went wrong.
        int seconds = 0; // Until the next try, from when it was set.
    };
    struct Options {
        // On the thread that logs in, for this tunnel.
        std::function<void(const QString& id, const SshQuestion& question, const SshReply& reply)> ask;
        // Whether to try for the n-th time in a row.
        std::function<bool(const QString& server, int attempt)> retries;
        // Where the server is that a tunnel refers to; nothing when it is gone.
        std::function<std::optional<SshTarget>(const QString& server)> find;
    };

    Tunnels(const QString& userDirectory, std::unique_ptr<SecretStore> secrets, Options options, QObject* parent = nullptr);
    ~Tunnels() override;

    [[nodiscard]] TunnelStore& store() { return store_; }
    [[nodiscard]] State state(const QString& id) const;
    [[nodiscard]] const SshTraffic* traffic(const QString& id) const; // Null unless it is open or about to be.

    void start(const QString& id);
    void stop(const QString& id);
    // Those that the user wants to start with Muxora.
    void startOwn();

    // Has the tunnels that belong to terminals of the server run for as long
    // as somebody holds what is returned.
    [[nodiscard]] std::shared_ptr<void> terminalOpens(const QString& server);
    // "name=value" for programs on the server, or without one on this
    // computer, so that they use a tunnel.
    [[nodiscard]] QStringList environment(const std::optional<QString>& server) const;
    // Whether there may be such for a shell on the server, and what they are
    // once its tunnels listen or cannot.
    [[nodiscard]] bool lendsTo(const QString& server) const;
    void whenKnown(const QString& server, std::function<void(const QStringList& environment)> tell);
    // The same for a shell that runs already, as a command to type there.
    [[nodiscard]] QString command(const QString& id);

    // Of the proxy of a tunnel; one is made up when there is none yet.
    static constexpr auto proxyUser = "muxora";
    [[nodiscard]] static QString makePassword();
    // Reads the stored proxy password without generating one.
    [[nodiscard]] std::optional<QString> existingPassword(const QString& id, QString* error) const;
    [[nodiscard]] QString password(const QString& id, QString* error);
    bool setPassword(const QString& id, const QString& password, QString* error); // Empty: a new one.
    // Saves the tunnel and, when given, its proxy password before restarting a running one.
    bool save(Tunnel& tunnel, const std::optional<QString>& password, QString* error);
    bool remove(const QString& id, QString* error);

signals:
    void changed(const QString& id);

private:
    struct Running {
        Tunnel tunnel;
        QString password;
        State state;
        std::unique_ptr<SshTunnel> connection;
        RetryWaits waits;
        QTimer retry;
        int run = 0; // To tell the calls of an earlier connection.
    };

    struct Asking {
        QString server;
        std::function<void(const QStringList&)> tell;
    };

    [[nodiscard]] static bool concerns(const Tunnel& tunnel, const std::optional<QString>& server);
    void tellThose();
    void open(const QString& id);
    void restart(const QString& id);
    void set(const QString& id, State state);
    void end(const QString& id, const SshError& error);
    void storeChanged();
    void applyStoreChange(const QString& passwordChangedId = {});
    [[nodiscard]] static QStringList variables(const Tunnel& tunnel, const QString& password);

    TunnelStore store_;
    std::unique_ptr<SecretStore> secrets_;
    Options options_;
    std::map<QString, Running> running_;
    int runs_ = 0;
    QHash<QString, SshTunnelEnd> ends_; // Of the last one of each.
    std::vector<Asking> asking_;
    std::vector<std::pair<QString, std::weak_ptr<void>>> servers_; // With terminals.
    bool saving_ = false;
    bool storeChangedWhileSaving_ = false;
};

} // namespace muxora
