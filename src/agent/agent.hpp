#pragma once

#include "keys/key_vault.hpp"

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
        bool forServer; // ssh only passed on what a server asked for.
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
    bool forServer_ = false;
};

// Of the current user, for the keys in this directory.
[[nodiscard]] QString agentPipeName(const QString& userDirectory);
// Who is at the other end of a pipe. All of it is empty when it is gone.
struct AgentClient {
    QString name;
    QString process; // This one, and no later one with the same number.
    // What the user knows it by, such as the terminal or the editor it runs in.
    QString applicationName;
    QString applicationPath;
};
[[nodiscard]] AgentClient agentClient(qintptr pipe);

} // namespace muxora
