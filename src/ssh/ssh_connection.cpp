#include "ssh_connection.hpp"

#include "common/answer.hpp"
#include "keys/key_vault.hpp"
#include "local_socket.hpp"
#include "ssh_bridge.hpp"
#include "ssh_connections.hpp"
#include "ssh_listeners.hpp"
#include "ssh_login.hpp"
#include "ssh_loop.hpp"
#include "ssh_proxy.hpp"
#include "x11/x11_greeting.hpp"
#include "x11/x11_server.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScopeGuard>
#include <condition_variable>
#include <cstring>
#include <mutex>

#include <libssh/server.h>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int waitMs = 100; // Between looks at whether to stop.
#ifdef Q_OS_WIN
const auto usualAgent = u"\\\\.\\pipe\\openssh-ssh-agent"_s;
#else
const auto usualAgent = QString();
#endif
// In seconds.
constexpr int handshakeTimeout = 30;
constexpr int usualCheck = 60;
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

// What lines in the format of known_hosts say of the key of a host.
enum class Listed { No, Yes, OtherKey, Revoked };

Listed listed(const QByteArray& lines, const QString& host, ssh_key key)
{
    Listed result = Listed::No;
    for (QByteArray line : lines.split('\n')) {
        line = line.simplified();
        const bool revoked = line.startsWith("@revoked ");
        if (revoked)
            line.remove(0, line.indexOf(' ') + 1);
        ssh_knownhosts_entry* entry = nullptr;
        if (ssh_known_hosts_parse_line(host.toUtf8().constData(), line.constData(), &entry) != SSH_OK)
            continue;
        const bool same = ssh_key_cmp(key, entry->publickey, SSH_KEY_CMP_PUBLIC) == 0;
        ssh_knownhosts_entry_free(entry);
        if (revoked && same)
            return Listed::Revoked;
        if (!revoked && result != Listed::Yes)
            result = same ? Listed::Yes : Listed::OtherKey;
    }
    return result;
}

// Nothing when the file says nothing that can be read here.
std::optional<bool> isRevoked(const QString& path, ssh_key key)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray keys = file.readAll();
    if (keys.startsWith("SSHKRL\n")) // The binary format, which libssh does not know.
        return {};
    for (const QByteArray& line : keys.split('\n')) {
        const QByteArrayList words = line.simplified().split(' ');
        ssh_key listed = nullptr;
        if (words.size() < 2 || ssh_pki_import_pubkey_base64(words[1].constData(), ssh_key_type_from_name(words[0].constData()), &listed) != SSH_OK)
            continue;
        const bool same = ssh_key_cmp(key, listed, SSH_KEY_CMP_PUBLIC) == 0;
        ssh_key_free(listed);
        if (same)
            return true;
    }
    return false;
}

} // namespace

std::shared_ptr<SshConnection> SshConnection::open(const SshTarget& target, const SshConfig& config, const Login& wanted,
                                                   bool forwards, SshError* error, bool* declined)
{
    Login login = wanted;
    std::stop_source over;
    const std::stop_callback stopped(wanted.stop, [&] { over.request_stop(); });
    const auto end = qScopeGuard([&] { over.request_stop(); });
    if (login.depth == 0) // A login that others go through is part of theirs.
        login.over = over.get_token();
    // The answer stays known, so that the user is only asked again for one
    // that is good for a single time.
    for (bool again = true; again;) {
        *error = {};
        if (auto connection = openOnce(target, config, login, forwards, error, declined, &again))
            return connection;
    }
    return nullptr;
}

std::shared_ptr<SshConnection> SshConnection::openOnce(const SshTarget& target, const SshConfig& config, const Login& login,
                                                       bool forwards, SshError* error, bool* declined, bool* again)
{
    *again = false;
    startLibrary();
    std::shared_ptr<SshConnection> connection(new SshConnection, End{});
    connection->config_ = config;
    connection->configure(target, login);
    Socket socket = connection->connectSocket(target, login, error);
    if (!socket)
        return nullptr;
    const auto handle = socket_t(socket.release()); // See ~SshConnection.
    ssh_options_set(connection->session_, SSH_OPTIONS_FD, &handle);
    if (connection->handshake(login, error) && connection->checkHostKey(login, &error->text, declined)) {
        SshLogin proof(*connection, login);
        if (proof.run(&error->text)) {
            connection->takeForwardedClients();
            if (forwards && !connection->startForwards(login, &error->text))
                return nullptr;
            return connection;
        }
        *declined = proof.declined();
        error->network = !*declined && !ssh_is_connected(connection->session_);
    }
    *again = connection->outwaited_;
    if (*declined)
        error->text = QCoreApplication::translate("Muxora", "The login was cancelled.");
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
        ssh_event_remove_session(loop.event(), connection->session_);
        delete connection;
    });
}

