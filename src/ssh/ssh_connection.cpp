#include "ssh_connection.hpp"

#include "ssh_login.hpp"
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
constexpr int handshakeTimeout = 30; // Seconds.
constexpr int maxDepth = 8;

void startLibrary()
{
    static const bool started = ssh_init() == SSH_OK;
    Q_UNUSED(started);
}

// The server named by a ProxyCommand that is a jump in disguise, as people
// have written it since before there was ProxyJump.
std::optional<QString> jump(const QString& command)
{
    static const QRegularExpression written(uR"(^ssh(?:\.exe)?(?: -q)? -W \[?%h\]?:%p(?: -q)? (\S+)$)"_s);
    const auto match = written.match(command);
    return match.hasMatch() ? std::optional(match.captured(1)) : std::nullopt;
}

// Options that libssh takes as they are written.
struct Passed {
    const char* option;
    ssh_options_e first;
    std::optional<ssh_options_e> second = {};
};
constexpr Passed passed[] = {
    {"ciphers", SSH_OPTIONS_CIPHERS_C_S, SSH_OPTIONS_CIPHERS_S_C},
    {"macs", SSH_OPTIONS_HMAC_C_S, SSH_OPTIONS_HMAC_S_C},
    {"kexalgorithms", SSH_OPTIONS_KEY_EXCHANGE},
    {"hostkeyalgorithms", SSH_OPTIONS_HOSTKEYS},
    {"pubkeyacceptedalgorithms", SSH_OPTIONS_PUBLICKEY_ACCEPTED_TYPES},
    {"compression", SSH_OPTIONS_COMPRESSION},
};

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
    connection->configure(target, login);
    Socket socket = connection->connectSocket(target, login, error);
    if (!socket)
        return nullptr;
    const auto handle = socket_t(socket.release()); // See ~SshConnection.
    ssh_options_set(connection->session_, SSH_OPTIONS_FD, &handle);
    bool declined = false;
    if (connection->handshake(login, error) && connection->checkHostKey(login, error, &declined)) {
        SshLogin proof(*connection, login);
        if (proof.run(error))
            return connection;
        declined = proof.declined();
    }
    if (declined)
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

