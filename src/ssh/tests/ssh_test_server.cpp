// SPDX-License-Identifier: MIT
#include "ssh_test_server.hpp"

#include "ssh/socket.hpp"

#include <QFile>

#include <libssh/libssh.h>
#include <libssh/server.h>
#include <winsock2.h>
#include <ws2tcpip.h>

namespace {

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
                connections_.emplace_back([this, session] { serve(session); });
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

bool SshTestServer::authenticate(ssh_message message)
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
    default:
        return false;
    }
}

void SshTestServer::serve(ssh_session session)
{
    int methods = 0;
    if (!accepts_.password.isEmpty())
        methods |= SSH_AUTH_METHOD_PASSWORD;
    if (!accepts_.publicKey.isEmpty())
        methods |= SSH_AUTH_METHOD_PUBLICKEY;
    if (!accepts_.answers.isEmpty())
        methods |= SSH_AUTH_METHOD_INTERACTIVE;
    ssh_set_auth_methods(session, methods);

    Screen screen;
    const auto answer = [&](ssh_message message) {
        const int type = ssh_message_type(message);
        const int subtype = ssh_message_subtype(message);
        if (type == SSH_REQUEST_AUTH && subtype == SSH_AUTH_METHOD_INTERACTIVE && !accepts_.answers.isEmpty()) {
            if (!ssh_message_auth_kbdint_is_response(message)) {
                const char* prompts[] = {"Name of the dog: ", "Code: "};
                char echo[] = {1, 0};
                ssh_message_auth_interactive_request(message, "Two questions", "Answer them.", 2, prompts, echo);
                return;
            }
            QStringList answers;
            for (int i = 0; i < ssh_userauth_kbdint_getnanswers(session); ++i)
                answers << QString::fromUtf8(ssh_userauth_kbdint_getanswer(session, uint(i)));
            if (answers == accepts_.answers) {
                ++logins_;
                ssh_message_auth_reply_success(message, 0);
                return;
            }
        } else if (type == SSH_REQUEST_AUTH) {
            if (authenticate(message)) {
                ++logins_;
                ssh_message_auth_reply_success(message, 0);
                return;
            }
            // The key was answered already when its signature is still to come.
            if (subtype == SSH_AUTH_METHOD_PUBLICKEY && base64(ssh_message_auth_pubkey(message)) == accepts_.publicKey)
                return;
            ssh_message_auth_set_methods(message, methods);
        } else if (type == SSH_REQUEST_CHANNEL
                   && (subtype == SSH_CHANNEL_REQUEST_PTY || subtype == SSH_CHANNEL_REQUEST_WINDOW_CHANGE)) {
            screen = {ssh_message_channel_request_pty_width(message), ssh_message_channel_request_pty_height(message), true};
            ssh_message_channel_request_reply_success(message);
            return;
        }
        ssh_message_reply_default(message);
    };

    if (ssh_handle_key_exchange(session) == SSH_OK) {
        ssh_channel channel = nullptr;
        while (ssh_message message = stopping_ ? nullptr : ssh_message_get(session)) {
            const int type = ssh_message_type(message);
            const int subtype = ssh_message_subtype(message);
            if (type == SSH_REQUEST_CHANNEL_OPEN && subtype == SSH_CHANNEL_SESSION) {
                channel = ssh_message_channel_request_open_reply_accept(message);
            } else if (type == SSH_REQUEST_CHANNEL_OPEN && subtype == SSH_CHANNEL_DIRECT_TCPIP) {
                const QString host = QString::fromUtf8(ssh_message_channel_request_open_destination(message));
                const int port = ssh_message_channel_request_open_destination_port(message);
                forward(session, ssh_message_channel_request_open_reply_accept(message), host, port);
                ssh_message_free(message);
                break;
            } else if (type == SSH_REQUEST_CHANNEL && subtype == SSH_CHANNEL_REQUEST_EXEC && accepts_.commands == Commands::HangUp) {
                ssh_message_free(message);
                break;
            } else if (type == SSH_REQUEST_CHANNEL && subtype == SSH_CHANNEL_REQUEST_EXEC && accepts_.commands == Commands::Fail) {
                ssh_message_channel_request_reply_success(message);
                say(channel, "not recognized\r\n");
                ssh_channel_request_send_exit_status(channel, 1);
                ssh_channel_send_eof(channel);
                ssh_channel_close(channel);
            } else if (type == SSH_REQUEST_CHANNEL
                       && (subtype == SSH_CHANNEL_REQUEST_SHELL
                           || (subtype == SSH_CHANNEL_REQUEST_EXEC && accepts_.commands == Commands::Run))) {
                // As early as a server may.
                say(channel, subtype == SSH_CHANNEL_REQUEST_SHELL ? "welcome\r\n" : ssh_message_channel_request_command(message));
                ssh_message_channel_request_reply_success(message);
                ssh_message_free(message);
                static thread_local const decltype(answer)* current;
                current = &answer;
                ssh_set_message_callback(session, [](ssh_session, ssh_message later, void*) {
                    (*current)(later);
                    return 0;
                }, nullptr);
                runShell(session, channel, screen);
                break;
            } else {
                answer(message);
            }
            ssh_message_free(message);
        }
    }
    ssh_disconnect(session);
    ssh_free(session);
}