SshConnection::~SshConnection()
{
    // libssh leaves a socket it was given open, unless writing to it failed:
    // then it is closed already and this is none.
    const Socket socket(ssh_get_fd(session_));
    joining_.clear(); // They have channels.
    users_.clear();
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
    name_ = config_.user() + u'@' + target.host;
    userDirectory_ = target.userDirectory;
    for (const QString& file : config_.unreadable())
        login.notice(QCoreApplication::translate("Muxora", "This file could not be read: %1").arg(QDir::toNativeSeparators(file)));

    session_ = ssh_new();
    ssh_set_blocking(session_, 0);
    const auto set = [&](ssh_options_e type, const QString& value) {
        if (ssh_options_set(session_, type, value.toUtf8().constData()) != SSH_OK)
            login.notice(lastError());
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
    for (const QString& file : std::as_const(keyFiles_)) {
        if (KeyVault::idIn(file).isNull())
            set(SSH_OPTIONS_ADD_IDENTITY, literal(file));
    }
    for (const QStringList& words : config_.lines("certificatefile"))
        set(SSH_OPTIONS_CERTIFICATE, literal(config_.expandPath(words.first())));
    if (const QString agent = agentAt(config_.value("identityagent")); !agent.isEmpty())
        set(SSH_OPTIONS_IDENTITY_AGENT, agent);

    for (const Passed& option : passed) {
        const QString value = config_.value(option.option);
        if (value.isEmpty())
            continue;
        set(option.first, value);
        if (option.second)
            set(*option.second, value);
    }
    if (const int bits = config_.value("requiredrsasize").toInt())
        ssh_options_set(session_, SSH_OPTIONS_RSA_MIN_SIZE, &bits);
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

Socket SshConnection::connectSocket(const SshTarget& target, const Login& login, SshError* error)
{
    QStringList servers;
    if (target.jumps) {
        servers = *target.jumps;
    } else if (const QString named = config_.value("proxyjump"); !named.isEmpty() && named != "none"_L1) {
        servers = config_.expand(named).split(u',', Qt::SkipEmptyParts);
    } else if (const QString command = config_.value("proxycommand"); target.proxy.isEmpty() && !command.isEmpty() && command != "none"_L1) {
        if (const auto server = jump(command)) {
            servers = {*server};
        } else {
            login.progress(QCoreApplication::translate("Muxora", "Connecting to %1 with the ProxyCommand…").arg(config_.host()));
            command_ = CommandSocket::start(config_.expand(command));
            return command_->take();
        }
    }
    if (servers.isEmpty())
        return connectDirectly(target, login, error);

    auto jump = SshTarget::parse(servers.takeLast());
    if (!jump || login.depth == maxDepth) {
        error->text = QCoreApplication::translate("Muxora", "The servers to go through are not valid.");
        return {};
    }
    jump->directory = target.directory;
    jump->userDirectory = target.userDirectory;
    jump->proxy = target.proxy;
    if (!servers.isEmpty())
        jump->jumps = servers;
    return connectThrough(*jump, login, error);
}

Socket SshConnection::connectDirectly(const SshTarget& target, const Login& login, SshError* error)
{
    const QString name = SshTarget{config_.host(), {}, config_.port() == 22 ? 0 : config_.port()}.text();
    TcpOptions options;
    options.timeoutSeconds = config_.seconds("connecttimeout", options.timeoutSeconds);
    options.bindAddress = config_.value("bindaddress");
    const QString family = config_.value("addressfamily").toLower();
    options.family = family == "inet"_L1 ? TcpOptions::Family::V4 : family == "inet6"_L1 ? TcpOptions::Family::V6
                                                                                         : TcpOptions::Family::Any;
    if (target.proxy.isEmpty()) {
        login.progress(QCoreApplication::translate("Muxora", "Connecting to %1…").arg(name));
        Socket socket = connectTcp(config_.host(), config_.port(), options, login.stop, &error->text);
        if (!socket)
            *error = {QCoreApplication::translate("Muxora", "Could not connect to %1: %2").arg(config_.host(), error->text), true};
        else
            local_ = isLocal(socket.get());
        return socket;
    }

    const auto proxy = SshProxy::parse(target.proxy);
    if (!proxy) {
        error->text = QCoreApplication::translate("Muxora", "This is not the address of a proxy: %1").arg(target.proxy);
        return {};
    }
    std::optional<SshAnswer> password;
    if (!proxy->user.isEmpty() && proxy->kind != SshProxy::Kind::Socks4) { // Which knows no passwords.
        SshQuestion question;
        question.title = QCoreApplication::translate("Muxora", "Password for the proxy %1").arg(proxy->host);
        question.prompts = {{QCoreApplication::translate("Muxora", "Password of %1").arg(proxy->user)}};
        question.acceptText = QCoreApplication::translate("Muxora", "Connect");
        question.secret = u"proxy/%1@%2:%3"_s.arg(proxy->user, proxy->host).arg(proxy->port);
        question.rememberText = QCoreApplication::translate("Muxora", "Remember password");
        password = login.waitForAnswer(question);
        if (!password) {
            error->text = QCoreApplication::translate("Muxora", "The login was cancelled.");
            return {};
        }
    }
    login.progress(QCoreApplication::translate("Muxora", "Connecting to %1 through %2…").arg(name, proxy->host));
    Socket socket = connectTcp(proxy->host, proxy->port, options, login.stop, &error->text);
    if (!socket)
        *error = {QCoreApplication::translate("Muxora", "Could not connect to the proxy %1: %2").arg(proxy->host, error->text), true};
    else if (*error = proxy->enter(socket.get(), password ? password->texts.first() : QString(), config_.host(), config_.port(),
                                   options.timeoutSeconds, login.stop);
             !error->text.isEmpty())
        socket = {};
    if (password && password->judged && !error->network)
        password->judged(error->text.isEmpty());
    return socket;
}

Socket SshConnection::connectThrough(const SshTarget& jump, const Login& login, SshError* error)
{
    Login further = login;
    ++further.depth;
    via_ = ssh_connections::open(jump, further, error).connection;
    if (!via_)
        return {};
    login.progress(QCoreApplication::translate("Muxora", "Connecting to %1 through %2…").arg(config_.host(), via_->name_));
    auto [ours, theirs] = socketPair();
    const auto opened = std::make_shared<Answer<QString>>();
    via_->add(SshBridge::toServer(*via_, std::move(theirs), {config_.host(), config_.port()},
                                  [opened](const QString& problem) { opened->give(problem); }));
    const auto problem = opened->wait(login.stop);
    if (!problem)
        return {};
    if (!problem->isEmpty()) {
        *error = {QCoreApplication::translate("Muxora", "Could not connect to %1: %2").arg(config_.host(), *problem), true};
        return {};
    }
    return std::move(ours);
}

bool SshConnection::handshake(const Login& login, SshError* error)
{
    const QDeadlineTimer deadline(config_.seconds("connecttimeout", handshakeTimeout) * 1000);
    const auto step = [&] { return deadline.hasExpired() ? SSH_ERROR : ssh_connect(session_); };
    if (wait(step, SSH_AGAIN, login.stop) == SSH_OK) {
        if (const char* banner = ssh_get_serverbanner(session_))
            banner_ = text(banner);
        return true;
    }
    *error = deadline.hasExpired() ? SshError{QCoreApplication::translate("Muxora", "%1 did not answer.").arg(name_), true}
                                   : SshError{lastError(), !ssh_is_connected(session_)};
    if (const QString why = command_ ? command_->errors() : QString(); !why.isEmpty())
        error->text += u'\n' + why;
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
    const QString type = text(ssh_key_type_to_char(ssh_key_type(key)));
    const QString digest = text(written);
    const QString fingerprint = type + u' ' + digest;
    ssh_string_free_char(written);
    ssh_clean_pubkey_hash(&hash);

    bool revoked = false;
    for (const QString& file : config_.words("revokedhostkeys")) {
        const QString path = config_.expandPath(file);
        const auto here = file == "none"_L1 ? std::optional(false) : isRevoked(path, key);
        if (!here) { // As ssh does: any key could be in it.
            *error = QCoreApplication::translate("Muxora", "The file of RevokedHostKeys could not be read, so nothing was sent to the server: %1").arg(QDir::toNativeSeparators(path));
            return false;
        }
        revoked = revoked || *here;
    }
    // Often another server each time, behind a port that leads there.
    if (!revoked && local_ && config_.enabled("nohostauthenticationforlocalhost", false) && config_.value("hostkeyalias").isEmpty())
        return true;

    // libssh looks into one file of the user at a time.
    ssh_known_hosts_e known = SSH_KNOWN_HOSTS_NOT_FOUND;
    for (auto file = knownHosts_.crbegin(); file != knownHosts_.crend() && known != SSH_KNOWN_HOSTS_OK; ++file) {
        ssh_options_set(session_, SSH_OPTIONS_KNOWNHOSTS, QString(*file).replace(u'%', u"%%"_s).toUtf8().constData());
        const auto here = ssh_session_is_known_server(session_);
        if (here != SSH_KNOWN_HOSTS_NOT_FOUND && here != SSH_KNOWN_HOSTS_UNKNOWN)
            known = here;
    }
    const QString alias = config_.value("hostkeyalias");
    const QString name = !alias.isEmpty() ? alias : config_.port() == 22 ? config_.host()
                                                  : u"[%1]:%2"_s.arg(config_.host()).arg(config_.port());
    for (const QString& path : std::as_const(knownHosts_)) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly))
            revoked = revoked || listed(file.readAll(), name, key) == Listed::Revoked; // libssh skips those.
    }
    if (const QString command = config_.value("knownhostscommand"); !command.isEmpty() && command != "none"_L1) {
        char* encoded = nullptr;
        ssh_pki_export_pubkey_base64(key, &encoded);
        const auto lines = config_.outputOf("knownhostscommand", {{u'I', u"HOSTNAME"_s}, {u'H', name}, {u't', type},
                                                                  {u'f', digest}, {u'K', text(encoded)}}, login.stop);
        ssh_string_free_char(encoded);
        if (!lines) {
            *error = QCoreApplication::translate("Muxora", "The command of KnownHostsCommand failed: %1").arg(command);
            return false;
        }
        const Listed here = listed(*lines, name, key);
        revoked = revoked || here == Listed::Revoked;
        if (here == Listed::Yes)
            known = SSH_KNOWN_HOSTS_OK;
        else if (here == Listed::OtherKey && known != SSH_KNOWN_HOSTS_OK)
            known = SSH_KNOWN_HOSTS_CHANGED;
    }
    if (revoked) {
        *error = QCoreApplication::translate("Muxora", "The host key of %1 has been revoked, so nothing was sent to it.\nThe key: %2")
                     .arg(name_, fingerprint);
        return false;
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
            login.notice(QCoreApplication::translate("Muxora", "The host key could not be saved: %1").arg(lastError()));
        return true;
    case SSH_KNOWN_HOSTS_ERROR:
        break;
    }
    *error = lastError();
    return false;
}

