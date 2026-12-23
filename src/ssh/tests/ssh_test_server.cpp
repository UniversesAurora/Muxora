// SPDX-License-Identifier: MIT
#include "ssh_test_server.hpp"

#include "ssh/socket.hpp"

#include <QFile>

#include <algorithm>
#include <chrono>
#include <libssh/libssh.h>
#include <libssh/callbacks.h>
#include <libssh/server.h>
#include <list>
#include <winsock2.h>
#include <ws2tcpip.h>

namespace {

constexpr int slowMs = 300;
constexpr int pollMs = 10;

QByteArray base64(ssh_key key)
{
    char* text = nullptr;
    ssh_pki_export_pubkey_base64(key, &text);
    QByteArray result(text);
    ssh_string_free_char(text);
    return result;
}

void say(ssh_channel channel, const QByteArray& text)
{
    ssh_channel_write(channel, text.constData(), uint32_t(text.size()));
}

} // namespace

// One client, with everything it does at the same time.
class SshTestServer::Connection {
public:
    Connection(SshTestServer& server, ssh_session session) : server_(server), accepts_(server.accepts_), session_(session) {}

    void serve()
    {
        ++server_.open_;
        if (!accepts_.password.isEmpty())
            methods_ |= SSH_AUTH_METHOD_PASSWORD;
        if (!accepts_.publicKey.isEmpty())
            methods_ |= SSH_AUTH_METHOD_PUBLICKEY;
        if (!accepts_.answers.isEmpty())
            methods_ |= SSH_AUTH_METHOD_INTERACTIVE;
        ssh_set_auth_methods(session_, methods_);
        ssh_set_message_callback(session_, [](ssh_session, ssh_message message, void* self) {
            return static_cast<Connection*>(self)->answer(message) ? 0 : 1;
        }, this);
        // The function above does not get to see every global request.
        callbacks_.userdata = this;
        callbacks_.global_request_function = [](ssh_session, ssh_message message, void* self) {
            if (!static_cast<Connection*>(self)->answer(message))
                ssh_message_reply_default(message);
        };
        ssh_callbacks_init(&callbacks_);
        ssh_set_callbacks(session_, &callbacks_);
        if (ssh_handle_key_exchange(session_) == SSH_OK) {
            const ssh_event event = ssh_event_new();
            ssh_event_add_session(event, session_);
            while (ssh_is_connected(session_) && !over_ && !server_.stopping_) {
                if (frozen_) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
                    continue;
                }
                ssh_event_dopoll(event, forwards_.empty() ? pollMs : 1);
                std::erase_if(shells_, [this](Shell& shell) { return !run(shell); });
                std::erase_if(forwards_, [](Forward& forward) { return !move(forward); });
                pass();
            }
            ssh_event_remove_session(event, session_);
            ssh_event_free(event);
        }
        ssh_disconnect(session_);
        ssh_free(session_);
        --server_.open_;
    }

