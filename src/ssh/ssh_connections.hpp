#pragma once

#include "ssh_connection.hpp"

namespace muxora::ssh_connections {

struct Use {
    std::shared_ptr<SshConnection> connection;
    // The ports that the configuration names are passed on until the last one
    // who got this drops it, perhaps by another connection. Null without such.
    std::shared_ptr<void> forwards;
};

// A connection to the target that is logged in: one that is there already,
// one that another thread is about to make, or a new one. It stays for as
// long as somebody holds it. Null, with an error unless it was stopped, when
// there is none. Waits, however long the login takes.
[[nodiscard]] Use open(const SshTarget& target, const SshConnection::Login& login, SshError* error);

// One for the caller alone, which no loop serves. It passes on no ports.
[[nodiscard]] std::shared_ptr<SshConnection> openAlone(const SshTarget& target, const SshConnection::Login& login, SshError* error);

} // namespace muxora::ssh_connections