bool SshConnection::askToTrust(const Login& login, const QString& fingerprint)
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
    return ask(login, question).has_value();
}

std::optional<SshAnswer> SshConnection::ask(const Login& login, const SshQuestion& question)
{
    auto answer = login.waitForAnswer(question);
    outwaited_ = answer && endedByOther(Socket::Handle(ssh_get_fd(session_)));
    return answer;
}

std::optional<SshAnswer> SshConnection::Login::waitForAnswer(const SshQuestion& question) const
{
    const auto answer = std::make_shared<Answer<std::optional<SshAnswer>>>();
    SshQuestion asked = question;
    asked.over = over;
    ask(asked, [answer](const std::optional<SshAnswer>& value) { answer->give(value); });
    return answer->wait(stop).value_or(std::nullopt);
}

void SshConnection::add(std::shared_ptr<SshUser> user)
{
    // Moved, so that the loop does not hold it for longer than needed.
    loop_->post([self = shared_from_this(), user = std::move(user)]() mutable { self->join(std::move(user)); });
}

void SshConnection::removeShell()
{
    --shells_;
    full_ = false;
}

bool SshConnection::startForwards(const Login& login, QString* error)
{
    if (config_.enabled("clearallforwardings", false))
        return true;
    QStringList problems;
    const auto fail = [&](const QString& what, const QString& why) {
        problems << QCoreApplication::translate("Muxora", "The port was not forwarded (%1): %2").arg(what, why);
    };
    const bool everyone = config_.enabled("gatewayports", false);
    for (const auto option : {"localforward"_L1, "dynamicforward"_L1}) {
        for (const QStringList& words : config_.lines(option.data())) {
            auto forward = SshForward::parse(words);
            if (!forward || forward->route.host.isEmpty() != (option == "dynamicforward"_L1)) {
                fail(words.join(u' '), QCoreApplication::translate("Muxora", "This is not supported."));
                continue;
            }
            forward->route.traffic = forwarding_;
            if (everyone && forward->address.isEmpty())
                forward->address = u"*"_s;
            QString why;
            auto sockets = listenAt(forward->address, forward->port, &why);
            if (sockets.empty())
                fail(forward->text(), why);
            else
                joining_.push_back(std::make_shared<SshLocalListener>(*this, *forward, std::move(sockets)));
        }
    }
    for (const QStringList& words : config_.lines("remoteforward")) {
        auto forward = SshForward::parse(words);
        if (!forward) {
            fail(words.join(u' '), QCoreApplication::translate("Muxora", "This is not supported."));
            continue;
        }
        forward->route.traffic = forwarding_;
        const auto listener = std::make_shared<SshRemoteListener>(*this, *forward);
        if (wait([&] { return listener->listen(); }, SSH_AGAIN, login.stop) != SSH_OK) {
            fail(forward->text(), listener->problem());
            continue;
        }
        if (forward->port == 0)
            login.notice(QCoreApplication::translate("Muxora", "The server chose port %1 to forward.").arg(listener->port()));
        joining_.push_back(listener);
    }
    if (!problems.isEmpty() && config_.enabled("exitonforwardfailure", false)) {
        *error = problems.join(u'\n');
        return false;
    }
    for (const QString& problem : std::as_const(problems))
        login.notice(problem);
    return true;
}

