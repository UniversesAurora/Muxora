#include "ssh_forward.hpp"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace muxora {

std::optional<SshForward> SshForward::parse(const QStringList& words)
{
    // An address in brackets may have colons of its own.
    static const QRegularExpression listening(u"^(?:(\\[[^\\]]*\\]|[^:\\[\\]]*):)?(\\d+)$"_s);
    static const QRegularExpression target(u"^(\\[[^\\]]*\\]|[^:\\[\\]]+):(\\d+)$"_s);
    const auto bare = [](const QString& address) { return address.startsWith(u'[') ? address.mid(1, address.size() - 2) : address; };
    SshForward forward;
    const auto from = listening.match(words.value(0));
    if (!from.hasMatch() || words.size() > 2)
        return {};
    forward.address = from.hasCaptured(1) && from.capturedView(1).isEmpty() ? u"*"_s : bare(from.captured(1));
    forward.port = from.captured(2).toInt();
    if (words.size() == 2) {
        const auto to = target.match(words.at(1));
        if (!to.hasMatch())
            return {};
        forward.route.host = bare(to.captured(1));
        forward.route.port = to.captured(2).toInt();
    }
    if (forward.port > 65535 || forward.route.port > 65535)
        return {};
    return forward;
}

QStringList SshForward::words() const
{
    const auto joined = [](const QString& host, int port) {
        return (host.contains(u':') ? u'[' + host + u']' : host) + u':' + QString::number(port);
    };
    QStringList words{address.isEmpty() ? QString::number(port) : joined(address, port)};
    if (!route.host.isEmpty())
        words << joined(route.host, route.port);
    return words;
}

QByteArray SshForward::serverAddress() const
{
    return address.isEmpty() ? QByteArray("localhost") : address == u'*' ? QByteArray("") : address.toUtf8();
}

} // namespace muxora
