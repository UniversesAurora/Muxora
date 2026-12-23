#pragma once

#include "ssh_connection.hpp"

struct ssh_key_struct;

namespace muxora {

class PpkKey;

// Proves to a server that is connected and trusted who the user is, in the
// ways and the order that the configuration and the server allow.
class SshLogin {
public:
    SshLogin(SshConnection& connection, const SshConnection::Login& login);

    // Whether it did. Declined when the user did not want to.
    bool run(QString* error);
    [[nodiscard]] bool declined() const { return declined_; }

private:
    int withAgent();
    int withKeyFiles();
    int withKeyFile(const QString& file, const QString& certificateFile);
    // Asks for the passphrase if there is one. Null when it stays unknown.
    ssh_key_struct* readKey(const QString& file, const PpkKey* ppk);
    int withAnswers();
    int withPassword();
    std::optional<SshAnswer> ask(const SshQuestion& question);
    // Of the user at this server, as known_hosts tells servers apart.
    void nameSecret(SshQuestion& question) const;
    static void judge(const std::optional<SshAnswer>& answer, int result);
    [[nodiscard]] int wait(const std::function<int()>& call) const;

    SshConnection& connection_;
    const SshConnection::Login& login_;
    ssh_session_struct* session_;
    int tries_ = 0; // Of answers and passwords, for one factor.
    bool declined_ = false;
};

} // namespace muxora
