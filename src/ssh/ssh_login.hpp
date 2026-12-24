#pragma once

#include "ssh_connection.hpp"

#include <memory>

struct ssh_key_struct;

namespace muxora {

// Proves to a server that is connected and trusted who the user is, in the
// ways and the order that the configuration and the server allow.
class SshLogin {
public:
    SshLogin(SshConnection& connection, const SshConnection::Login& login);

    // Whether it did. Declined when the user did not want to.
    bool run(QString* error);
    [[nodiscard]] bool declined() const { return declined_; }

private:
    struct FreeKey {
        void operator()(ssh_key_struct* key) const;
    };
    using Key = std::unique_ptr<ssh_key_struct, FreeKey>;
    struct KeySource {
        QString name; // For the user.
        QString secret; // Names its passphrase.
        Key publicKey; // Null when only the private one can tell.
        // Null with this passphrase, but maybe not with another one.
        std::function<Key(const QByteArray& passphrase, bool* hopeless)> read;
    };

    int withAgent();
    int withKeyFiles();
    int withKey(const KeySource& source, const QString& certificateFile);
    // Without a way to read it when it cannot be used.
    KeySource open(const QString& file);
    // Asks for the passphrase if there is one. Null when it stays unknown.
    Key readKey(const KeySource& source);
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
