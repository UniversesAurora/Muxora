#include "session_options.hpp"

#include "ssh/ssh_config.hpp"
#include "ssh/ssh_config_document.hpp"

#include <QCoreApplication>
#include <QJsonArray>

using namespace Qt::StringLiterals;

namespace muxora::session_options {

const QStringList& keywords()
{
    static const QStringList known = u"IdentityFile IdentitiesOnly ProxyCommand ForwardAgent ForwardX11 "
                                      "ForwardX11Trusted LocalForward RemoteForward DynamicForward ServerAliveInterval "
                                      "ServerAliveCountMax ConnectTimeout Compression StrictHostKeyChecking "
                                      "UserKnownHostsFile RequestTTY RemoteCommand SetEnv CertificateFile IdentityAgent "
                                      "PreferredAuthentications Ciphers MACs KexAlgorithms HostKeyAlgorithms "
                                      "PubkeyAcceptedAlgorithms"_s.split(u' ');
    return known;
}

QString quoted(const QString& word)
{
    const bool plain = !word.isEmpty() && std::ranges::none_of(word, [](QChar c) { return u" \t#\"'\\"_s.contains(c); });
    return plain ? word : u'"' + QString(word).replace(u'\\', u"\\\\"_s).replace(u'"', u"\\\""_s) + u'"';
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
        if (keyword == keywords().end() || line.args.isEmpty()) {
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
    session.target = {.host = config.host(), .user = config.value("user"), .port = config.value("port").toInt()};
    if (const QString jumps = config.value("proxyjump"); !jumps.isEmpty() && jumps != "none"_L1)
        session.target.jumps = jumps.split(u',');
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
