#include "ssh_login.hpp"

#include "keys/key_vault.hpp"
#include "ppk_key.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QScopeGuard>
#include <algorithm>

#include <libssh/libssh.h>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int passphraseTries = 3;

QString text(const char* utf8)
{
    return QString::fromUtf8(utf8);
}

} // namespace

SshLogin::SshLogin(SshConnection& connection, const SshConnection::Login& login)
    : connection_(connection), login_(login), session_(connection.session())
{
}

int SshLogin::wait(const std::function<int()>& call) const
{
    return connection_.wait(call, SSH_AUTH_AGAIN, login_.stop);
}

void SshLogin::nameSecret(SshQuestion& question) const
{
    const SshConfig& config = connection_.config();
    const QString alias = config.value("hostkeyalias");
    question.secret = u"password/%1@%2:%3"_s.arg(config.user(), alias.isEmpty() ? config.host() : alias).arg(config.port());
    question.rememberText = QCoreApplication::translate("Muxora", "Remember password");
}

void SshLogin::judge(const std::optional<SshAnswer>& answer, int result)
{
    if (answer && answer->judged && result != SSH_AUTH_ERROR)
        answer->judged(result != SSH_AUTH_DENIED);
}

std::optional<SshAnswer> SshLogin::ask(const SshQuestion& question)
{
    auto answer = connection_.ask(login_, question);
    declined_ = !answer;
    return answer;
}

bool SshLogin::run(QString* error)
{
    struct Method {
        QString name;
        int flag;
        const char* option;
        std::function<int()> run;
        bool repeats;
    };
    const SshConfig& config = connection_.config();
    const Method known[] = {
        {u"publickey"_s, SSH_AUTH_METHOD_PUBLICKEY, "pubkeyauthentication",
         [this] {
             const int result = withAgent();
             return result == SSH_AUTH_DENIED ? withKeyFiles() : result;
         },
         false},
        {u"keyboard-interactive"_s, SSH_AUTH_METHOD_INTERACTIVE, "kbdinteractiveauthentication",
         [this] { return withAnswers(); }, true},
        {u"password"_s, SSH_AUTH_METHOD_PASSWORD, "passwordauthentication", [this] { return withPassword(); }, true},
    };
    QStringList order = config.value("preferredauthentications").split(u',', Qt::SkipEmptyParts);
    if (order.isEmpty())
        order = {u"publickey"_s, u"keyboard-interactive"_s, u"password"_s};
    const int allowedTries = std::max(1, config.words("numberofpasswordprompts").value(0, u"3"_s).toInt());

    int result = wait([this] { return ssh_userauth_none(session_, nullptr); });
    if (char* banner = ssh_get_issue_banner(session_)) {
        login_.notice(text(banner).trimmed());
        ssh_string_free_char(banner);
    }
    QStringList done; // Methods that are of no more use.
    while (result != SSH_AUTH_SUCCESS && result != SSH_AUTH_ERROR && !login_.stop.stop_requested()) {
        // Another factor starts anew, but for the keys.
        if (result == SSH_AUTH_PARTIAL) {
            tries_ = 0;
            done.removeIf([](const QString& name) { return name != "publickey"_L1; });
        }
        const int offered = ssh_userauth_list(session_, nullptr);
        const Method* next = nullptr;
        for (const QString& name : std::as_const(order)) {
            const auto method = std::ranges::find(known, name, &Method::name);
            if (!next && method != std::end(known) && (offered & method->flag) && !done.contains(name)
                && (!method->repeats || tries_ < allowedTries) && config.enabled(method->option, true))
                next = &*method;
        }
        if (!next) {
            *error = QCoreApplication::translate("Muxora", "%1 did not accept the login.").arg(connection_.name());
            return false;
        }
        const int before = tries_;
        result = next->run();
        // One that asked nothing would do the same again.
        if (!next->repeats || tries_ == before)
            done << next->name;
    }
    if (result == SSH_AUTH_SUCCESS)
        return true;
    *error = connection_.lastError();
    return false;
}

int SshLogin::withAgent()
{
    if (connection_.config().value("identityagent") == "none"_L1)
        return SSH_AUTH_DENIED;
    return wait([this] { return ssh_userauth_agent(session_, nullptr); });
}

