#pragma once

#include "ssh_connection.hpp"

namespace muxora::ssh_connections {

// A connection to the target that is logged in: one that is there already,
// one that another thread is about to make, or a new one. It stays for as
// long as somebody holds it. Null, with an error unless it was stopped, when
// there is none. Waits, however long the login takes.
[[nodiscard]] std::shared_ptr<SshConnection> open(const SshTarget& target, const SshConnection::Login& login, SshError* error);

} // namespace muxora::ssh_connections
