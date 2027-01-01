#pragma once

#include "keys/key_vault.hpp"

#include <QObject>
#include <functional>
#include <memory>
#include <variant>

namespace muxora {

// What one program asks an agent: to list keys and to sign with them.
class AgentConnection {
public:
    enum class Purpose { Login, Git, Other };
    // To sign something, which is up to the user.
    struct Wish {
        KeyVault::Entry key;
        Purpose purpose;
        QByteArray server; // The session of the server that asked, through ssh; empty for a program here.
        QByteArray data;
        quint32 flags;
    };

    explicit AgentConnection(const KeyVault& vault) : vault_(vault) {}
    // All messages start with the type byte, without the length prefix that
    // they have in the pipe.
    [[nodiscard]] std::variant<QByteArray, Wish> take(QByteArrayView request);
    [[nodiscard]] QByteArray sign(const Wish& wish) const;
    [[nodiscard]] static QByteArray failure();

private:
    const KeyVault& vault_;
    QByteArray server_; // As in a wish.
};

// Of the current user, for the keys in this directory.
[[nodiscard]] QString agentPipeName(const QString& userDirectory);
// Who is at the other end of a pipe. All of it is empty when it is gone.
struct AgentClient {
    QString name;
    // What the user knows it by, such as the terminal or the editor it runs in.
    QString applicationName;
    QString applicationPath;
};
[[nodiscard]] AgentClient agentClient(qintptr pipe);
// Calls `changed` when the agent at `pipe` is already running and whenever it
// starts or stops, until the returned object is destroyed.
[[nodiscard]] std::unique_ptr<QObject> watchAgent(const QString& pipe, std::function<void(bool running)> changed);

} // namespace muxora
