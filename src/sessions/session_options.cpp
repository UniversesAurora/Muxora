#include "session_options.hpp"

#include "sessions/ssh_config/ssh_config_edit.hpp"
#include "ssh/ssh_config.hpp"
#include "ssh/ssh_config_document.hpp"
#include "ssh/ssh_forward.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace muxora::session_options {

const QStringList& keywords()
{
    static const QStringList known = u"IdentityFile IdentitiesOnly ProxyCommand ForwardAgent ForwardX11 "
                                      "ForwardX11Trusted ForwardX11Timeout LocalForward RemoteForward DynamicForward ServerAliveInterval "
                                      "ServerAliveCountMax ConnectTimeout Compression StrictHostKeyChecking "
                                      "UserKnownHostsFile RequestTTY RemoteCommand SendEnv SetEnv CertificateFile IdentityAgent "
                                      "PreferredAuthentications Ciphers MACs KexAlgorithms HostKeyAlgorithms "
                                      "PubkeyAcceptedAlgorithms"_s.split(u' ');
    return known;
}

QString quoted(const QString& word)
{
    const bool plain = !word.isEmpty() && std::ranges::none_of(word, [](QChar c) { return u" \t#\"'\\"_s.contains(c); });
    return plain ? word : u'"' + QString(word).replace(u'\\', u"\\\\"_s).replace(u'"', u"\\\""_s) + u'"';
}

bool isValid(const QString& keyword, const QString& value)
{
    const auto line = ssh::Document::parse((keyword + u' ' + value).toUtf8()).lines.first();
    QStringList words;
    for (const ssh::Token& word : line.args)
        words << word.text;
    if (words.isEmpty() || line.openQuote)
        return false;
    if (keyword.endsWith("Forward"_L1)) {
        const auto forward = SshForward::parse(words);
        const bool hasTarget = forward && !forward->route.host.isEmpty();
        return std::ranges::any_of(words, [](const QString& word) { return word.contains(u'/'); }) // A socket, which has a path.
            || (forward && (keyword == "RemoteForward"_L1 || hasTarget == (keyword == "LocalForward"_L1)));
    }
    if (keyword == "SetEnv"_L1)
        return std::ranges::all_of(words, [](const QString& word) { return word.contains(u'='); });
    if (keyword == "SendEnv"_L1)
        return std::ranges::none_of(words, [](const QString& word) { return word.contains(u'='); });
    // As in readconf.c of OpenSSH. The rest are paths, names and commands.
    if (words.size() > 1 && keyword != "UserKnownHostsFile"_L1)
        return false;
    const auto flag = u"yes|no|true|false"_s;
    const auto time = u"none|(\\d+[smhdw]?)+"_s;
    static const QHash<QString, QString> forms{
        {u"IdentitiesOnly"_s, flag}, {u"ForwardX11"_s, flag}, {u"ForwardX11Trusted"_s, flag}, {u"ForwardX11Timeout"_s, time},
        {u"Compression"_s, u"yes|no"_s}, {u"StrictHostKeyChecking"_s, flag + u"|ask|off|accept-new"_s},
        {u"RequestTTY"_s, flag + u"|force|auto"_s}, {u"ServerAliveInterval"_s, time}, {u"ConnectTimeout"_s, time},
        {u"ServerAliveCountMax"_s, u"\\d+"_s}};
    const auto form = forms.constFind(keyword);
    return form == forms.cend()
        || QRegularExpression(QRegularExpression::anchoredPattern(*form), QRegularExpression::CaseInsensitiveOption).match(words.first()).hasMatch();
}

std::optional<bool> parseFlag(const QString& value)
{
    const auto lines = ssh::Document::parse(("Flag " + value).toUtf8()).lines;
    if (lines.isEmpty() || lines.first().openQuote || lines.first().args.size() != 1)
        return std::nullopt;
    const QString word = lines.first().args.first().text.toLower();
    if (word == "yes"_L1 || word == "true"_L1)
        return true;
    if (word == "no"_L1 || word == "false"_L1)
        return false;
    return std::nullopt;
}

bool inheritedX11(const ssh::Documents& docs, const QString& host)
{
    if (host.isEmpty())
        return false;
    return parseFlag(QString::fromUtf8(ssh::analyze(docs, host, "ForwardX11").value)).value_or(false);
}

bool effectiveX11(const AppSessionStore::Session& session, const ssh::Documents& docs)
{
    const QJsonArray values = session.options.value("ForwardX11"_L1).toArray();
    if (!values.isEmpty()) {
        if (const auto parsed = parseFlag(values.first().toString()))
            return *parsed;
    }
    const auto* sshTarget = std::get_if<SshTarget>(&session.target);
    return sshTarget ? inheritedX11(docs, sshTarget->host) : false;
}

void applyX11(QJsonObject& options, const QJsonObject& before, bool wanted, bool effectiveBefore,
              const ssh::Documents& docs, const QString& host)
{
    const auto x11 = u"ForwardX11"_s;
    if (wanted == effectiveBefore) {
        if (before.contains(x11))
            options.insert(x11, before.value(x11));
        else
            options.remove(x11);
    } else if (wanted) {
        options.insert(x11, QJsonArray{u"yes"_s});
    } else if (inheritedX11(docs, host)) {
        options.insert(x11, QJsonArray{u"no"_s});
    } else {
        options.remove(x11);
    }
}

QStringList lines(const QJsonObject& options)
{
    QStringList result;
    for (auto it = options.begin(); it != options.end(); ++it) {
        for (const QJsonValue value : it->toArray())
            result << it.key() + u' ' + value.toString();
    }
    return result;
}

std::optional<QJsonObject> read(const QString& text, QString* error)
{
    QJsonObject options;
    for (const ssh::Line& line : ssh::Document::parse(text.toUtf8()).lines) {
        if (line.kind == ssh::Kind::Blank || line.kind == ssh::Kind::Comment)
            continue;
        const auto keyword = std::ranges::find_if(keywords(), [&](const QString& known) { return known.toLower().toUtf8() == line.key; });
        if (keyword == keywords().end() || *keyword == "ForwardX11"_L1 || !isValid(*keyword, QString::fromUtf8(line.value()))) {
            *error = QCoreApplication::translate("Muxora", "A session cannot have this option: %1").arg(QString::fromUtf8(line.raw).trimmed());
            return {};
        }
        QJsonArray values = options[*keyword].toArray();
        values.append(QString::fromUtf8(line.value()));
        options[*keyword] = values;
    }
    return options;
}

AppSessionStore::Session copyOf(const SshConfig& config)
{
    AppSessionStore::Session session;
    SshTarget target{.host = config.host(), .user = config.value("user"), .port = config.value("port").toInt()};
    if (const QString jumps = config.value("proxyjump"); !jumps.isEmpty() && jumps != "none"_L1)
        target.jumps = jumps.split(u',');
    session.target = target;
    for (const QString& keyword : keywords()) {
        const bool command = keyword.endsWith("Command"_L1); // The rest of its line, whatever is in it.
        QJsonArray values;
        for (QStringList words : config.lines(keyword.toLower().toUtf8())) {
            if (keyword == "ProxyCommand"_L1 && words.first() == "none"_L1)
                continue;
            if (!command)
                std::ranges::transform(words, words.begin(), quoted);
            values.append(words.join(u' '));
        }
        if (!values.isEmpty())
            session.options.insert(keyword, values);
    }
    return session;
}

} // namespace muxora::session_options