void SshLogin::FreeKey::operator()(ssh_key_struct* key) const
{
    ssh_key_free(key);
}

// Not ssh_userauth_publickey_auto(): it asks for passphrases of keys the
// server does not want, and writes missing .pub files.
int SshLogin::withKeyFiles()
{
    int result = SSH_AUTH_DENIED;
    for (const QString& file : connection_.keyFiles()) {
        const KeySource source = open(file);
        if (!source.read)
            continue;
        QStringList certificates;
        if (KeyVault::idIn(file).isNull())
            certificates << file + u"-cert.pub"_s;
        for (const QStringList& words : connection_.config().lines("certificatefile"))
            certificates << connection_.config().expandPath(words.first());
        certificates << QString(); // The key alone.
        for (const QString& certificate : std::as_const(certificates)) {
            result = withKey(source, certificate);
            if (result != SSH_AUTH_DENIED)
                return result;
        }
    }
    return result;
}

SshLogin::KeySource SshLogin::open(const QString& file)
{
    KeySource source{QDir::toNativeSeparators(file), u"passphrase/"_s + file, {}, {}};
    ssh_key publicKey = nullptr;
    if (const QUuid id = KeyVault::idIn(file); !id.isNull()) {
        QString error;
        const auto kept = KeyVault(connection_.userDirectory()).find(id, &error, &source.name);
        if (!kept) {
            login_.notice(QCoreApplication::translate("Muxora", "A key that Muxora keeps cannot be used: %1").arg(error));
            return source;
        }
        ssh_pki_import_pubkey_base64(kept->publicKey.text.section(u' ', 1).toLatin1(),
                                     ssh_key_type_from_name(kept->publicKey.type().toLatin1()), &publicKey);
        source.read = [content = kept->privateKey](const QByteArray& passphrase, bool*) {
            ssh_key key = nullptr;
            ssh_pki_import_privkey_base64(content, passphrase.constData(), nullptr, nullptr, &key);
            return Key(key);
        };
    } else if (QFile input(file); input.open(QIODevice::ReadOnly) && isPpk(input.peek(32))) {
        const auto ppk = std::make_shared<PpkKey>(input.readAll());
        publicKey = ppk->publicKey();
        if (!publicKey)
            return source;
        source.read = [ppk](const QByteArray& passphrase, bool* hopeless) {
            ssh_key key = nullptr;
            *hopeless = ppk->read(passphrase, key) == KeyResult::Invalid;
            return Key(key);
        };
    } else {
        const QByteArray path = file.toUtf8();
        const bool known = ssh_pki_import_pubkey_file(path + ".pub", &publicKey) == SSH_OK
            || ssh_pki_import_pubkey_file(path, &publicKey) == SSH_OK;
        if (!known && !QFile::exists(file))
            return source;
        source.read = [path](const QByteArray& passphrase, bool*) {
            ssh_key key = nullptr;
            ssh_pki_import_privkey_file(path, passphrase.constData(), nullptr, nullptr, &key);
            return Key(key);
        };
    }
    source.publicKey.reset(publicKey);
    return source;
}

static bool isOnSecurityKey(ssh_key key)
{
    const auto type = ssh_key_type(key);
    return type == SSH_KEYTYPE_SK_ED25519 || type == SSH_KEYTYPE_SK_ECDSA;
}