private:
    struct Shell {
        ssh_channel channel;
        int columns = 0;
        int rows = 0;
        bool resized = false;
        bool running = false;
        QByteArrayList environment;
        QByteArray line;
    };
    struct Forward {
        ssh_channel channel;
        muxora::Socket target;
        QByteArray unwritten;
        bool ended = false;
    };

    struct Listening {
        QByteArray address;
        int port;
        std::vector<muxora::Socket> sockets;
    };

    // False for the usual answer, which is no.
    bool answer(ssh_message message)
    {
        const int subtype = ssh_message_subtype(message);
        switch (ssh_message_type(message)) {
        case SSH_REQUEST_AUTH:
            if (subtype == SSH_AUTH_METHOD_INTERACTIVE && !accepts_.answers.isEmpty() && !ssh_message_auth_kbdint_is_response(message)) {
                const char* prompts[] = {"Name of the dog: ", "Code: "};
                const char* password[] = {"(me@server) Password: "}; // As OpenSSH does with PAM.
                char echo[] = {1, 0};
                if (accepts_.answers.size() == 1)
                    ssh_message_auth_interactive_request(message, "", "", 1, password, echo + 1);
                else
                    ssh_message_auth_interactive_request(message, "Two questions", "Answer them.", 2, prompts, echo);
                return true;
            }
            if (authenticate(message)) {
                ++server_.logins_;
                ssh_message_auth_reply_success(message, 0);
                return true;
            }
            // The key was answered already when its signature is still to come.
            if (subtype == SSH_AUTH_METHOD_PUBLICKEY && base64(ssh_message_auth_pubkey(message)) == accepts_.publicKey)
                return true;
            ssh_message_auth_set_methods(message, methods_);
            return false;
        case SSH_REQUEST_CHANNEL_OPEN:
            if (subtype == SSH_CHANNEL_SESSION && (accepts_.shells == 0 || int(shells_.size()) < accepts_.shells)) {
                shells_.push_back({ssh_message_channel_request_open_reply_accept(message)});
                return true;
            }
            return subtype == SSH_CHANNEL_DIRECT_TCPIP && connect(message);
        case SSH_REQUEST_CHANNEL: {
            const ssh_channel channel = ssh_message_channel_request_channel(message);
            const auto shell = std::ranges::find(shells_, channel, &Shell::channel);
            return shell != shells_.end() && answer(message, *shell);
        }
        case SSH_REQUEST_GLOBAL:
            if (subtype == SSH_GLOBAL_REQUEST_CANCEL_TCPIP_FORWARD) {
                std::erase_if(listening_, [message](const Listening& listening) {
                    return listening.port == ssh_message_global_request_port(message);
                });
                ssh_message_global_request_reply_success(message, 0);
                return true;
            }
            if (subtype == SSH_GLOBAL_REQUEST_KEEPALIVE) {
                ++server_.checks_;
                std::this_thread::sleep_for(std::chrono::milliseconds(slowMs));
            }
            return subtype == SSH_GLOBAL_REQUEST_TCPIP_FORWARD && listen(message);
        default:
            return false;
        }
    }

    bool authenticate(ssh_message message)
    {
        switch (ssh_message_subtype(message)) {
        case SSH_AUTH_METHOD_PASSWORD:
            return !accepts_.password.isEmpty() && accepts_.password == ssh_message_auth_password(message);
        case SSH_AUTH_METHOD_PUBLICKEY:
            if (accepts_.publicKey.isEmpty() || base64(ssh_message_auth_pubkey(message)) != accepts_.publicKey)
                return false;
            if (ssh_message_auth_publickey_state(message) == SSH_PUBLICKEY_STATE_VALID)
                return true;
            ssh_message_auth_reply_pk_ok_simple(message);
            return false;
        case SSH_AUTH_METHOD_INTERACTIVE: {
            QStringList answers;
            for (int i = 0; i < ssh_userauth_kbdint_getnanswers(session_); ++i)
                answers << QString::fromUtf8(ssh_userauth_kbdint_getanswer(session_, uint(i)));
            return !accepts_.answers.isEmpty() && answers == accepts_.answers;
        }
        default:
            return false;
        }
    }

    bool answer(ssh_message message, Shell& shell)
    {
        switch (ssh_message_subtype(message)) {
        case SSH_CHANNEL_REQUEST_PTY:
        case SSH_CHANNEL_REQUEST_WINDOW_CHANGE:
            shell.columns = ssh_message_channel_request_pty_width(message);
            shell.rows = ssh_message_channel_request_pty_height(message);
            shell.resized = true;
            if (const char* type = ssh_message_channel_request_pty_term(message))
                shell.environment << QByteArray("TERM=") + type;
            break;
        case SSH_CHANNEL_REQUEST_ENV: {
            const QByteArray name = ssh_message_channel_request_env_name(message);
            if (name == "REFUSED")
                return false;
            shell.environment << name + '=' + ssh_message_channel_request_env_value(message);
            break;
        }
        case SSH_CHANNEL_REQUEST_SHELL:
            say(shell.channel, "welcome\r\n"); // As early as a server may.
            shell.running = true;
            break;
        case SSH_CHANNEL_REQUEST_EXEC:
            if (accepts_.commands == Commands::Refuse)
                return false;
            if (accepts_.commands == Commands::HangUp) {
                over_ = true;
                return true;
            }
            if (accepts_.commands == Commands::Fail) {
                ssh_message_channel_request_reply_success(message);
                say(shell.channel, "not recognized\r\n");
                end(shell, 1);
                return true;
            }
            say(shell.channel, ssh_message_channel_request_command(message) + QByteArray("\x1b]muxora\x1b\\")); // Our own mark.
            shell.running = true;
            break;
        default:
            return false;
        }
        ssh_message_channel_request_reply_success(message);
        return true;
    }

    static void end(const Shell& shell, int code)
    {
        ssh_channel_request_send_exit_status(shell.channel, code);
        ssh_channel_send_eof(shell.channel);
        ssh_channel_close(shell.channel);
    }

    // False once it has ended.
    bool run(Shell& shell)
    {
        if (ssh_channel_is_closed(shell.channel) || ssh_channel_is_eof(shell.channel)) {
            ssh_channel_free(shell.channel);
            return false;
        }
        if (!shell.running)
            return true;
        if (std::exchange(shell.resized, false))
            say(shell.channel, "size " + QByteArray::number(shell.columns) + 'x' + QByteArray::number(shell.rows) + "\r\n");
        char bytes[4096];
        for (int count; (count = ssh_channel_read_nonblocking(shell.channel, bytes, sizeof(bytes), 0)) > 0;) {
            qsizetype from = shell.line.size();
            shell.line.append(bytes, count);
            for (qsizetype end; (end = shell.line.indexOf('\r', std::exchange(from, 0))) >= 0; shell.line.remove(0, end + 1))
                obey(shell, shell.line.left(end));
        }
        return true;
    }

    void obey(const Shell& shell, const QByteArray& command)
    {
        if (command.startsWith("exit ")) {
            end(shell, command.mid(5).toInt());
        } else if (command.startsWith("report ")) {
            say(shell.channel, "\x1b]7;file://server" + command.mid(7) + "\x1b\\");
        } else if (command == "env") {
            say(shell.channel, "env " + shell.environment.join(' ') + "\r\n");
        } else if (command == "drop") {
            shutdown(ssh_get_fd(session_), SD_BOTH);
        } else if (command == "freeze") {
            frozen_ = true;
        } else if (command.startsWith("flood ")) {
            const QByteArray block(32 * 1024, 'x');
            for (int left = command.mid(6).toInt(); left > 0; left -= int(block.size()))
                say(shell.channel, block);
            say(shell.channel, "\r\ndone\r\n");
        } else {
            say(shell.channel, command.size() > 1000 ? QByteArray::number(command.size()) + "\r\n" : '[' + command + "]\r\n");
        }
    }

    bool connect(ssh_message message)
    {
        QString error;
        muxora::Socket target = muxora::connectTcp(QString::fromUtf8(ssh_message_channel_request_open_destination(message)),
                                                   ssh_message_channel_request_open_destination_port(message), {}, {}, &error);
        if (!target)
            return false;
        ++server_.forwards_;
        forwards_.push_back({ssh_message_channel_request_open_reply_accept(message), std::move(target)});
        return true;
    }

    bool listen(ssh_message message)
    {
        const QByteArray address = ssh_message_global_request_address(message);
        const int port = ssh_message_global_request_port(message);
        QString error;
        auto sockets = muxora::listenAt(address == "localhost" ? QString() : QString::fromUtf8(address), port, &error);
        if (sockets.empty())
            return false;
        listening_.push_back({address, port, std::move(sockets)});
        ssh_message_global_request_reply_success(message, uint16_t(port));
        return true;
    }

    void pass()
    {
        struct Client {
            QByteArray address;
            int port;
            muxora::Socket socket;
        };
        std::vector<Client> clients;
        for (const Listening& listening : listening_) {
            for (const muxora::Socket& socket : listening.sockets) {
                if (muxora::Socket client = muxora::acceptFrom(socket.get()))
                    clients.push_back({listening.address, listening.port, std::move(client)});
            }
        }
        // Waits for the answer, and may be told meanwhile to listen no more.
        for (Client& client : clients) {
            const ssh_channel channel = ssh_channel_new(session_);
            if (ssh_channel_open_reverse_forward(channel, client.address, client.port, "127.0.0.1", 1) == SSH_OK)
                forwards_.push_back({channel, std::move(client.socket)});
            else
                ssh_channel_free(channel);
        }
    }

    // False once it is over.
    static bool move(Forward& forward)
    {
        static thread_local char bytes[256 * 1024]; // Much at a time, since each wait takes a while.
        if (forward.unwritten.isEmpty()) {
            const int count = ssh_channel_read_nonblocking(forward.channel, bytes, sizeof(bytes), 0);
            forward.unwritten = QByteArray(bytes, std::max(count, 0));
            if (forward.unwritten.isEmpty() && ssh_channel_is_eof(forward.channel))
                muxora::endWriting(forward.target.get());
        }
        forward.unwritten.remove(0, muxora::writeSocket(forward.target.get(), forward.unwritten.constData(), int(forward.unwritten.size())).bytes);
        if (!forward.ended) {
            const muxora::Moved moved = muxora::readSocket(forward.target.get(), bytes, sizeof(bytes));
            if (moved.bytes > 0)
                ssh_channel_write(forward.channel, bytes, uint32_t(moved.bytes));
            else if ((forward.ended = moved.over))
                ssh_channel_send_eof(forward.channel);
        }
        if (!ssh_channel_is_closed(forward.channel) && !(forward.ended && ssh_channel_is_eof(forward.channel)))
            return true;
        ssh_channel_free(forward.channel);
        return false;
    }

    SshTestServer& server_;
    const Accepts& accepts_;
    ssh_session session_;
    ssh_callbacks_struct callbacks_{};
    int methods_ = 0;
    bool over_ = false;
    bool frozen_ = false; // Connected, but silent.
    std::list<Shell> shells_; // More may come while one is served.
    std::list<Forward> forwards_;
    std::list<Listening> listening_;
};

