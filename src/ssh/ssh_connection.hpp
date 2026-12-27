#pragma once

#include "shell_command.hpp"
#include "common/socket.hpp"
#include "ssh_config.hpp"
#include "ssh_forward.hpp"
#include "ssh_target.hpp"

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QUuid>
#include <atomic>
#include <functional>
#include <memory>
#include <stop_token>

#include <libssh/callbacks.h>

namespace muxora {

class SshLoop;
class X11Server;

// Something that a connection is used for, such as a shell. It holds the
// connection, and lives on its loop from add() on, where it also ends.
class SshUser {
public:
    virtual ~SshUser() = default;
    // Called whenever something may have happened. False once it is over.
    virtual bool takeTurn() = 0;
    // How long the loop may wait before the next turn.
    [[nodiscard]] virtual QDeadlineTimer nextTurn() const { return QDeadlineTimer(QDeadlineTimer::Forever); }
};

// A session with a server that is logged in, which many can use at a time.
class SshConnection : public std::enable_shared_from_this<SshConnection> {
public:
    struct Login {
        SshAsk ask;
        std::function<void(const QString&)> progress; // What happens, for the user to read.
        std::function<void(const QString&)> notice;   // What to know also after that, or when it fails.
        std::stop_token stop;
        std::stop_token over; // For the questions; open() takes care of it.
        std::function<void()> waits; // Called when somebody else logs in for it.
        int depth = 0; // Of connections through connections.
        bool forwards = true; // Whether to pass on the ports that the configuration names.

        // Nothing when the user does not want to, or was stopped.
        [[nodiscard]] std::optional<SshAnswer> waitForAnswer(const SshQuestion& question) const;
    };

    // Connects and logs in, however long that takes. Null, with an error
    // unless it was stopped, when it does not get there. Most want one from
    // ssh_connections instead. Until serve(), only the caller uses it.
    [[nodiscard]] static std::shared_ptr<SshConnection> open(const SshTarget& target, const SshConfig& config,
                                                             const Login& login, bool forwards, SshError* error,
                                                             bool* declined);

    // Hands it to a loop, for others to use.
    void serve();

    [[nodiscard]] const QString& name() const { return name_; }
    [[nodiscard]] const SshConfig& config() const { return config_; }
    // What the server says of itself: "SSH-2.0-OpenSSH_9.6 …".
    [[nodiscard]] const QString& banner() const { return banner_; }
    // To log in with; or references to the vault in the directory below.
    [[nodiscard]] const QStringList& keyFiles() const { return keyFiles_; }
    [[nodiscard]] const QString& userDirectory() const { return userDirectory_; }

    // From any thread. It ends once nobody holds it, whoever still uses it.
    void add(std::shared_ptr<SshUser> user);
    // Whether it is still there and has room.
    [[nodiscard]] bool takesMore() const { return !lost_ && !full_; }
    [[nodiscard]] bool lost() const { return lost_; }
    void setFull() { full_ = true; } // Until a shell ends.
    // Some servers only have a shell, or hang up on what is not one.
    [[nodiscard]] bool runsCommands() const { return runsCommands_; }
    void setRunsNoCommands() { runsCommands_ = false; }

    // On the loop only, or before it is there on the thread that logs in.
    [[nodiscard]] ssh_session session() const { return session_; }
    [[nodiscard]] SshLoop& loop() const { return *loop_; }
    void join(std::shared_ptr<SshUser> user) { joining_.push_back(std::move(user)); }
    // Servers limit how many there may be at a time.
    [[nodiscard]] int shells() const { return shells_; }
    void addShell() { ++shells_; }
    void removeShell();
    // Of findRemoteSystem().
    struct System {
        bool asked = false;
        bool known = false; // Or found out that nothing tells it.
        QString name;
    };
    [[nodiscard]] System& system() { return system_; }
    // For requests about the connection as a whole, of which libssh can have
    // only one under way. SSH_AGAIN also while that is another user's; one
    // that has asked must go on until there is an answer.
    int askServer(const void* user, const std::function<int()>& request);
    // Who connects to such a port of the server gets through here.
    void addForward(const SshForward& forward) { fromServer_.push_back(forward); }
    void removeForward(const SshForward& forward);
    // Those of the configuration. From any thread.
    void stopForwards();
    // What programs on the server may use of this computer, where the
    // configuration wants that.
    struct Lends {
        QString agent; // Where the one with the keys listens; empty: none.
        QByteArray x11Cookie; // Made up, for the server to name; empty: no X11.
        bool x11Trusted = false;
        bool x11Missing = false; // It is wanted, but there is no X server.
    };
    // Before serve().
    void prepareLends();
    // For a shell, which has to tell the server. Nobody gets in before.
    const Lends& lend();
    void keep(std::shared_ptr<X11Server> server) { x11_ = std::move(server); }
    [[nodiscard]] QString lastError() const;
    // To be called often while a lot is sent.
    void fitSendBuffer();
    // Repeats a call of libssh for as long as it returns `again`. Not on the loop.
    int wait(const std::function<int()>& call, int again, const std::stop_token& stop) const;
    // As Login::waitForAnswer(), noticing when the server does not wait that long.
    std::optional<SshAnswer> ask(const Login& login, const SshQuestion& question);

