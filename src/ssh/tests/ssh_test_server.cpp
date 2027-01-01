// SPDX-License-Identifier: MIT
#include "ssh_test_server.hpp"

#include "files/local_files.hpp"
#include "common/socket.hpp"

#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QStandardPaths>
#include <QtEndian>

#include <algorithm>
#include <chrono>
#include <libssh/libssh.h>
#include <libssh/callbacks.h>
#include <libssh/server.h>
#ifndef WITH_SERVER
#define WITH_SERVER
#endif
#include <libssh/sftp.h>
#include <list>
#include <memory>
#include <utility>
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

// What an X11 program sends first, and then "hello".
QByteArray x11Hello(const QByteArray& cookie)
{
    return QByteArray::fromHex("6c000b000000120010000000") + "MIT-MAGIC-COOKIE-1" + QByteArray(2, '\0') + cookie + "hello";
}

void say(ssh_channel channel, const QByteArray& text)
{
    ssh_channel_write(channel, text.constData(), uint32_t(text.size()));
}

using namespace muxora;
using namespace Qt::StringLiterals;

class FileChannel {
public:
    FileChannel(ssh_session session, ssh_channel channel, const SshTestServer::Accepts& accepts, std::atomic<int>& count,
                std::atomic<bool>& silent, const std::atomic<quint64>& silentFrom)
        : channel_(channel), sftp_(sftp_server_new(session, channel)), accepts_(accepts), count_(count), silent_(silent), silentFrom_(silentFrom)
    {
        callbacks_.userdata = this;
        // libssh shows the entire unread buffer. Leave it there for
        // sftp_get_client_message, which waits for a whole packet.
        callbacks_.channel_data_function = [](ssh_session, ssh_channel, void* data, uint32_t length, int stderrData, void* self) {
            if (stderrData)
                return int(length);
            auto& ready = static_cast<FileChannel*>(self)->ready_;
            ready = 0;
            const char* bytes = static_cast<const char*>(data);
            while (length >= 4) {
                const auto size = qFromBigEndian<quint32>(bytes);
                if (size > length - 4)
                    break;
                ++ready;
                bytes += 4 + size;
                length -= 4 + size;
            }
            return 0;
        };
        ssh_callbacks_init(&callbacks_);
        ssh_set_channel_callbacks(channel_, &callbacks_);
    }

    ~FileChannel()
    {
        ssh_remove_channel_callbacks(channel_, &callbacks_);
        sftp_server_free(sftp_);
        count_ -= int(handles_.size());
    }

    void serve()
    {
        while (ready_ > 0) {
            --ready_;
            auto message = sftp_get_client_message(sftp_);
            if (!message) {
                ssh_channel_close(channel_);
                return;
            }
            if (message->type == SSH_FXP_WRITE && message->offset >= silentFrom_)
                silent_ = true;
            else
                answer(message);
            sftp_client_message_free(message);
            if (silent_)
                return;
        }
    }

private:
    struct Handle {
        FilePath path;
        QFile file;
        QList<FileInfo> entries;
    };

    FilePath local(QByteArray name) const
    {
        // Keep ordinary names readable by the test. Escape invalid UTF-8
        // and the escape marker itself on disk only.
        QString path = accepts_.files;
        for (const auto& part : name.split('/')) {
            if (part.isEmpty() || part == ".")
                continue;
            if (part == "..") {
                if (path != accepts_.files)
                    path.truncate(path.lastIndexOf(u'/'));
                continue;
            }
            path += u'/';
            if (!part.isValidUtf8() || part.startsWith('%') || part.contains('\\') || part.contains(':')
                || part.endsWith('.') || part.endsWith(' '))
                path += u'%' + QString::fromLatin1(part.toHex());
            else
                path += QString::fromUtf8(part);
        }
        return LocalFiles::path(path);
    }

    static QByteArray original(const QByteArray& name)
    {
        return name.startsWith('%') ? QByteArray::fromHex(name.mid(1)) : name;
    }

