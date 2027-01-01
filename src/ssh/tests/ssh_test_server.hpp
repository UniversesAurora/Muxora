#pragma once

#include <QByteArray>
#include <QStringList>
#include <atomic>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

struct ssh_bind_struct;
struct ssh_channel_struct;
struct ssh_message_struct;
struct ssh_session_struct;

// A server on this computer for tests. Its shell answers each line with
// "<line>" in brackets, and knows "exit N", "drop", "freeze", "flood N", "env",
// "report DIRECTORY", and "agent" and "x11 COOKIE", which send "hello" to these
// of the client, if it may, and show the answer. "cookie" shows that of X11.
class SshTestServer {
public:
    enum class Commands { Refuse, Fail, HangUp, Run }; // Running one shows it, and is the shell.
    struct Accepts {
        QByteArray password;
        QByteArray publicKey; // Base64, as in authorized_keys.
        QStringList answers;  // To two questions, the first of them in the clear; or just the password.
        bool nobody = false;  // Hangs up on everyone, like a server that is full.
        Commands commands = Commands::Refuse;
        int shells = 0; // On one connection at a time; none: as many as there are.
        QString files; // The directory that its files are in; none: no SFTP.
        bool posixRename = false;
        std::atomic<int>* requests = nullptr;
        QString shellDirectory; // Run exec requests here with the real shell.
        QByteArray banner; // Custom suffix sent after "SSH-2.0-".
        std::function<std::optional<QByteArray>(const QByteArray& command)> answerExec; // If set and returns a value, sends it and exits 0.
        std::atomic<int>* execRequests = nullptr;
    };

    static QString shellProgram();

    // The host key file is made when it is missing.
    SshTestServer(const QString& hostKeyFile, const Accepts& accepts);
    ~SshTestServer();

    [[nodiscard]] int port() const { return port_; }
    [[nodiscard]] int logins() const { return logins_; }
    [[nodiscard]] int authRequests() const { return authRequests_; }
    [[nodiscard]] int connections() const { return open_; } // Now.
    [[nodiscard]] int shells() const { return shells_; } // Open session channels now.
    [[nodiscard]] int forwards() const { return forwards_; }
    [[nodiscard]] int filesOpen() const { return filesOpen_; } // And directories.
    // Hangs up on who has not logged in yet.
    void giveUpOnLogins() { ++givenUp_; }
    void stopAnswering() { silent_ = true; } // About files.
    void stopAnsweringWritesFrom(quint64 offset) { silentFrom_ = offset; }
    [[nodiscard]] bool silent() const { return silent_; }
    void reset()
    {
        logins_ = 0;
        authRequests_ = 0;
        silent_ = false;
        silentFrom_ = std::numeric_limits<quint64>::max();
        givenUp_ = 0;
        checks_ = 0;
    }
    // Whether the other end is still there, which it asks at times. The answer
    // to that takes a moment.
    [[nodiscard]] int checks() const { return checks_; }

private:
    class Connection;

    Accepts accepts_;
    ssh_bind_struct* bind_;
    int port_ = 0;
    std::atomic<bool> stopping_ = false;
    std::atomic<int> logins_ = 0;
    std::atomic<int> authRequests_ = 0;
    std::atomic<int> open_ = 0;
    std::atomic<int> shells_ = 0;
    std::atomic<int> forwards_ = 0;
    std::atomic<int> filesOpen_ = 0;
    std::atomic<bool> silent_ = false;
    std::atomic<quint64> silentFrom_ = std::numeric_limits<quint64>::max();
    std::atomic<int> givenUp_ = 0;
    std::atomic<int> checks_ = 0;
    std::vector<std::thread> connections_;
    std::thread listener_;
};