void SshConnection::configure(const SshTarget& target, const Login& login)
{
    config_ = SshConfig::resolve(target, login.stop);
    name_ = config_.user() + u'@' + target.host;
    for (const QString& file : config_.unreadable())
        login.progress(QCoreApplication::translate("Muxora", "This file could not be read: %1").arg(QDir::toNativeSeparators(file)));

    session_ = ssh_new();
    ssh_set_blocking(session_, 0);
    const auto set = [&](ssh_options_e type, const QString& value) {
        if (ssh_options_set(session_, type, value.toUtf8().constData()) != SSH_OK)
            login.progress(lastError());
    };
    // Only what we give it: it would read less of the files.
    const bool process = false;
    ssh_options_set(session_, SSH_OPTIONS_PROCESS_CONFIG, &process);
    // What it looks for in the known hosts. It does not connect by itself.
    const QString alias = config_.value("hostkeyalias");
    const int port = alias.isEmpty() ? config_.port() : 22;
    set(SSH_OPTIONS_HOST, alias.isEmpty() ? config_.host() : alias);
    ssh_options_set(session_, SSH_OPTIONS_PORT, &port);
    set(SSH_OPTIONS_USER, config_.user());

    // Expanded already, and it would do that again.
    const auto literal = [](QString path) { return path.replace(u'%', u"%%"_s); };
    const QString directory = target.directory.isEmpty() ? SshConfig::userDirectory() : target.directory;
    const QString system = target.directory.isEmpty() ? SshConfig::systemDirectory() : target.directory;
    set(SSH_OPTIONS_SSH_DIR, literal(directory));
    for (const QString& file : config_.words("userknownhostsfile"))
        knownHosts_ << config_.expandPath(file);
    if (knownHosts_.isEmpty())
        knownHosts_ = {directory + u"/known_hosts"_s, directory + u"/known_hosts2"_s};
    set(SSH_OPTIONS_KNOWNHOSTS, literal(knownHosts_.first()));
    const QString allUsers = config_.words("globalknownhostsfile").value(0);
    set(SSH_OPTIONS_GLOBAL_KNOWNHOSTS, literal(allUsers.isEmpty() ? system + u"/ssh_known_hosts"_s : config_.expandPath(allUsers)));

    for (const QStringList& words : config_.lines("identityfile")) {
        if (words.first() != "none"_L1)
            keyFiles_ << config_.expandPath(words.first());
    }
    if (config_.lines("identityfile").isEmpty()) {
        for (const auto* name : {"id_ed25519", "id_ecdsa", "id_rsa"})
            keyFiles_ << directory + u'/' + QLatin1String(name);
    }
    // For the keys of the agent, of which only these may be wanted.
    const bool only = config_.enabled("identitiesonly", false);
    ssh_options_set(session_, SSH_OPTIONS_IDENTITIES_ONLY, &only);
    for (const QString& file : std::as_const(keyFiles_))
        set(SSH_OPTIONS_ADD_IDENTITY, literal(file));
    for (const QStringList& words : config_.lines("certificatefile"))
        set(SSH_OPTIONS_CERTIFICATE, literal(config_.expandPath(words.first())));
    QString agent = config_.value("identityagent");
    if (agent.startsWith(u'$') && !agent.startsWith("${"_L1))
        agent = qEnvironmentVariable(agent.mid(1).toUtf8()); // Another way to name a variable.
    if (!agent.isEmpty() && agent != "none"_L1 && agent != "SSH_AUTH_SOCK"_L1)
        set(SSH_OPTIONS_IDENTITY_AGENT, config_.expandPath(agent));

    for (const Passed& option : passed) {
        const QString value = config_.value(option.option);
        if (value.isEmpty())
            continue;
        set(option.first, value);
        if (option.second)
            set(*option.second, value);
    }
    const QStringList limits = config_.words("rekeylimit");
    static const QRegularExpression amount(u"^(\\d+)([kmg]?)$"_s, QRegularExpression::CaseInsensitiveOption);
    if (const auto match = amount.match(limits.value(0)); match.hasMatch()) {
        const qsizetype unit = u"kmg"_s.indexOf(match.captured(2).toLower());
        const uint64_t bytes = match.captured(1).toULongLong() << (match.captured(2).isEmpty() ? 0 : 10 * (unit + 1));
        ssh_options_set(session_, SSH_OPTIONS_REKEY_DATA, &bytes);
    }
    if (const uint32_t time = uint32_t(SshConfig::duration(limits.value(1), 0)))
        ssh_options_set(session_, SSH_OPTIONS_REKEY_TIME, &time);
}

