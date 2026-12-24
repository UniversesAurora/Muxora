#include "ssh_login.hpp"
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

// Not ssh_userauth_publickey_auto(): it asks for passphrases of keys the
// server does not want, and writes missing .pub files.
int SshLogin::withKeyFiles()
{
    int result = SSH_AUTH_DENIED;
    for (const QString& file : connection_.keyFiles()) {
        QStringList certificates{file + u"-cert.pub"_s};
        for (const QStringList& words : connection_.config().lines("certificatefile"))
            certificates << connection_.config().expandPath(words.first());
        certificates << QString(); // The key alone.
        for (const QString& certificate : std::as_const(certificates)) {
            result = withKeyFile(file, certificate);
            if (result != SSH_AUTH_DENIED)
                return result;
        }
    }
    return result;
}

int SshLogin::withKeyFile(const QString& file, const QString& certificateFile)
{
    ssh_key offered = nullptr;
    ssh_key publicKey = nullptr;
    ssh_key key = nullptr;
    const auto freeKeys = qScopeGuard([&] {
        ssh_key_free(offered);
        ssh_key_free(publicKey);
        ssh_key_free(key);
    });
    const QByteArray path = file.toUtf8();
    if (!certificateFile.isEmpty() && ssh_pki_import_cert_file(certificateFile.toUtf8(), &offered) != SSH_OK)
        return SSH_AUTH_DENIED;
    std::optional<PpkKey> ppk;
    if (QFile input(file); input.open(QIODevice::ReadOnly) && isPpk(input.peek(32))) {
        ppk.emplace(input.readAll());
        publicKey = ppk->publicKey();
        if (!publicKey)
            return SSH_AUTH_DENIED;
    } else if (ssh_pki_import_pubkey_file(path + ".pub", &publicKey) != SSH_OK
               && ssh_pki_import_pubkey_file(path, &publicKey) != SSH_OK) {
        // An encrypted key in an old format does not tell its public part.
        if (!QFile::exists(file) || !(key = readKey(file, nullptr)) || ssh_pki_export_privkey_to_pubkey(key, &publicKey) != SSH_OK)
            return SSH_AUTH_DENIED;
    }
    if (offered && ssh_key_cmp(offered, publicKey, SSH_KEY_CMP_PUBLIC) != 0)
        return SSH_AUTH_DENIED; // The certificate of another key.
    const int result =
        wait([&] { return ssh_userauth_try_publickey(session_, nullptr, offered ? offered : publicKey); });
    if (result != SSH_AUTH_SUCCESS)
        return result;
    if (!key && !(key = readKey(file, ppk ? &*ppk : nullptr)))
        return SSH_AUTH_DENIED;
    if (offered)
        ssh_pki_copy_cert_to_privkey(offered, key);
    return wait([&] { return ssh_userauth_publickey(session_, nullptr, key); });
}

ssh_key_struct* SshLogin::readKey(const QString& file, const PpkKey* ppk)
{
    const QByteArray path = file.toUtf8();
    ssh_key key = nullptr;
    const auto attempt = [&](const QByteArray& passphrase) {
        if (ppk)
            return ppk->read(passphrase, key);
        const char* password = passphrase.isNull() ? nullptr : passphrase.constData();
        return ssh_pki_import_privkey_file(path, password, nullptr, nullptr, &key) == SSH_OK
            ? KeyResult::Success : KeyResult::Passphrase;
    };
    if (attempt({}) != KeyResult::Passphrase)
        return key;
    SshQuestion question;
    question.title = QCoreApplication::translate("Muxora", "Passphrase of a private key");
    question.text = QDir::toNativeSeparators(file);
    question.prompts = {{QCoreApplication::translate("Muxora", "Passphrase")}};
    question.acceptText = QCoreApplication::translate("Muxora", "Log in");
    question.secret = u"passphrase/"_s + file;
    question.rememberText = QCoreApplication::translate("Muxora", "Remember passphrase");
    for (int i = 0; i < passphraseTries; ++i) {
        const auto answer = ask(question);
        if (!answer) {
            declined_ = false; // There may be other ways to log in.
            return nullptr;
        }
        const QByteArray passphrase = answer->texts.first().toUtf8();
        const KeyResult result = attempt(passphrase);
        judge(answer, result == KeyResult::Success ? SSH_AUTH_SUCCESS : SSH_AUTH_DENIED);
        if (result != KeyResult::Passphrase)
            return key;
        question.text = QDir::toNativeSeparators(file) + u"\n\n"_s
            + QCoreApplication::translate("Muxora", "That was not right. Try again.");
    }
    return nullptr;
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