QString SshConnection::agentAt(const QString& written) const
{
    if (written == "none"_L1)
        return {};
    if (written.isEmpty() || written == "SSH_AUTH_SOCK"_L1)
        return qEnvironmentVariable("SSH_AUTH_SOCK", usualAgent);
    // Another way to name a variable.
    return written.startsWith(u'$') && !written.startsWith("${"_L1) ? qEnvironmentVariable(written.mid(1).toUtf8())
                                                                     : config_.expandPath(written);
}

void SshConnection::prepareLends()
{
    const QString agent = config_.value("forwardagent");
    const bool usual = agent.compare("yes"_L1, Qt::CaseInsensitive) == 0;
    if (!agent.isEmpty() && agent.compare("no"_L1, Qt::CaseInsensitive) != 0) {
        lends_.agent = agentAt(usual ? config_.value("identityagent") : agent);
        if (!lends_.agent.isEmpty() && !connectLocal(lends_.agent))
            lends_.agent.clear(); // As ssh does, so that programs there do not count on it.
    }
    if (!config_.enabled("forwardx11", false))
        return;
    if (!X11Server::available()) {
        lends_.x11Missing = true;
        return;
    }
    lends_.x11Cookie.resize(x11_greeting::cookieSize);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32*>(lends_.x11Cookie.data()), lends_.x11Cookie.size() / sizeof(quint32));
    lends_.x11Trusted = config_.enabled("forwardx11trusted", false);
}

