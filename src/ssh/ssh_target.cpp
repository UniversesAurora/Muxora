#include "ssh_target.hpp"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace muxora {

std::optional<SshTarget> SshTarget::parse(const QString& text)
{
    // No colon in the name: what follows it would be a password, which must
    // not end up in titles and the saved layout.
    static const QRegularExpression format(
        uR"(^(?:([^\s@:]+(?:@[^\s@:]+)*)@)?(?:\[([0-9A-Fa-f:.%\w]+)\]|([^\s@:\[\]]+)|([0-9A-Fa-f]*:[0-9A-Fa-f:.]*:[0-9A-Fa-f:.]*))(?::(\d{1,5}))?$)"_s);
    const auto match = format.match(text.trimmed());
    if (!match.hasMatch())
        return std::nullopt;
    SshTarget target;
    target.user = match.captured(1);
    target.host = match.captured(2) + match.captured(3) + match.captured(4);
    target.port = match.captured(5).toInt();
    // Read as an option by programs that get it on their command line.
    if (target.host.startsWith(u'-') || target.user.startsWith(u'-') || target.port > 65535)
        return std::nullopt;
    return target;
}

QString SshTarget::text() const
{
    QString result = user.isEmpty() ? QString() : user + u'@';
    result += host.contains(u':') && port ? u'[' + host + u']' : host;
    return port ? result + u':' + QString::number(port) : result;
}

} // namespace muxora
