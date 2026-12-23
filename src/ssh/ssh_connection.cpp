#include "ssh_connection.hpp"

#include "ssh_loop.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QRegularExpression>
#include <QScopeGuard>
#include <condition_variable>
#include <cstring>
#include <mutex>

#include <libssh/libssh.h>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int waitMs = 100; // Between looks at whether to stop.
constexpr int handshakeTimeoutMs = 30'000;
constexpr int maxTries = 3;
constexpr int maxDepth = 8;

void startLibrary()
{
    static const bool started = [] {
        // Has libssh turn ProxyJump into an ssh command, from which jumps()
        // reads it: on Windows it can do neither by itself, and it has no
        // way to ask for the value.
        qputenv("OPENSSH_PROXYJUMP", "1");
        return ssh_init() == SSH_OK;
    }();
    Q_UNUSED(started);
}

// The servers named by a ProxyCommand that is a jump in disguise.
std::optional<QStringList> jumps(const QString& command)
{
    // What libssh writes: the first server of the list, and with -J the rest.
    static const QRegularExpression generated(
        uR"(^ssh(?: -l (\S+))?(?: -p (\d+))?(?: -J (\S+))? -W '\[%h\]:%p' (\S+)$)"_s);
    // What people have written since before there was ProxyJump.
    static const QRegularExpression written(uR"(^ssh(?:\.exe)?(?: -q)? -W \[?%h\]?:%p(?: -q)? (\S+)$)"_s);
    if (const auto match = generated.match(command); match.hasMatch()) {
        const SshTarget first{match.captured(4), match.captured(1), match.captured(2).toInt()};
        return QStringList(first.text()) + match.captured(3).split(u',', Qt::SkipEmptyParts);
    }
    if (const auto match = written.match(command); match.hasMatch())
        return QStringList(match.captured(1));
    return std::nullopt;
}

QString text(const char* utf8)
{
    return QString::fromUtf8(utf8);
}

} // namespace

SshConnection::Ptr SshConnection::open(const SshTarget& target, const Login& login, QString* error)
{
    startLibrary();
    Ptr connection = openAt(0, target, login, error);
    if (login.stop.stop_requested())
        return nullptr;
    return connection;
}

SshConnection::Ptr SshConnection::openAt(int depth, const SshTarget& target, const Login& login, QString* error)
{
    Ptr connection(new SshConnection);
    connection->depth_ = depth;
    if (!connection->readConfiguration(target, error))
        return nullptr;
    Socket socket = connection->connectSocket(target, login, error);
    if (!socket)
        return nullptr;
    const auto handle = socket_t(socket.release()); // See ~SshConnection.
    ssh_options_set(connection->session_, SSH_OPTIONS_FD, &handle);
    if (connection->handshake(login, error) && connection->checkHostKey(login, error) && connection->logIn(login, error))
        return connection;
    if (connection->declined_)
        *error = QCoreApplication::translate("Muxora", "The login was cancelled.");
    return nullptr;
}

void SshConnection::End::operator()(SshConnection* connection) const
{
    if (!connection->loop_) {
        delete connection;
        return;
    }
    connection->loop_->post([connection] {
        SshLoop& loop = *connection->loop_;
        loop.remove(*connection);
        connection->endBridge();
        ssh_event_remove_session(loop.event(), connection->session_);
        delete connection;
    });
}

SshConnection::~SshConnection()
{
    // libssh leaves a socket it was given open, unless writing to it failed:
    // then it is closed already and this is none.
    const Socket socket(ssh_get_fd(session_));
    ssh_disconnect(session_);
    ssh_free(session_); // With its channels.
}

QString SshConnection::lastError() const
{
    // What libssh says when the server hangs up depends on the moment, and at
    // the very first it is "No error".
    const QString error = text(ssh_get_error(session_));
    if (error == QString::fromLocal8Bit(strerror(0)) || error.startsWith("Socket error: "_L1))
        return QCoreApplication::translate("Muxora", "The connection to %1 was lost.").arg(name_);
    return error;
}

int SshConnection::wait(const std::function<int()>& call, int again, const std::stop_token& stop) const
{
    for (;;) {
        const int result = call();
        if (result != again)
            return result;
        if (stop.stop_requested())
            return SSH_ERROR;
        waitForSocket(ssh_get_fd(session_), ssh_get_poll_flags(session_) & SSH_WRITE_PENDING, waitMs);
    }
}

