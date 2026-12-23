#include "ssh_forward.hpp"

#include "ssh_bridge.hpp"
#include "ssh_loop.hpp"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace muxora {

std::optional<SshForward> SshForward::parse(const QStringList& words)
{
    // An address in brackets may have colons of its own.
    static const QRegularExpression listening(u"^(?:(\\[[^\\]]*\\]|[^:\\[\\]]*):)?(\\d+)$"_s);
    static const QRegularExpression target(u"^(\\[[^\\]]*\\]|[^:\\[\\]]+):(\\d+)$"_s);
    const auto bare = [](QString address) { return address.startsWith(u'[') ? address.mid(1, address.size() - 2) : address; };
    SshForward forward;
    const auto from = listening.match(words.value(0));
    if (!from.hasMatch() || words.size() > 2)
        return {};
    forward.address = from.hasCaptured(1) && from.capturedView(1).isEmpty() ? u"*"_s : bare(from.captured(1));
    if (forward.address == "localhost"_L1)
        forward.address.clear();
    forward.port = from.captured(2).toInt();
    if (words.size() == 2) {
        const auto to = target.match(words.at(1));
        if (!to.hasMatch())
            return {};
        forward.host = bare(to.captured(1));
        forward.hostPort = to.captured(2).toInt();
    }
    return forward;
}

QString SshForward::text() const
{
    const QString from = address.isEmpty() ? QString::number(port) : address + u':' + QString::number(port);
    return host.isEmpty() ? from : from + u" → "_s + host + u':' + QString::number(hostPort);
}

SshListener::~SshListener()
{
    for (const Socket& socket : sockets_) {
        if (watched_)
            ssh_event_remove_fd(connection_.loop().event(), socket.get());
    }
}

bool SshListener::takeTurn()
{
    for (const Socket& socket : sockets_) {
        if (!watched_)
            ssh_event_add_fd(connection_.loop().event(), socket.get(), POLLIN, [](socket_t, int, void*) { return 0; }, nullptr);
        while (Socket client = acceptFrom(socket.get()))
            connection_.join(SshBridge::toServer(connection_, std::move(client), forward_.host, forward_.hostPort));
    }
    watched_ = true;
    return !connection_.lost();
}

} // namespace muxora
