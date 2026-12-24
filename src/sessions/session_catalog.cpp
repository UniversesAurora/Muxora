#include "session_catalog.hpp"

#include "session_options.hpp"
#include "ssh/ssh_config.hpp"

#include <QCoreApplication>
#include <QDir>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

// Neither is an address: what follows the first is no port.
const auto prefix = u"session:"_s;
const auto hostPrefix = u"host::"_s;

} // namespace

SessionCatalog::SessionCatalog(const QString& userDirectory, const QString& sshDirectory, QObject* parent)
    : QObject(parent)
    , userDirectory_(userDirectory)
    , sshDirectory_(QDir::cleanPath(sshDirectory.isEmpty() ? SshConfig::userDirectory() : sshDirectory))
    , ownSshDirectory_(sshDirectory)
    , sessions_(userDirectory)
    , keys_(userDirectory, sshDirectory_, sessions_)
    , hosts_(configFile(), managedConfigFile())
    , hostSettings_(userDirectory, hosts_)
{
    connect(&hosts_, &SshHosts::changed, this, &SessionCatalog::changed);
    connect(&hostSettings_, &HostSettings::changed, this, &SessionCatalog::changed);
    connect(&sessions_, &AppSessionStore::changed, this, &SessionCatalog::changed);
}

QStringList SessionCatalog::problems() const
{
    QStringList result;
    if (!hosts_.unreadable().isEmpty()) {
        QStringList files;
        for (const QString& file : hosts_.unreadable())
            files << QDir::toNativeSeparators(file);
        result << QCoreApplication::translate("Muxora", "Some hosts may be missing. This cannot be read: %1").arg(files.join(u", "_s));
    }
    if (!hostSettings_.problem().isEmpty())
        result << hostSettings_.problem();
    const auto& files = sessions_.problems();
    for (auto it = files.begin(); it != files.end(); ++it)
        result << QDir::toNativeSeparators(it.key()) + u": "_s + it.value();
    return result;
}

QString SessionCatalog::reference(const QString& sessionId)
{
    return prefix + sessionId;
}

QString SessionCatalog::hostReference(const QString& host)
{
    return hostPrefix + host;
}

QString SessionCatalog::sessionId(const QString& reference)
{
    return reference.startsWith(prefix) ? reference.mid(prefix.size()) : QString();
}

bool SessionCatalog::isReference(const QString& text)
{
    return !sessionId(text).isEmpty() || SshTarget::parse(text.startsWith(hostPrefix) ? text.mid(hostPrefix.size()) : text);
}

QString SessionCatalog::withHost(const QString& reference, const QString& from, const QString& to)
{
    auto target = reference.startsWith(hostPrefix) ? SshTarget::parse(reference.mid(hostPrefix.size())) : std::nullopt;
    if (!target || target->host != from)
        return reference;
    target->host = to;
    return hostReference(target->text());
}

QString SessionCatalog::referenceTo(const QString& text) const
{
    for (const auto& session : sessions_.sessions()) {
        if (session.name == text.trimmed())
            return reference(session.id);
    }
    const auto target = SshTarget::parse(text);
    if (!target)
        return {};
    return hosts_.names().contains(target->host) ? hostReference(target->text()) : target->text();
}

std::optional<SessionCatalog::Server> SessionCatalog::find(const QString& reference) const
{
    Server server;
    if (const QString id = sessionId(reference); !id.isEmpty()) {
        const auto session = sessions_.sessions().constFind(id);
        if (session == sessions_.sessions().constEnd())
            return {};
        server = {session->name, session->target, session->settings};
        server.target.options = session_options::lines(session->options);
    } else {
        const bool isHost = reference.startsWith(hostPrefix);
        const auto target = SshTarget::parse(isHost ? reference.mid(hostPrefix.size()) : reference);
        // It may be in a file that cannot be read now.
        if (!target || (isHost && !hosts_.names().contains(target->host) && hosts_.unreadable().isEmpty()))
            return {};
        server = {target->text(), *target, hostSettings_.of(target->host)};
    }
    server.target.directory = ownSshDirectory_;
    server.target.userDirectory = userDirectory_;
    return server;
}

} // namespace muxora