QString SshConnection::option(int type) const
{
    char* value = nullptr;
    if (ssh_options_get(session_, ssh_options_e(type), &value) != SSH_OK)
        return {};
    const QString result = text(value);
    ssh_string_free_char(value);
    return result;
}

bool SshConnection::readConfiguration(const SshTarget& target, QString* error)
{
    session_ = ssh_new();
    ssh_set_blocking(session_, 0);
    const auto set = [this](ssh_options_e type, const QString& value) {
        return ssh_options_set(session_, type, value.toUtf8().constData()) == SSH_OK;
    };
    const QString directory = target.directory.isEmpty() ? QDir::homePath() + u"/.ssh"_s : target.directory;
    bool valid = set(SSH_OPTIONS_SSH_DIR, directory) && set(SSH_OPTIONS_HOST, target.host);
    // libssh looks for these two in the home directory whatever it is told.
    if (!target.directory.isEmpty()) {
        keyDirectory_ = target.directory;
        valid = valid && set(SSH_OPTIONS_KNOWNHOSTS, directory + u"/known_hosts"_s);
    }
    const bool process = false; // Not again, from where libssh would look.
    ssh_options_set(session_, SSH_OPTIONS_PROCESS_CONFIG, &process);
    // Like ssh, the first value stays.
    QStringList files{directory + u"/config"_s};
    if (target.directory.isEmpty())
        files << qEnvironmentVariable("ProgramData") + u"/ssh/ssh_config"_s;
    for (const QString& file : std::as_const(files)) {
        if (valid && QFile::exists(file))
            valid = ssh_options_parse_config(session_, file.toUtf8().constData()) == SSH_OK;
    }
    // Turned off, libssh accepts even a key that is not the one it knows.
    const int strict = 1;
    ssh_options_set(session_, SSH_OPTIONS_STRICTHOSTKEYCHECK, &strict);
    // After the configuration, which they override.
    if (!target.user.isEmpty())
        valid = valid && set(SSH_OPTIONS_USER, target.user);
    if (target.port > 0)
        valid = valid && ssh_options_set(session_, SSH_OPTIONS_PORT, &target.port) == SSH_OK;
    if (!valid)
        *error = lastError();
    QString user = option(SSH_OPTIONS_USER);
    if (user.isEmpty()) {
        user = qEnvironmentVariable("USERNAME");
        set(SSH_OPTIONS_USER, user);
    }
    name_ = user + u'@' + target.host;
    return valid;
}

Socket SshConnection::connectSocket(const SshTarget& target, const Login& login, QString* error)
{
    unsigned int port = 22;
    ssh_options_get_port(session_, &port);
    const QString host = option(SSH_OPTIONS_HOST);
    const QString command = option(SSH_OPTIONS_PROXYCOMMAND);
    // Not for libssh to run.
    ssh_options_set(session_, SSH_OPTIONS_PROXYCOMMAND, "none");

    QStringList servers;
    if (target.jumps) {
        servers = *target.jumps;
    } else if (!command.isEmpty() && command != u"none"_s) {
        const auto named = jumps(command);
        if (!named) {
            *error = QCoreApplication::translate("Muxora", "This ProxyCommand is not supported: %1").arg(command);
            return {};
        }
        servers = *named;
    }
    if (servers.isEmpty()) {
        login.progress(QCoreApplication::translate("Muxora", "Connecting to %1…").arg(SshTarget{host, {}, port == 22 ? 0 : int(port)}.text()));
        Socket socket = connectTcp(host, int(port), login.stop, error);
        if (!socket)
            *error = QCoreApplication::translate("Muxora", "Could not connect to %1: %2").arg(host, *error);
        return socket;
    }

    auto jump = SshTarget::parse(servers.takeLast());
    if (!jump || depth_ == maxDepth) {
        *error = QCoreApplication::translate("Muxora", "The servers to go through are not valid.");
        return {};
    }
    jump->directory = target.directory;
    if (!servers.isEmpty())
        jump->jumps = servers;
    return connectThrough(*jump, login, error);
}

Socket SshConnection::connectThrough(SshTarget jump, const Login& login, QString* error)
{
    unsigned int port = 22;
    ssh_options_get_port(session_, &port);
    const QByteArray host = option(SSH_OPTIONS_HOST).toUtf8();
    via_ = openAt(depth_ + 1, jump, login, error);
    if (!via_)
        return {};
    login.progress(QCoreApplication::translate("Muxora", "Connecting to %1 through %2…").arg(text(host), via_->name_));
    ssh_channel channel = ssh_channel_new(via_->session_);
    const auto open = [&] { return ssh_channel_open_forward(channel, host.constData(), int(port), "127.0.0.1", 0); };
    if (via_->wait(open, SSH_AGAIN, login.stop) != SSH_OK) {
        *error = QCoreApplication::translate("Muxora", "Could not connect to %1: %2").arg(text(host), via_->lastError());
        return {};
    }
    auto [ours, theirs] = socketPair();
    via_->bridge(channel, std::move(theirs));
    return std::move(ours);
}