void SshTestServer::runShell(ssh_session session, ssh_channel channel, Screen& screen)
{
    QByteArray line;
    while (ssh_channel_is_open(channel) && !ssh_channel_is_eof(channel) && !stopping_) {
        if (std::exchange(screen.changed, false))
            say(channel, "size " + QByteArray::number(screen.columns) + 'x' + QByteArray::number(screen.rows) + "\r\n");
        char bytes[4096];
        const int count = ssh_channel_read_timeout(channel, bytes, sizeof(bytes), 0, pollMs);
        if (count == SSH_ERROR)
            return;
        qsizetype from = line.size();
        line.append(bytes, std::max(count, 0));
        for (qsizetype end; (end = line.indexOf('\r', std::exchange(from, 0))) >= 0; line.remove(0, end + 1)) {
            const QByteArray command = line.left(end);
            if (command.startsWith("exit ")) {
                ssh_channel_request_send_exit_status(channel, command.mid(5).toInt());
                ssh_channel_send_eof(channel);
                ssh_channel_close(channel);
                return;
            }
            if (command.startsWith("report ")) {
                say(channel, "\x1b]7;file://server" + command.mid(7) + "\x1b\\");
                continue;
            }
            if (command == "drop") {
                shutdown(ssh_get_fd(session), SD_BOTH);
                return;
            }
            if (command.startsWith("flood ")) {
                const QByteArray block(32 * 1024, 'x');
                for (int left = command.mid(6).toInt(); left > 0; left -= int(block.size()))
                    say(channel, block);
                say(channel, "\r\ndone\r\n");
                continue;
            }
            say(channel, command.size() > 1000 ? QByteArray::number(command.size()) + "\r\n" : '[' + command + "]\r\n");
        }
    }
}

void SshTestServer::forward(ssh_session session, ssh_channel channel, const QString& host, int port)
{
    ++forwards_;
    QString error;
    const muxora::Socket target = muxora::connectTcp(host, port, {}, {}, &error);
    if (!target) {
        ssh_channel_close(channel);
        return;
    }
    char bytes[256 * 1024]; // Much at a time, since each wait takes a while.
    while (ssh_is_connected(session) && !ssh_channel_is_eof(channel) && !stopping_) {
        int count = ssh_channel_read_timeout(channel, bytes, sizeof(bytes), 0, 1);
        for (int sent = 0; sent < count;)
            sent += std::max(0, send(target.get(), bytes + sent, count - sent, 0));
        count = recv(target.get(), bytes, sizeof(bytes), 0);
        if (count > 0)
            ssh_channel_write(channel, bytes, uint32_t(count));
        else if (count == 0)
            break;
    }
    ssh_channel_send_eof(channel);
    ssh_channel_close(channel);
    // The connection itself stays for as long as the client wants.
    const ssh_event event = ssh_event_new();
    ssh_event_add_session(event, session);
    while (ssh_is_connected(session) && !stopping_)
        ssh_event_dopoll(event, pollMs);
    ssh_event_remove_session(event, session);
    ssh_event_free(event);
}