Socket SshConnection::connectSocket(const SshTarget& target, const Login& login, QString* error)
{
    QStringList servers;
    if (target.jumps) {
        servers = *target.jumps;
    } else if (const QString named = config_.value("proxyjump"); !named.isEmpty() && named != "none"_L1) {
        servers = config_.expand(named).split(u',', Qt::SkipEmptyParts);
    } else if (const QString command = config_.value("proxycommand"); !command.isEmpty() && command != "none"_L1) {
        const auto server = jump(command);
        if (!server) {
            *error = QCoreApplication::translate("Muxora", "This ProxyCommand is not supported: %1").arg(command);
            return {};
        }
        servers = {*server};
    }
    if (servers.isEmpty()) {
        const int port = config_.port();
        login.progress(QCoreApplication::translate("Muxora", "Connecting to %1…").arg(SshTarget{config_.host(), {}, port == 22 ? 0 : port}.text()));
        TcpOptions options;
        options.timeoutSeconds = config_.seconds("connecttimeout", options.timeoutSeconds);
        options.bindAddress = config_.value("bindaddress");
        const QString family = config_.value("addressfamily").toLower();
        options.family = family == "inet"_L1 ? TcpOptions::Family::V4 : family == "inet6"_L1 ? TcpOptions::Family::V6
                                                                                             : TcpOptions::Family::Any;
        Socket socket = connectTcp(config_.host(), port, options, login.stop, error);
        if (!socket)
            *error = QCoreApplication::translate("Muxora", "Could not connect to %1: %2").arg(config_.host(), *error);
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
    const QByteArray host = config_.host().toUtf8();
    via_ = openAt(depth_ + 1, jump, login, error);
    if (!via_)
        return {};
    login.progress(QCoreApplication::translate("Muxora", "Connecting to %1 through %2…").arg(text(host), via_->name_));
    ssh_channel channel = ssh_channel_new(via_->session_);
    const auto open = [&] { return ssh_channel_open_forward(channel, host.constData(), config_.port(), "127.0.0.1", 0); };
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
    const QDeadlineTimer deadline(config_.seconds("connecttimeout", handshakeTimeout) * 1000);
    const auto step = [&] { return deadline.hasExpired() ? SSH_ERROR : ssh_connect(session_); };
    if (wait(step, SSH_AGAIN, login.stop) == SSH_OK)
        return true;
    *error = deadline.hasExpired() ? QCoreApplication::translate("Muxora", "%1 did not answer.").arg(name_) : lastError();
    return false;
}

bool SshConnection::checkHostKey(const Login& login, QString* error, bool* declined)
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

    // libssh looks into one file of the user at a time.
    ssh_known_hosts_e known = SSH_KNOWN_HOSTS_NOT_FOUND;
    for (auto file = knownHosts_.crbegin(); file != knownHosts_.crend() && known != SSH_KNOWN_HOSTS_OK; ++file) {
        ssh_options_set(session_, SSH_OPTIONS_KNOWNHOSTS, QString(*file).replace(u'%', u"%%"_s).toUtf8().constData());
        const auto here = ssh_session_is_known_server(session_);
        if (here != SSH_KNOWN_HOSTS_NOT_FOUND && here != SSH_KNOWN_HOSTS_UNKNOWN)
            known = here;
    }
    const QString strict = config_.value("stricthostkeychecking").toLower();
    switch (known) {
    case SSH_KNOWN_HOSTS_OK:
        return true;
    case SSH_KNOWN_HOSTS_CHANGED:
    case SSH_KNOWN_HOSTS_OTHER: // Whatever the configuration says.
        *error = QCoreApplication::translate("Muxora",
                                             "The host key of %1 is not the one it had before. Somebody could be "
                                             "pretending to be this server, so nothing was sent to it.\n"
                                             "The key now: %2\n"
                                             "If you know why it changed, remove the old key from %3 and connect again.")
                     .arg(name_, fingerprint, QDir::toNativeSeparators(knownHosts_.first()));
        return false;
    case SSH_KNOWN_HOSTS_NOT_FOUND:
    case SSH_KNOWN_HOSTS_UNKNOWN:
        if (strict == "yes"_L1) {
            *error = QCoreApplication::translate("Muxora",
                                                 "The host key of %1 is not known, and StrictHostKeyChecking in the "
                                                 "configuration forbids to connect.\nThe key: %2")
                         .arg(name_, fingerprint);
            return false;
        }
        if (strict != "accept-new"_L1 && strict != "no"_L1 && strict != "off"_L1 && !askToTrust(login, fingerprint)) {
            *declined = true;
            return false;
        }
        // The first of the files, as the loop has left it.
        if (knownHosts_.first() != "none"_L1 && knownHosts_.first() != "/dev/null"_L1
            && ssh_session_update_known_hosts(session_) != SSH_OK)
            login.progress(QCoreApplication::translate("Muxora", "The host key could not be saved: %1").arg(lastError()));
        return true;
    case SSH_KNOWN_HOSTS_ERROR:
        break;
    }
    *error = lastError();
    return false;
}

bool SshConnection::askToTrust(const Login& login, const QString& fingerprint) const
{
    SshQuestion question;
    question.title = QCoreApplication::translate("Muxora", "Trust %1?").arg(name_);
    question.text = QCoreApplication::translate("Muxora",
                                                "This is the first connection to this server. Its host key is:\n\n"
                                                "%1\n\n"
                                                "It is remembered, and you are warned should it ever change.")
                        .arg(fingerprint);
    question.acceptText = QCoreApplication::translate("Muxora", "Trust and connect");
    question.newHost = true;
    return login.waitForAnswer(question).has_value();
}

std::optional<QStringList> SshConnection::Login::waitForAnswer(const SshQuestion& question) const
{
    struct Answer {
        std::mutex mutex;
        std::condition_variable_any arrived;
        bool done = false;
        std::optional<QStringList> value;
    };
    const auto answer = std::make_shared<Answer>();
    ask(question, [answer](std::optional<QStringList> value) {
        const std::lock_guard lock(answer->mutex);
        answer->value = std::move(value);
        answer->done = true;
        answer->arrived.notify_all();
    });
    std::unique_lock lock(answer->mutex);
    answer->arrived.wait(lock, stop, [&] { return answer->done; });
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