void SshConnection::bridge(ssh_channel_struct* channel, Socket socket)
{
    bridgeSocket_ = std::move(socket);
    toChannel_ = ssh_connector_new(session_);
    ssh_connector_set_in_fd(toChannel_, bridgeSocket_.get());
    ssh_connector_set_out_channel(toChannel_, channel, SSH_CONNECTOR_STDINOUT);
    fromChannel_ = ssh_connector_new(session_);
    ssh_connector_set_in_channel(fromChannel_, channel, SSH_CONNECTOR_STDINOUT);
    ssh_connector_set_out_fd(fromChannel_, bridgeSocket_.get());
    // The one that goes through notices when the socket closes. The end of the
    // channel counts once everything before it has gone through.
    serve([this, channel] {
        if (!ssh_is_connected(session_) || ssh_channel_is_eof(channel))
            endBridge();
    });
}

void SshConnection::endBridge()
{
    for (ssh_connector* connector : {&toChannel_, &fromChannel_}) {
        if (*connector) {
            ssh_event_remove_connector(loop_->event(), *connector);
            ssh_connector_free(std::exchange(*connector, nullptr));
        }
    }
    bridgeSocket_ = {};
}

bool SshConnection::handshake(const Login& login, QString* error)
{
    const QDeadlineTimer deadline(handshakeTimeoutMs);
    const auto step = [&] { return deadline.hasExpired() ? SSH_ERROR : ssh_connect(session_); };
    if (wait(step, SSH_AGAIN, login.stop) == SSH_OK)
        return true;
    *error = deadline.hasExpired() ? QCoreApplication::translate("Muxora", "%1 did not answer.").arg(name_) : lastError();
    return false;
}

bool SshConnection::checkHostKey(const Login& login, QString* error)
{
    ssh_key key = nullptr;
    if (ssh_get_server_publickey(session_, &key) != SSH_OK) {
        *error = lastError();
        return false;
    }
    const auto freeKey = qScopeGuard([&] { ssh_key_free(key); });
    unsigned char* hash = nullptr;
    size_t size = 0;
    ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &size);
    char* written = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, size);
    const QString fingerprint = text(ssh_key_type_to_char(ssh_key_type(key))) + u' ' + text(written);
    ssh_string_free_char(written);
    ssh_clean_pubkey_hash(&hash);

    switch (ssh_session_is_known_server(session_)) {
    case SSH_KNOWN_HOSTS_OK:
        return true;
    case SSH_KNOWN_HOSTS_CHANGED:
    case SSH_KNOWN_HOSTS_OTHER:
        *error = QCoreApplication::translate("Muxora",
                                             "The host key of %1 is not the one it had before. Somebody could be "
                                             "pretending to be this server, so nothing was sent to it.\n"
                                             "The key now: %2\n"
                                             "If you know why it changed, remove the old key from %3 and connect again.")
                     .arg(name_, fingerprint, QDir::toNativeSeparators(option(SSH_OPTIONS_KNOWNHOSTS)));
        return false;
    case SSH_KNOWN_HOSTS_NOT_FOUND:
    case SSH_KNOWN_HOSTS_UNKNOWN: {
        SshQuestion question;
        question.title = QCoreApplication::translate("Muxora", "Trust %1?").arg(name_);
        question.text = QCoreApplication::translate("Muxora",
                                                    "This is the first connection to this server. Its host key is:\n\n"
                                                    "%1\n\n"
                                                    "It is remembered, and you are warned should it ever change.")
                            .arg(fingerprint);
        question.acceptText = QCoreApplication::translate("Muxora", "Trust and connect");
        question.newHost = true;
        if (!askUser(login, question))
            return false;
        if (ssh_session_update_known_hosts(session_) != SSH_OK)
            login.progress(QCoreApplication::translate("Muxora", "The host key could not be saved: %1").arg(lastError()));
        return true;
    }
    case SSH_KNOWN_HOSTS_ERROR:
        break;
    }
    *error = lastError();
    return false;
}