const SshConnection::Lends& SshConnection::lend()
{
    // Unlike ssh, which stops after 20 minutes unless told otherwise.
    if (const int seconds = config_.seconds("forwardx11timeout", 0); seconds > 0 && !lends_.x11Trusted && !lent_)
        x11Until_.setRemainingTime(std::chrono::seconds(seconds));
    lent_ = true;
    return lends_;
}

void SshConnection::takeForwardedClients()
{
    callbacks_.userdata = this;
    callbacks_.channel_open_request_forwarded_tcpip_function = [](ssh_session session, const char* address, int port, const char*,
                                                                  int, void* self) -> ssh_channel {
        auto* connection = static_cast<SshConnection*>(self);
        auto& forwards = connection->fromServer_;
        auto forward = std::ranges::find_if(forwards, [&](const auto& one) { return one.port == port && one.serverAddress() == address; });
        if (forward == forwards.end()) // Some servers give the address that they made of it.
            forward = std::ranges::find(forwards, port, &SshForward::port);
        if (forward == forwards.end())
            return nullptr;
        const ssh_channel channel = ssh_channel_new(session);
        connection->join(SshBridge::fromServer(*connection, channel, forward->route));
        return channel;
    };
    callbacks_.channel_open_request_auth_agent_function = [](ssh_session session, void* self) -> ssh_channel {
        auto* connection = static_cast<SshConnection*>(self);
        if (!connection->lent_ || connection->lends_.agent.isEmpty())
            return nullptr;
        const ssh_channel channel = ssh_channel_new(session);
        connection->join(SshBridge::toAgent(*connection, channel, connection->lends_.agent, connection->agentSession_));
        return channel;
    };
    callbacks_.channel_open_request_x11_function = [](ssh_session session, const char*, int, void* self) -> ssh_channel {
        auto* connection = static_cast<SshConnection*>(self);
        const Lends& lends = connection->lends_;
        if (!connection->lent_ || lends.x11Cookie.isEmpty() || connection->x11Until_.hasExpired())
            return nullptr;
        const ssh_channel channel = ssh_channel_new(session);
        connection->join(SshBridge::toX11(*connection, channel, lends.x11Cookie, lends.x11Trusted));
        return channel;
    };
    ssh_callbacks_init(&callbacks_);
    ssh_set_callbacks(session_, &callbacks_);
}

