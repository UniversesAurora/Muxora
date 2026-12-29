#pragma once

#include "common/watched_files.hpp"
#include "ssh/ssh_forward.hpp"

#include <QMap>
#include <functional>

namespace muxora {

// A forwarded port that the user has set up here.
struct Tunnel {
    enum class Start { Manual, WithMuxora, WithTerminal }; // The last: of the same server.

    QString id;
    QString name;
    QString server; // As SessionCatalog refers to it.
    bool atServer = false; // Where it listens.
    SshForward forward;
    Start start = Start::Manual;
    // Only of one that leads to a proxy.
    bool password = false; // Kept in the secret store.
    bool environment = false; // New terminals where it listens are told to use it.
    QString noProxy; // What they reach without it.
    QByteArray bytes; // Of its file, to notice that someone else changed it.

    [[nodiscard]] bool isProxy() const { return forward.route.host.isEmpty(); }
    // Whether one that runs may go on as the other.
    [[nodiscard]] bool forwardsLike(const Tunnel& other) const;
};

// The tunnels, each in a file of its own. Kept up to date with the files,
// which the user may edit. What fails leaves the files as they were and says
// why in `error`.
class TunnelStore final : public QObject {
    Q_OBJECT

public:
    explicit TunnelStore(const QString& userDirectory, QObject* parent = nullptr);

    // Those whose file is broken stay as they were last.
    [[nodiscard]] const QMap<QString, Tunnel>& tunnels() const { return tunnels_; }
    [[nodiscard]] const QMap<QString, QString>& problems() const { return problems_; } // By file.

    // One without an ID is new, and gets one. Fails when the file is not as it
    // was in `bytes` any more. `beforeWrite` runs after validation and conflict
    // checking, before writing the file, with the resolved tunnel ID.
    bool save(Tunnel& tunnel, QString* error,
              const std::function<bool(const QString& id, QString* error)>& beforeWrite = {});
    bool remove(const QString& id, QString* error);

signals:
    void changed();

private:
    void refresh();
    [[nodiscard]] QStringList read(); // The files to watch.
    [[nodiscard]] QString path(const QString& id) const;

    QString directory_;
    QMap<QString, Tunnel> tunnels_;
    QMap<QString, QString> problems_;
    WatchedFiles watched_;
};

} // namespace muxora