bool SshConnection::logIn(const Login& login, QString* error)
{
    int result = wait([this] { return ssh_userauth_none(session_, nullptr); }, SSH_AUTH_AGAIN, login.stop);
    if (char* banner = ssh_get_issue_banner(session_)) {
        login.progress(text(banner).trimmed());
        ssh_string_free_char(banner);
    }
    bool keysTried = false;
    bool interactiveTried = false;
    int asked = 0;
    while (result != SSH_AUTH_SUCCESS && result != SSH_AUTH_ERROR && !login.stop.stop_requested()) {
        // Another factor starts anew.
        if (result == SSH_AUTH_PARTIAL) {
            asked = 0;
            interactiveTried = false;
        }
        const int methods = ssh_userauth_list(session_, nullptr);
        if ((methods & SSH_AUTH_METHOD_PUBLICKEY) && !keysTried) {
            keysTried = true;
            result = logInWithKeys(login);
        } else if ((methods & SSH_AUTH_METHOD_INTERACTIVE) && asked < maxTries && (!interactiveTried || asked > 0)) {
            // One that asks nothing is not tried twice.
            interactiveTried = true;
            bool askedNow = false;
            result = logInInteractively(login, asked > 0, &askedNow);
            asked += askedNow;
        } else if ((methods & SSH_AUTH_METHOD_PASSWORD) && asked < maxTries) {
            result = logInWithPassword(login, asked > 0);
            ++asked;
        } else {
            *error = QCoreApplication::translate("Muxora", "%1 did not accept the login.").arg(name_);
            return false;
        }
    }
    if (result == SSH_AUTH_SUCCESS)
        return true;
    *error = lastError();
    return false;
}

int SshConnection::logInWithKeys(const Login& login)
{
    int result = wait([this] { return ssh_userauth_agent(session_, nullptr); }, SSH_AUTH_AGAIN, login.stop);
    if (result != SSH_AUTH_DENIED)
        return result;
    // Not ssh_userauth_publickey_auto(): it asks for passphrases of keys the
    // server does not want, and writes missing .pub files.
    QStringList files;
    for (char* file = nullptr; ssh_options_get(session_, SSH_OPTIONS_NEXT_IDENTITY, &file) == SSH_OK;) {
        files << QDir::fromNativeSeparators(text(file));
        ssh_string_free_char(file);
    }
    const QString usual = QDir::homePath() + u"/.ssh/"_s;
    for (QString& file : files) {
        if (!keyDirectory_.isEmpty() && file.startsWith(usual, Qt::CaseInsensitive))
            file = keyDirectory_ + u'/' + file.mid(usual.size());
        for (const QString& certificate : {file + u"-cert.pub"_s, QString()}) {
            result = logInWithKey(login, file, certificate);
            if (result != SSH_AUTH_DENIED)
                return result;
        }
    }
    return result;
}

int SshConnection::logInWithKey(const Login& login, const QString& file, const QString& certificateFile)
{
    ssh_key offered = nullptr;
    ssh_key key = nullptr;
    const auto freeKeys = qScopeGuard([&] {
        ssh_key_free(offered);
        ssh_key_free(key);
    });
    const QByteArray path = file.toUtf8();
    if (!certificateFile.isEmpty()) {
        if (ssh_pki_import_cert_file(certificateFile.toUtf8(), &offered) != SSH_OK)
            return SSH_AUTH_DENIED;
    } else if (ssh_pki_import_pubkey_file(path + ".pub", &offered) != SSH_OK
               && ssh_pki_import_pubkey_file(path, &offered) != SSH_OK) {
        // An encrypted key in an old format does not tell its public part.
        if (!QFile::exists(file) || !(key = readKey(login, file)) || ssh_pki_export_privkey_to_pubkey(key, &offered) != SSH_OK)
            return SSH_AUTH_DENIED;
    }
    const int result =
        wait([&] { return ssh_userauth_try_publickey(session_, nullptr, offered); }, SSH_AUTH_AGAIN, login.stop);
    if (result != SSH_AUTH_SUCCESS)
        return result;
    if (!key && !(key = readKey(login, file)))
        return SSH_AUTH_DENIED;
    if (!certificateFile.isEmpty())
        ssh_pki_copy_cert_to_privkey(offered, key);
    return wait([&] { return ssh_userauth_publickey(session_, nullptr, key); }, SSH_AUTH_AGAIN, login.stop);
}

