#include "session_catalog.hpp"

#include "session_options.hpp"
#include "session_tree.hpp"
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

bool SessionCatalog::isSshReference(const QString& text)
{
    return !sessionId(text).isEmpty() || SshTarget::parse(text.startsWith(hostPrefix) ? text.mid(hostPrefix.size()) : text);
}

QString SessionCatalog::withHost(const QString& reference, const QString& from, const QString& to)
{
    if (reference == hostPrefix + from)
        return hostPrefix + to;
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
    const auto target = session_target::parse(text);
    if (!target)
        return {};
    const auto* ssh = std::get_if<SshTarget>(&*target);
    return ssh && hosts_.names().contains(ssh->host) ? hostReference(ssh->text()) : session_target::text(*target);
}

bool SessionCatalog::keepsIcon(const QString& reference)
{
    return reference.startsWith(prefix) || reference.startsWith(hostPrefix);
}

QString SessionCatalog::configuredHost(const QString& reference) const
{
    const QString alias = reference.startsWith(hostPrefix) ? reference.mid(hostPrefix.size()) : QString();
    return hosts_.names().contains(alias) ? alias : QString();
}

bool SessionCatalog::aliasTaken(const QString& alias, const QString& ignoreSessionId) const
{
    if (alias.isEmpty())
        return false;
    if (hosts_.names().contains(alias, Qt::CaseInsensitive))
        return true;
    return std::ranges::any_of(sessions_.sessions(), [&](const AppSessionStore::Session& other) {
        return other.id != ignoreSessionId && other.alias.compare(alias, Qt::CaseInsensitive) == 0;
    });
}

QString SessionCatalog::hostKeyFor(const QString& reference) const
{
    if (!reference.startsWith(hostPrefix))
        return {};
    // Exact aliases from the SSH config index take precedence so names like
    // "box:2222", "user@box" or "-weird" keep their own overrides key.
    if (const QString alias = configuredHost(reference); !alias.isEmpty())
        return alias;
    const auto target = SshTarget::parse(reference.mid(hostPrefix.size()));
    return target ? target->host : QString();
}

QString SessionCatalog::effectiveColor(const QString& reference) const
{
    if (const QString id = sessionId(reference); !id.isEmpty()) {
        const auto session = sessions_.sessions().constFind(id);
        if (session == sessions_.sessions().constEnd())
            return {};
        if (!session->color.isEmpty())
            return session->color;
        return session_tree::effectiveColor(sessions_.tree(), session_tree::find(sessions_.tree(), id), {});
    }
    if (const QString host = hostKeyFor(reference); !host.isEmpty())
        return hostSettings_.color(host);
    return {};
}

bool SessionCatalog::setIcon(const QString& reference, const QString& icon, QString* error)
{
    Q_ASSERT(keepsIcon(reference));
    const QString id = sessionId(reference);
    if (id.isEmpty()) {
        const QString host = hostKeyFor(reference);
        return !host.isEmpty() && hostSettings_.setIcon(host, icon, error);
    }
    const auto session = sessions_.sessions().constFind(id);
    if (session == sessions_.sessions().constEnd())
        return true; // Deleted meanwhile.
    AppSessionStore::Session after = *session;
    after.icon = icon;
    return sessions_.update(*session, after, error);
}

bool SessionCatalog::setColor(const QString& reference, const QString& color, QString* error)
{
    Q_ASSERT(keepsIcon(reference));
    const QString id = sessionId(reference);
    if (id.isEmpty()) {
        const QString host = hostKeyFor(reference);
        return !host.isEmpty() && hostSettings_.setColor(host, color, error);
    }
    const auto session = sessions_.sessions().constFind(id);
    if (session == sessions_.sessions().constEnd())
        return true; // Deleted meanwhile.
    AppSessionStore::Session after = *session;
    after.color = color;
    return sessions_.update(*session, after, error);
}

bool SessionCatalog::setSetting(const QString& reference, const QString& id, const QJsonValue& value, QString* error)
{
    Q_ASSERT(keepsIcon(reference));
    const QString ownId = sessionId(reference);
    if (ownId.isEmpty()) {
        const QString host = hostKeyFor(reference);
        return !host.isEmpty() && hostSettings_.setSetting(host, id, value, error);
    }
    const auto session = sessions_.sessions().constFind(ownId);
    if (session == sessions_.sessions().constEnd())
        return true; // Deleted meanwhile.
    AppSessionStore::Session after = *session;
    if (value.isUndefined())
        after.settings.remove(id);
    else
        after.settings.insert(id, value);
    return sessions_.update(*session, after, error);
}

bool SessionCatalog::setFavorite(const QString& reference, bool favorite, QString* error)
{
    Q_ASSERT(keepsIcon(reference));
    const QString id = sessionId(reference);
    if (id.isEmpty()) {
        const QString host = hostKeyFor(reference);
        return !host.isEmpty() && hostSettings_.setFavorite(host, favorite, error);
    }
    const auto session = sessions_.sessions().constFind(id);
    if (session == sessions_.sessions().constEnd())
        return true; // Deleted meanwhile.
    AppSessionStore::Session after = *session;
    after.favorite = favorite;
    return sessions_.update(*session, after, error);
}

std::optional<SessionCatalog::Server> SessionCatalog::find(const QString& reference) const
{
    Server server;
    if (const QString id = sessionId(reference); !id.isEmpty()) {
        const auto session = sessions_.sessions().constFind(id);
        if (session == sessions_.sessions().constEnd())
            return {};
        server = {session->name, session->target, session->settings, session->icon, session->color};
        if (auto* ssh = std::get_if<SshTarget>(&server.target))
            ssh->options = session_options::lines(session->options);
    } else if (const auto device = session_target::parse(reference); device && !std::holds_alternative<SshTarget>(*device)) {
        server = {session_target::text(*device), *device, {}};
    } else {
        const bool isHost = reference.startsWith(hostPrefix);
        const QString raw = isHost ? reference.mid(hostPrefix.size()) : reference;
        const bool exactAlias = isHost && hosts_.names().contains(raw);
        const auto target = SshTarget::parse(raw);
        // An exact alias such as "box:2222" or "-weird" must not silently connect
        // as another parsed host/port.
        if (!target || (exactAlias && (target->host != raw || !target->user.isEmpty() || target->port != 0))
            || (isHost && !exactAlias && !hosts_.names().contains(target->host) && hosts_.unreadable().isEmpty()))
            return {};
        const QString hostKey = exactAlias ? raw : target->host;
        server = {target->text(), *target, hostSettings_.of(hostKey), hostSettings_.icon(hostKey), hostSettings_.color(hostKey)};
    }
    if (auto* ssh = std::get_if<SshTarget>(&server.target)) {
        ssh->directory = ownSshDirectory_;
        ssh->userDirectory = userDirectory_;
    }
    return server;
}

} // namespace muxora