SshTestServer::SshTestServer(const QString& hostKeyFile, const Accepts& accepts)
    : accepts_(accepts)
    , bind_(ssh_bind_new())
{
    const QByteArray file = hostKeyFile.toLocal8Bit();
    if (!QFile::exists(hostKeyFile)) {
        ssh_key key = nullptr;
        ssh_pki_generate(SSH_KEYTYPE_ED25519, 0, &key);
        ssh_pki_export_privkey_file(key, nullptr, nullptr, nullptr, file.constData());
        ssh_key_free(key);
    }
    const bool configured = false;
    ssh_bind_options_set(bind_, SSH_BIND_OPTIONS_PROCESS_CONFIG, &configured);
    ssh_bind_options_set(bind_, SSH_BIND_OPTIONS_HOSTKEY, file.constData());
    // libssh lets only ten wait, and Windows hangs up on the others.
    const SOCKET listening = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    auto* name = reinterpret_cast<sockaddr*>(&address);
    if (bind(listening, name, size) != 0 || listen(listening, SOMAXCONN) != 0 || getsockname(listening, name, &size) != 0)
        qFatal("The test server does not listen: %d", WSAGetLastError());
    ssh_bind_set_fd(bind_, listening);
    if (ssh_bind_listen(bind_) != SSH_OK)
        qFatal("The test server does not start: %s", ssh_get_error(bind_));
    port_ = ntohs(address.sin_port);
    listener_ = std::thread([this] {
        while (!stopping_) {
            WSAPOLLFD state{ssh_bind_get_fd(bind_), POLLIN, 0};
            if (WSAPoll(&state, 1, pollMs) <= 0)
                continue;
            ssh_session session = ssh_new();
            if (ssh_bind_accept(bind_, session) == SSH_OK && !accepts_.nobody)
                connections_.emplace_back([this, session] { Connection(*this, session).serve(); });
            else
                ssh_free(session);
        }
    });
}

SshTestServer::~SshTestServer()
{
    stopping_ = true;
    listener_.join();
    for (std::thread& connection : connections_)
        connection.join();
    ssh_bind_free(bind_);
}