ssh_key_struct* SshConnection::readKey(const Login& login, const QString& file)
{
    const QByteArray path = file.toUtf8();
    ssh_key key = nullptr;
    // Without a function to ask with, a key that needs a passphrase fails.
    if (ssh_pki_import_privkey_file(path, nullptr, nullptr, nullptr, &key) == SSH_OK)
        return key;
    SshQuestion question;
    question.title = QCoreApplication::translate("Muxora", "Passphrase of a private key");
    question.text = QDir::toNativeSeparators(file);
    question.prompts = {{QCoreApplication::translate("Muxora", "Passphrase")}};
    question.acceptText = QCoreApplication::translate("Muxora", "Log in");
    for (int i = 0; i < maxTries; ++i) {
        const auto answer = askUser(login, question);
        if (!answer) {
            declined_ = false; // There may be other ways to log in.
            return nullptr;
        }
        if (ssh_pki_import_privkey_file(path, answer->first().toUtf8(), nullptr, nullptr, &key) == SSH_OK)
            return key;
        question.text = QDir::toNativeSeparators(file) + u"\n\n"_s
            + QCoreApplication::translate("Muxora", "That was not right. Try again.");
    }
    return nullptr;
}

int SshConnection::logInInteractively(const Login& login, bool repeated, bool* asked)
{
    const auto step = [this] { return ssh_userauth_kbdint(session_, nullptr, nullptr); };
    int result = wait(step, SSH_AUTH_AGAIN, login.stop);
    while (result == SSH_AUTH_INFO) {
        SshQuestion question;
        question.title = QCoreApplication::translate("Muxora", "Log in as %1").arg(name_);
        QStringList lines{text(ssh_userauth_kbdint_getname(session_)), text(ssh_userauth_kbdint_getinstruction(session_))};
        if (repeated && !*asked)
            lines << QCoreApplication::translate("Muxora", "That was not right. Try again.");
        lines.removeAll(QString());
        question.text = lines.join(u'\n');
        question.acceptText = QCoreApplication::translate("Muxora", "Log in");
        const int count = ssh_userauth_kbdint_getnprompts(session_);
        for (int i = 0; i < count; ++i) {
            char echo = 0;
            const QString label = text(ssh_userauth_kbdint_getprompt(session_, uint(i), &echo));
            question.prompts << SshQuestion::Prompt{label.trimmed(), !echo};
        }
        if (count > 0) {
            const auto answers = askUser(login, question);
            if (!answers)
                return SSH_AUTH_ERROR;
            *asked = true;
            for (int i = 0; i < count; ++i)
                ssh_userauth_kbdint_setanswer(session_, uint(i), answers->at(i).toUtf8().constData());
        }
        result = wait(step, SSH_AUTH_AGAIN, login.stop);
    }
    return result;
}

int SshConnection::logInWithPassword(const Login& login, bool repeated)
{
    SshQuestion question;
    question.title = QCoreApplication::translate("Muxora", "Password of %1").arg(name_);
    if (repeated)
        question.text = QCoreApplication::translate("Muxora", "That was not right. Try again.");
    question.prompts = {{QCoreApplication::translate("Muxora", "Password")}};
    question.acceptText = QCoreApplication::translate("Muxora", "Log in");
    const auto answer = askUser(login, question);
    if (!answer)
        return SSH_AUTH_ERROR;
    const QByteArray password = answer->first().toUtf8();
    return wait([&] { return ssh_userauth_password(session_, nullptr, password); }, SSH_AUTH_AGAIN, login.stop);
}

std::optional<QStringList> SshConnection::askUser(const Login& login, const SshQuestion& question)
{
    struct Answer {
        std::mutex mutex;
        std::condition_variable_any arrived;
        bool done = false;
        std::optional<QStringList> value;
    };
    const auto answer = std::make_shared<Answer>();
    login.ask(question, [answer](std::optional<QStringList> value) {
        const std::lock_guard lock(answer->mutex);
        answer->value = std::move(value);
        answer->done = true;
        answer->arrived.notify_all();
    });
    std::unique_lock lock(answer->mutex);
    answer->arrived.wait(lock, login.stop, [&] { return answer->done; });
    declined_ = !answer->value;
    return answer->value;
}

SshLoop& SshConnection::serve(std::function<void()> turn)
{
    turn_ = std::move(turn);
    loop_ = &SshLoop::next();
    loop_->post([this] {
        ssh_event_add_session(loop_->event(), session_);
        for (ssh_connector connector : {toChannel_, fromChannel_}) {
            if (connector)
                ssh_event_add_connector(loop_->event(), connector);
        }
        loop_->add(*this);
    });
    return *loop_;
}

} // namespace muxora
