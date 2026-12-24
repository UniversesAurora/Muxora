#pragma once

#include "keys/key_vault.hpp"

namespace muxora {

// What the ssh programs ask an agent: to list keys and to sign with one.
// Both messages start with the type byte, without the pipe's length prefix.
// `signedWith` is set to the key when it signed.
[[nodiscard]] QByteArray agentReply(const KeyVault& vault, QByteArrayView request, std::optional<KeyVault::Entry>* signedWith = nullptr);
// Of the current user.
[[nodiscard]] QString agentPipeName();
// The name of the program at the other end of a pipe, empty when it is gone.
[[nodiscard]] QString agentClient(qintptr pipe);

} // namespace muxora