    sftp_attributes_struct attributes(const FileInfo& info, const FilePath& file) const
    {
        sftp_attributes_struct attr{};
        attr.flags = SSH_FILEXFER_ATTR_SIZE | SSH_FILEXFER_ATTR_UIDGID | SSH_FILEXFER_ATTR_PERMISSIONS | SSH_FILEXFER_ATTR_ACMODTIME;
        attr.size = info.size;
        const auto [uid, gid] = owners_.value(file.bytes, {1000u, 1000u});
        attr.uid = uid;
        attr.gid = gid;
        attr.atime = attr.mtime = uint32_t(info.modified.value_or(0));
        const bool directory = info.kind == FileInfo::Kind::Directory;
        attr.permissions = modes_.value(file.bytes, directory ? 0755 : 0644);
        attr.permissions |= directory ? SSH_S_IFDIR : info.kind == FileInfo::Kind::Link ? SSH_S_IFLNK : SSH_S_IFREG;
        return attr;
    }

    void answer(sftp_client_message msg)
    {
        if (accepts_.requests)
            ++*accepts_.requests;
        using Error = FileError::Kind;
        FileError error;
        const auto status = [msg](uint32_t value, const char* text = "") { return sftp_reply_status(msg, value, text); };
        const auto done = [&](bool ok) {
            if (ok)
                return status(SSH_FX_OK);
            const auto text = error.text.toUtf8();
            switch (error.kind) {
            case Error::NotFound: return status(SSH_FX_NO_SUCH_FILE, text.constData());
            case Error::Exists: return status(SSH_FX_FILE_ALREADY_EXISTS, text.constData());
            case Error::Denied: return status(SSH_FX_PERMISSION_DENIED, text.constData());
            case Error::Unsupported: return status(SSH_FX_OP_UNSUPPORTED, text.constData());
            default: return status(SSH_FX_FAILURE, text.constData());
            }
        };
        auto* handle = msg->handle ? static_cast<Handle*>(sftp_handle(sftp_, msg->handle)) : nullptr;
        if (msg->handle && !handle) {
            status(SSH_FX_BAD_MESSAGE);
            return;
        }
        const FilePath file = handle ? handle->path : msg->filename ? local(msg->filename) : FilePath{};
        switch (msg->type) {
        case SSH_FXP_INIT: {
            // libssh's version reply always advertises POSIX rename.
            sftp_->version = 3;
            QByteArray packet;
            QDataStream out(&packet, QIODevice::WriteOnly);
            out << quint32(0) << quint8(SSH_FXP_VERSION) << quint32(3);
            if (accepts_.posixRename)
                out << QByteArray("posix-rename@openssh.com") << QByteArray("1");
            qToBigEndian<quint32>(quint32(packet.size() - 4), packet.data());
            say(channel_, packet);
            break;
        }
        case SSH_FXP_REALPATH:
        case SSH_FXP_READLINK: {
            auto target = msg->type == SSH_FXP_REALPATH ? files_.resolve(file, &error) : files_.linkTarget(file, &error);
            if (!target) {
                done(false);
                break;
            }
            const auto relative = QDir(accepts_.files).relativeFilePath(LocalFiles::native(*target));
            QByteArray name = "/";
            if (relative != u"."_s) {
                auto parts = relative.toUtf8().split('/');
                for (auto& part : parts)
                    part = original(part);
                name += parts.join('/');
            }
            sftp_reply_name(msg, name.constData(), nullptr);
            break;
        }
        case SSH_FXP_OPENDIR:
        case SSH_FXP_OPEN: {
            auto& opened = handles_.emplace_back();
            opened.path = file;
            bool ok;
            if (msg->type == SSH_FXP_OPENDIR) {
                ok = files_.list(file, [&](QList<FileInfo> entries) {
                    opened.entries.append(std::move(entries));
                    return true;
                }, &error);
            } else {
                opened.file.setFileName(LocalFiles::native(file));
                QIODevice::OpenMode mode = QIODevice::Unbuffered;
                mode |= msg->flags & SSH_FXF_WRITE ? QIODevice::ReadWrite : QIODevice::ReadOnly;
                if (!(msg->flags & SSH_FXF_CREAT))
                    mode |= QIODevice::ExistingOnly;
                if (msg->flags & SSH_FXF_EXCL)
                    mode |= QIODevice::NewOnly;
                if (msg->flags & SSH_FXF_TRUNC)
                    mode |= QIODevice::Truncate;
                ok = opened.file.open(mode);
                if (!ok) {
                    if (files_.stat(file, false, &error))
                        error = {msg->flags & SSH_FXF_EXCL ? Error::Exists : Error::Denied, opened.file.errorString()};
                }
            }
            const auto id = ok ? sftp_handle_alloc(sftp_, &opened) : nullptr;
            if (!id) {
                handles_.pop_back();
                done(false);
                break;
            }
            ++count_;
            sftp_reply_handle(msg, id);
            ssh_string_free(id);
            break;
        }
        case SSH_FXP_READDIR:
            if (handle->entries.isEmpty()) {
                status(SSH_FX_EOF);
                break;
            }
            for (int i = 0; i < 16 && !handle->entries.isEmpty(); ++i) {
                auto entry = handle->entries.takeFirst();
                auto attr = attributes(entry, file.child(entry.name));
                const auto name = original(entry.name);
                sftp_reply_names_add(msg, name.constData(), name.constData(), &attr);
            }
            sftp_reply_names(msg);
            break;
        case SSH_FXP_STAT:
        case SSH_FXP_LSTAT:
        case SSH_FXP_FSTAT: {
            auto info = files_.stat(file, msg->type != SSH_FXP_LSTAT, &error);
            if (!info) {
                done(false);
                break;
            }
            auto attr = attributes(*info, file);
            if (handle && handle->file.isOpen())
                attr.size = handle->file.size();
            sftp_reply_attr(msg, &attr);
            break;
        }
        case SSH_FXP_SETSTAT:
        case SSH_FXP_FSETSTAT: {
            const auto attr = msg->attr;
            bool ok = files_.stat(file, true, &error).has_value();
            if (ok && (attr->flags & SSH_FILEXFER_ATTR_SIZE))
                ok = handle ? handle->file.resize(attr->size) : QFile::resize(LocalFiles::native(file), attr->size);
            if (ok && (attr->flags & SSH_FILEXFER_ATTR_ACMODTIME))
                ok = files_.setModified(file, attr->mtime, &error);
            if (ok && (attr->flags & SSH_FILEXFER_ATTR_PERMISSIONS))
                modes_[file.bytes] = attr->permissions & 07777;
            if (ok && (attr->flags & SSH_FILEXFER_ATTR_UIDGID))
                owners_[file.bytes] = {attr->uid, attr->gid};
            done(ok);
            break;
        }
        case SSH_FXP_READ: {
            QByteArray data(msg->len, Qt::Uninitialized);
            const auto n = handle->file.seek(msg->offset) ? handle->file.read(data.data(), data.size()) : -1;
            if (n > 0)
                sftp_reply_data(msg, data.constData(), int(n));
            else
                status(n == 0 ? SSH_FX_EOF : SSH_FX_FAILURE);
            break;
        }
        case SSH_FXP_WRITE: {
            const auto size = qint64(ssh_string_len(msg->data));
            done(handle->file.seek(msg->offset)
                 && handle->file.write(static_cast<const char*>(ssh_string_data(msg->data)), size) == size);
            break;
        }
        case SSH_FXP_CLOSE:
            sftp_handle_remove(sftp_, handle);
            handles_.remove_if([handle](const Handle& item) { return &item == handle; });
            --count_;
            status(SSH_FX_OK);
            break;
        case SSH_FXP_MKDIR:
            done(files_.makeDirectory(file, &error));
            break;
        case SSH_FXP_RMDIR:
        case SSH_FXP_REMOVE:
            if (files_.remove(file, msg->type == SSH_FXP_RMDIR, &error)) {
                modes_.remove(file.bytes);
                owners_.remove(file.bytes);
                status(SSH_FX_OK);
            } else {
                done(false);
            }
            break;
        case SSH_FXP_SYMLINK:
            done(files_.makeLink(file, local(sftp_client_message_get_data(msg)), &error));
            break;
        case SSH_FXP_EXTENDED:
        case SSH_FXP_RENAME: {
            const bool replace = msg->type == SSH_FXP_EXTENDED;
            if (replace && (!accepts_.posixRename || QByteArray(msg->submessage) != "posix-rename@openssh.com")) {
                status(SSH_FX_OP_UNSUPPORTED);
                break;
            }
            const auto to = local(sftp_client_message_get_data(msg));
            if (files_.rename(file, to, replace, &error)) {
                modes_.remove(to.bytes);
                if (modes_.contains(file.bytes))
                    modes_[to.bytes] = modes_.take(file.bytes);
                owners_.remove(to.bytes);
                if (owners_.contains(file.bytes))
                    owners_[to.bytes] = owners_.take(file.bytes);
                status(SSH_FX_OK);
            } else {
                done(false);
            }
            break;
        }
        default:
            status(SSH_FX_OP_UNSUPPORTED);
        }
    }