int SshConnection::askServer(const void* user, const std::function<int()>& request)
{
    if (asking_ && asking_ != user)
        return SSH_AGAIN;
    const int result = request();
    asking_ = result == SSH_AGAIN ? user : nullptr;
    return result;
}

void SshConnection::removeForward(const SshForward& gone)
{
    std::erase_if(fromServer_, [&](const SshForward& forward) { return forward.port == gone.port && forward.address == gone.address; });
}

void SshConnection::stopForwards()
{
    forwarding_->stopped = true;
    loop_->post([] {});
}

void SshConnection::serve()
{
    // OpenSSH does not check unless told to. Without it a server that is gone
    // is noticed late, and routers forget connections that are quiet.
    checkEvery_ = config_.seconds("serveraliveinterval", usualCheck);
    allowedUnanswered_ = std::max(1, config_.words("serveralivecountmax").value(0, u"3"_s).toInt());
    if (checkEvery_ > 0)
        nextCheck_.setRemainingTime(checkEvery_ * 1000);
    ssh_set_counters(session_, nullptr, &received_);
    loop_ = &SshLoop::next();
    loop_->post([this] {
        ssh_event_add_session(loop_->event(), session_);
        loop_->add(*this);
    });
}

uint64_t SshConnection::arrived() const
{
    return received_.in_bytes + !ssh_is_connected(session_);
}

void SshConnection::fitSendBuffer()
{
    if (sendBufferFits_.isValid() && !sendBufferFits_.hasExpired(100))
        return;
    muxora::fitSendBuffer(Socket::Handle(ssh_get_fd(session_)));
    sendBufferFits_.start();
}

QDeadlineTimer SshConnection::takeTurn()
{
    fitSendBuffer();
    size_t ended;
    do {
        std::ranges::move(joining_, std::back_inserter(users_));
        joining_.clear();
        ended = std::erase_if(users_, [](const std::shared_ptr<SshUser>& user) { return !user->takeTurn(); });
    } while (!joining_.empty() || ended > 0); // Another may have waited for those.
    if (lost_)
        return QDeadlineTimer(QDeadlineTimer::Forever);
    if (asking_ == this)
        askServer(this, [this] { return ssh_send_keepalive(session_); }); // Only takes the answer.
    if (nextCheck_.hasExpired())
        checkThatItAnswers();
    if (!ssh_is_connected(session_))
        lost_ = true;
    if (lost_)
        return QDeadlineTimer(0); // So that the users see it.
    QDeadlineTimer next = nextCheck_;
    for (const std::shared_ptr<SshUser>& user : users_)
        next = std::min(next, user->nextTurn());
    return next;
}

void SshConnection::checkThatItAnswers()
{
    unanswered_ = received_.in_bytes == receivedBefore_ ? unanswered_ + 1 : 0;
    receivedBefore_ = received_.in_bytes;
    if (unanswered_ > allowedUnanswered_) {
        lost_ = true; // Though the system does not know yet.
        return;
    }
    // Any answer will do, also that it does not know this request. One that
    // is still to come from an earlier question does as well.
    if (!asking_)
        askServer(this, [this] { return ssh_send_keepalive(session_); });
    nextCheck_.setRemainingTime(checkEvery_ * 1000);
}

} // namespace muxora
