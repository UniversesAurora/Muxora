#pragma once

#include "keys/key_vault.hpp"

namespace muxora {

// What one program asks an agent: to list keys and to sign with them.
class AgentConnection {
public:
    enum class Purpose { Login, Git, Other };
    struct Signature {
        KeyVault::Entry key;
        Purpose purpose;
        bool forServer; // ssh only passed on what a server asked for.
    };

    explicit AgentConnection(const KeyVault& vault) : vault_(vault) {}
    // Both messages start with the type byte, without the length prefix that
    // they have in the pipe. `made` is set when it signed.
    [[nodiscard]] QByteArray reply(QByteArrayView request, std::optional<Signature>* made = nullptr);

private:
    const KeyVault& vault_;
    bool forServer_ = false;
};

// Of the current user, for the keys in this directory.
[[nodiscard]] QString agentPipeName(const QString& userDirectory);
// The name of the program at the other end of a pipe, empty when it is gone.
[[nodiscard]] QString agentClient(qintptr pipe);

} // namespace muxora