    ssh_channel channel_;
    sftp_session sftp_;
    const SshTestServer::Accepts& accepts_;
    std::atomic<int>& count_;
    std::atomic<bool>& silent_;
    const std::atomic<quint64>& silentFrom_;
    ssh_channel_callbacks_struct callbacks_{};
    int ready_ = 0;
    LocalFiles files_;
    std::list<Handle> handles_;
    QHash<QByteArray, quint32> modes_;
    QHash<QByteArray, std::pair<quint32, quint32>> owners_;
};

} // namespace

QString SshTestServer::shellProgram()
{
#ifdef Q_OS_WIN
    QProcess git;
    git.start(u"git"_s, {u"--exec-path"_s});
    if (git.waitForFinished() && git.exitCode() == 0) {
        const QDir commands(QString::fromUtf8(git.readAllStandardOutput()).trimmed());
        const QString sh = QDir::cleanPath(commands.filePath(u"../../../usr/bin/sh.exe"_s));
        if (QFile::exists(sh))
            return sh;
    }
    return QStandardPaths::findExecutable(u"sh"_s);
#else
    return QStandardPaths::findExecutable(u"/bin/sh"_s);
#endif
}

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
                if (!loggedIn_ && givenUp_ != server_.givenUp_)
                    break;
                if (frozen_) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
                    continue;
                }
                ssh_event_dopoll(event, forwards_.empty() ? pollMs : 1);
                std::erase_if(shells_, [this](Shell& shell) {
                    if (run(shell))
                        return false;
                    --server_.shells_;
                    return true;
                });
                std::erase_if(forwards_, [](Forward& forward) { return !move(forward); });
                pass();
                for (const Caller& caller : callers_) {
                    char bytes[4096];
                    if (const int count = ssh_channel_read_nonblocking(caller.channel, bytes, sizeof(bytes), 0); count > 0)
                        say(caller.shell, "answer " + QByteArray(bytes, count) + "\r\n");
                }
                std::erase_if(callers_, [](const Caller& caller) {
                    const bool over = ssh_channel_is_closed(caller.channel) || ssh_channel_is_eof(caller.channel);
                    if (over)
                        ssh_channel_free(caller.channel);
                    return over;
                });
            }
            ssh_event_remove_session(event, session_);
            ssh_event_free(event);
        }
        server_.shells_ -= int(shells_.size());
        shells_.clear();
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
        std::unique_ptr<FileChannel> files;
        std::unique_ptr<QProcess> process;
    };
    struct Forward {
        ssh_channel channel;
        muxora::Socket target;
        QByteArray unwritten;
        bool ended = false;
    };

    bool loggedIn_ = false;

    // Connected to the client, for a shell.
    struct Caller {
        ssh_channel channel;
        ssh_channel shell;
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
            ++server_.authRequests_;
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
                loggedIn_ = true;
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
                ++server_.shells_;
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
        case SSH_CHANNEL_REQUEST_X11:
            cookie_ = ssh_message_channel_request_x11_auth_cookie(message);
            break;
        case SSH_CHANNEL_REQUEST_SHELL:
            say(shell.channel, "welcome\r\n"); // As early as a server may.
            shell.running = true;
            break;
        case SSH_CHANNEL_REQUEST_SUBSYSTEM:
            if (accepts_.files.isEmpty() || QByteArray(ssh_message_channel_request_subsystem(message)) != "sftp")
                return false;
            shell.files = std::make_unique<FileChannel>(session_, shell.channel, accepts_, server_.filesOpen_, server_.silent_, server_.silentFrom_);
            break;
        case SSH_CHANNEL_REQUEST_EXEC:
            if (accepts_.execRequests)
                ++*accepts_.execRequests;
            if (accepts_.answerExec) {
                if (const auto reply = accepts_.answerExec(ssh_message_channel_request_command(message))) {
                    ssh_message_channel_request_reply_success(message);
                    if (!reply->isEmpty())
                        say(shell.channel, *reply);
                    end(shell, 0);
                    return true;
                }
            }
            if (!accepts_.shellDirectory.isEmpty()) {
                if (server_.silent_)
                    return true;
                static const QString sh = shellProgram();
                QProcessEnvironment env;
                env.insert(u"HOME"_s, accepts_.shellDirectory);
                env.insert(u"HISTFILE"_s, u"/dev/null"_s);
#ifdef Q_OS_WIN
                env.insert(u"PATH"_s, QFileInfo(sh).absolutePath());
#else
                env.insert(u"PATH"_s, u"/usr/bin:/bin"_s);
#endif
                env.insert(u"LANG"_s, u"C.UTF-8"_s);
                shell.process = std::make_unique<QProcess>();
                shell.process->setProcessEnvironment(env);
                shell.process->setWorkingDirectory(accepts_.shellDirectory);
                shell.process->start(sh, {u"-c"_s, QString::fromUtf8(ssh_message_channel_request_command(message))});
                if (!shell.process->waitForStarted()) {
                    shell.process.reset();
                    return false;
                }
                break;
            }
            if (!accepts_.files.isEmpty() && accepts_.commands != Commands::Run
                && QByteArray(ssh_message_channel_request_command(message)) == "sftp-server") {
                shell.files = std::make_unique<FileChannel>(session_, shell.channel, accepts_, server_.filesOpen_, server_.silent_, server_.silentFrom_);
                break;
            }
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
        if (shell.process && !ssh_channel_is_closed(shell.channel)) {
            QProcess& process = *shell.process;
            char bytes[64 * 1024];
            bool came = false;
            while (process.bytesToWrite() < qint64(sizeof(bytes))) {
                const int n = ssh_channel_read_nonblocking(shell.channel, bytes, sizeof(bytes), 0);
                if (n <= 0)
                    break;
                process.write(bytes, n);
                came = true;
            }
            if (ssh_channel_is_eof(shell.channel))
                process.closeWriteChannel();
            // Even the shortest wait takes many milliseconds. While data comes
            // for the process, there is more to do than that.
            while (process.bytesAvailable() < qint64(sizeof(bytes)) && process.waitForReadyRead(came ? 0 : 1)) { }
            shell.line += process.readAllStandardOutput();
            const auto diagnostic = process.readAllStandardError();
            if (!diagnostic.isEmpty())
                ssh_channel_write_stderr(shell.channel, diagnostic.constData(), uint32_t(diagnostic.size()));
            if (!shell.line.isEmpty()) {
                const auto size = std::min<qsizetype>(ssh_channel_window_size(shell.channel), shell.line.size());
                if (size > 0) {
                    const int sent = ssh_channel_write(shell.channel, shell.line.constData(), uint32_t(size));
                    if (sent > 0)
                        shell.line.remove(0, sent);
                }
            }
            if (process.state() != QProcess::NotRunning || !shell.line.isEmpty())
                return true;
            end(shell, process.exitStatus() == QProcess::NormalExit ? process.exitCode() : 1);
            shell.process.reset();
        }
        if (ssh_channel_is_closed(shell.channel) || ssh_channel_is_eof(shell.channel)) {
            shell.files.reset();
            ssh_channel_free(shell.channel);
            return false;
        }
        if (shell.files) {
            if (!server_.silent_)
                shell.files->serve();
            return true;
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
        } else if (command == "cookie") {
            say(shell.channel, "cookie " + cookie_ + "\r\n");
        } else if (command == "agent" || command.startsWith("x11 ")) {
            const ssh_channel channel = ssh_channel_new(session_);
            const bool agent = command == "agent";
            if ((agent ? ssh_channel_open_auth_agent(channel) : ssh_channel_open_x11(channel, "127.0.0.1", 1)) == SSH_OK) {
                say(channel, agent ? QByteArray("hello") : x11Hello(QByteArray::fromHex(command.mid(4))));
                callers_.push_back({channel, shell.channel});
            } else {
                say(shell.channel, "refused\r\n");
                ssh_channel_free(channel);
            }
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
    const int givenUp_ = server_.givenUp_; // When it came.
    const Accepts& accepts_;
    ssh_session session_;
    ssh_callbacks_struct callbacks_{};
    int methods_ = 0;
    bool over_ = false;
    bool frozen_ = false; // Connected, but silent.
    std::list<Shell> shells_; // More may come while one is served.
    std::list<Forward> forwards_;
    std::list<Listening> listening_;
    std::vector<Caller> callers_;
    QByteArray cookie_; // For X11, in hexadecimal digits.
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
    if (!accepts_.banner.isEmpty())
        ssh_bind_options_set(bind_, SSH_BIND_OPTIONS_BANNER, accepts_.banner.constData());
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
