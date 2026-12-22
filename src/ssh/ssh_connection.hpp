#pragma once

#include "socket.hpp"
#include "ssh_target.hpp"

#include <functional>
#include <memory>
#include <stop_token>

struct ssh_channel_struct;
struct ssh_connector_struct;
struct ssh_key_struct;
struct ssh_session_struct;

namespace muxora {

class SshLoop;

// A session with a server that is logged in. The thread that opened it may
// use it until serve(), and from then on only its loop.
class SshConnection {
public:
    struct Login {
        SshAsk ask;
        std::function<void(const QString&)> progress; // What happens, for the user to read.
        std::stop_token stop;
    };

    // Ends a connection from any thread, on its loop when it has one.
    struct End {
        void operator()(SshConnection* connection) const;
    };
    using Ptr = std::unique_ptr<SshConnection, End>;

    // Connects and logs in, however long that takes. Null, with an error
    // unless it was stopped, when it does not get there.
    [[nodiscard]] static Ptr open(const SshTarget& target, const Login& login, QString* error);

    [[nodiscard]] ssh_session_struct* session() const { return session_; }
    [[nodiscard]] const QString& name() const { return name_; }
    [[nodiscard]] QString lastError() const;

    // Repeats a call of libssh for as long as it returns `again`.
    int wait(const std::function<int()>& call, int again, const std::stop_token& stop) const;

    // Hands the session to a loop. The function is called there whenever
    // something may have happened to the session.
    SshLoop& serve(std::function<void()> turn);
    void takeTurn() { turn_(); } // For the loop.

private:
    SshConnection() = default;
    ~SshConnection();
    static Ptr openAt(int depth, const SshTarget& target, const Login& login, QString* error);
    bool readConfiguration(const SshTarget& target, QString* error);
    Socket connectSocket(const SshTarget& target, const Login& login, QString* error);
    Socket connectThrough(SshTarget jump, const Login& login, QString* error);
    bool handshake(const Login& login, QString* error);
    bool checkHostKey(const Login& login, QString* error);
    bool logIn(const Login& login, QString* error);
    int logInWithKeys(const Login& login);
    int logInWithKey(const Login& login, const QString& file, const QString& certificateFile);
    // Asks for the passphrase if there is one. Null when it stays unknown.
    ssh_key_struct* readKey(const Login& login, const QString& file);
    int logInInteractively(const Login& login, bool repeated, bool* asked);
    int logInWithPassword(const Login& login, bool repeated);
    std::optional<QStringList> askUser(const Login& login, const SshQuestion& question);
    [[nodiscard]] QString option(int type) const;
    // Joins a channel to a server further away with a socket.
    void bridge(ssh_channel_struct* channel, Socket socket);
    void endBridge();

    ssh_session_struct* session_ = nullptr;
    QString keyDirectory_; // Empty: the usual one.
    QString name_; // user@host, for questions and messages.
    SshLoop* loop_ = nullptr;
    std::function<void()> turn_;
    Ptr via_; // Goes after the session does.
    bool declined_ = false; // The user did not want to answer.
    int depth_ = 0; // Of connections through connections.

    ssh_connector_struct* toChannel_ = nullptr;
    ssh_connector_struct* fromChannel_ = nullptr;
    Socket bridgeSocket_;
};

} // namespace muxora
