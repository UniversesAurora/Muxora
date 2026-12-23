#pragma once

#include <QByteArray>
#include <QString>

namespace muxora {

class KeyVault;

// What the ssh programs ask an agent: to list keys and to sign with one.
// Both messages start with the type byte, without the pipe's length prefix.
[[nodiscard]] QByteArray agentReply(const KeyVault& vault, QByteArrayView request);
// Of the current user.
[[nodiscard]] QString agentPipeName();

} // namespace muxora