int SshLogin::withKey(const KeySource& source, const QString& certificateFile)
{
    ssh_key certificate = nullptr;
    if (!certificateFile.isEmpty() && ssh_pki_import_cert_file(certificateFile.toUtf8(), &certificate) != SSH_OK)
        return SSH_AUTH_DENIED;
    const Key offered(certificate);
    Key key;
    ssh_key known = source.publicKey.get();
    Key exported;
    if (!known) { // An encrypted key in an old format does not tell its public part.
        ssh_key made = nullptr;
        if (!(key = readKey(source)) || ssh_pki_export_privkey_to_pubkey(key.get(), &made) != SSH_OK)
            return SSH_AUTH_DENIED;
        exported.reset(made);
        known = made;
    }
    if (offered && ssh_key_cmp(offered.get(), known, SSH_KEY_CMP_PUBLIC) != 0)
        return SSH_AUTH_DENIED; // The certificate of another key.
    const int result = wait([&] { return ssh_userauth_try_publickey(session_, nullptr, offered ? offered.get() : known); });
    if (result != SSH_AUTH_SUCCESS)
        return result;
    if (isOnSecurityKey(known)) { // Its file has no secret.
        login_.notice(QCoreApplication::translate("Muxora", "The key %1 is on a security key. Muxora can only use it once an SSH agent has it.").arg(source.name));
        return SSH_AUTH_DENIED;
    }
    if (!key && !(key = readKey(source)))
        return SSH_AUTH_DENIED;
    if (offered)
        ssh_pki_copy_cert_to_privkey(offered.get(), key.get());
    return wait([&] { return ssh_userauth_publickey(session_, nullptr, key.get()); });
}

SshLogin::Key SshLogin::readKey(const KeySource& source)
{
    bool hopeless = false;
    Key key = source.read({}, &hopeless);
    if (key || hopeless)
        return key;
    SshQuestion question;
    question.title = QCoreApplication::translate("Muxora", "Passphrase of a private key");
    question.text = source.name;
    question.prompts = {{QCoreApplication::translate("Muxora", "Passphrase")}};
    question.acceptText = QCoreApplication::translate("Muxora", "Log in");
    question.secret = source.secret;
    question.rememberText = QCoreApplication::translate("Muxora", "Remember passphrase");
    for (int i = 0; i < passphraseTries; ++i) {
        const auto answer = ask(question);
        if (!answer) {
            declined_ = false; // There may be other ways to log in.
            return {};
        }
        key = source.read(answer->texts.first().toUtf8(), &hopeless);
        judge(answer, key ? SSH_AUTH_SUCCESS : SSH_AUTH_DENIED);
        if (key || hopeless)
            return key;
        question.text = source.name + u"\n\n"_s + QCoreApplication::translate("Muxora", "That was not right. Try again.");
    }
    return {};
}

int SshLogin::withAnswers()
{
    const auto step = [this] { return ssh_userauth_kbdint(session_, nullptr, nullptr); };
    // How servers ask for the password in this way, with PAM for example.
    static const QRegularExpression forPassword(u"^(\\(.*\\) )?password( for .*)?:?$"_s, QRegularExpression::CaseInsensitiveOption);
    bool asked = false;
    std::optional<SshAnswer> password;
    int result = wait(step);
    while (result == SSH_AUTH_INFO) {
        SshQuestion question;
        question.title = QCoreApplication::translate("Muxora", "Log in as %1").arg(connection_.name());
        QStringList lines{text(ssh_userauth_kbdint_getname(session_)), text(ssh_userauth_kbdint_getinstruction(session_))};
        if (tries_ > 0 && !asked)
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
            const bool isPassword = count == 1 && question.prompts.first().hidden && forPassword.match(question.prompts.first().label).hasMatch();
            if (isPassword)
                nameSecret(question);
            const auto answers = ask(question);
            if (!answers)
                return SSH_AUTH_ERROR;
            if (isPassword)
                password = answers;
            asked = true;
            for (int i = 0; i < count; ++i)
                ssh_userauth_kbdint_setanswer(session_, uint(i), answers->texts.at(i).toUtf8().constData());
        }
        result = wait(step);
    }
    judge(password, result);
    tries_ += asked;
    return result;
}

int SshLogin::withPassword()
{
    SshQuestion question;
    question.title = QCoreApplication::translate("Muxora", "Password of %1").arg(connection_.name());
    if (tries_ > 0)
        question.text = QCoreApplication::translate("Muxora", "That was not right. Try again.");
    question.prompts = {{QCoreApplication::translate("Muxora", "Password")}};
    question.acceptText = QCoreApplication::translate("Muxora", "Log in");
    nameSecret(question);
    const auto answer = ask(question);
    if (!answer)
        return SSH_AUTH_ERROR;
    ++tries_;
    const QByteArray password = answer->texts.first().toUtf8();
    const int result = wait([&] { return ssh_userauth_password(session_, nullptr, password); });
    judge(answer, result);
    return result;
}

} // namespace muxora