    // For the loop. Returns how long it may wait at most for the next one.
    QDeadlineTimer takeTurn();
    // Changes with whatever comes from the server, its end included.
    [[nodiscard]] uint64_t arrived() const;

private:
    struct End {
        void operator()(SshConnection* connection) const;
    };

    // `again` is set when it only failed because the user took too long.
    static std::shared_ptr<SshConnection> openOnce(const SshTarget& target, const SshConfig& config, const Login& login,
                                                   bool forwards, SshError* error, bool* declined, bool* again);
    SshConnection() = default;
    ~SshConnection();
    void configure(const SshTarget& target, const Login& login);
    Socket connectSocket(const SshTarget& target, const Login& login, SshError* error);
    Socket connectDirectly(const SshTarget& target, const Login& login, SshError* error);
    Socket connectThrough(const SshTarget& jump, const Login& login, SshError* error);
    bool handshake(const Login& login, SshError* error);
    bool checkHostKey(const Login& login, QString* error, bool* declined);
    bool askToTrust(const Login& login, const QString& fingerprint);
    void takeForwardedClients();
    // Of an option like IdentityAgent. Empty for none.
    [[nodiscard]] QString agentAt(const QString& written) const;
    bool startForwards(const Login& login, QString* error);
    void checkThatItAnswers();

    ssh_session session_ = nullptr;
    SshConfig config_;
    QStringList knownHosts_; // Files; new ones go into the first.
    QStringList keyFiles_;
    QString userDirectory_;
    QString name_; // user@host, for questions and messages.
    QString banner_;
    std::shared_ptr<SshConnection> via_;
    std::optional<CommandSocket> command_; // Of ProxyCommand.
    bool local_ = false; // The server is this computer, or what a port of it leads to.
    bool outwaited_ = false; // The server hung up while the user was asked.
    std::atomic<bool> lost_ = false;
    std::atomic<bool> full_ = false;
    std::atomic<bool> runsCommands_ = true;
    std::vector<SshForward> fromServer_;
    Lends lends_;
    const QByteArray agentSession_ = QUuid::createUuid().toRfc4122(); // libssh does not tell the real one.
    bool lent_ = false;
    QDeadlineTimer x11Until_{QDeadlineTimer::Forever};
    std::shared_ptr<X11Server> x11_; // Once a program has used it.
    const std::shared_ptr<SshTraffic> forwarding_ = std::make_shared<SshTraffic>(); // Of the configuration.
    const void* asking_ = nullptr;
    ssh_callbacks_struct callbacks_{};

    // Of the loop.
    SshLoop* loop_ = nullptr;
    std::vector<std::shared_ptr<SshUser>> users_;
    std::vector<std::shared_ptr<SshUser>> joining_; // While the others take their turns.
    int shells_ = 0;
    System system_;
    QElapsedTimer sendBufferFits_; // Since it was seen to.
    ssh_counter_struct received_{};
    uint64_t receivedBefore_ = 0; // At the last check.
    int unanswered_ = 0;
    int checkEvery_ = 0; // Seconds; none: never.
    int allowedUnanswered_ = 0;
    QDeadlineTimer nextCheck_{QDeadlineTimer::Forever};
};

} // namespace muxora
