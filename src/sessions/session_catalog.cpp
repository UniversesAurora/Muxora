#include "session_catalog.hpp"

#include "session_options.hpp"
#include "ssh/ssh_config.hpp"

#include <QCoreApplication>
#include <QDir>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

const auto prefix = u"session:"_s; // No address: what follows is no port.

} // namespace

SessionCatalog::SessionCatalog(const QString& userDirectory, const QString& sshDirectory, QObject* parent)
    : QObject(parent)
    , userDirectory_(userDirectory)
    , sshDirectory_(sshDirectory)
    , sessions_(userDirectory)
    , keys_(userDirectory, sshDirectory.isEmpty() ? SshConfig::userDirectory() : sshDirectory, sessions_)
    , hosts_((sshDirectory.isEmpty() ? SshConfig::userDirectory() : sshDirectory) + u"/config"_s)
    , hostSettings_(userDirectory, hosts_)
{
    connect(&hosts_, &SshHosts::changed, this, &SessionCatalog::remember);
    connect(&hosts_, &SshHosts::changed, this, &SessionCatalog::changed);
    connect(&hostSettings_, &HostSettings::changed, this, &SessionCatalog::changed);
    connect(&sessions_, &AppSessionStore::changed, this, &SessionCatalog::changed);
    remember();
}

void SessionCatalog::remember()
{
    for (const QString& host : hosts_.names())
        seen_.insert(host);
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

QString SessionCatalog::sessionId(const QString& reference)
{
    return reference.startsWith(prefix) ? reference.mid(prefix.size()) : QString();
}

bool SessionCatalog::isReference(const QString& text)
{
    return !sessionId(text).isEmpty() || SshTarget::parse(text);
}

QString SessionCatalog::referenceTo(const QString& text) const
{
    for (const auto& session : sessions_.sessions()) {
        if (session.name == text.trimmed())
            return reference(session.id);
    }
    const auto target = SshTarget::parse(text);
    return target ? target->text() : QString();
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
        const auto target = SshTarget::parse(reference);
        if (!target)
            return {};
        server = {reference, *target, hostSettings_.of(target->host)};
    }
    server.target.directory = sshDirectory_;
    server.target.userDirectory = userDirectory_;
    return server;
}

bool SessionCatalog::gone(const QString& reference) const
{
    const auto server = find(reference);
    return !server || (sessionId(reference).isEmpty() && seen_.contains(server->target.host) && !hosts_.names().contains(server->target.host));
}

} // namespace muxora
