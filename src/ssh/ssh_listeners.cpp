#include "ssh_listeners.hpp"

#include "ssh_bridge.hpp"
#include "ssh_loop.hpp"

#include <QCoreApplication>

namespace muxora {
namespace {

bool stopped(const SshForward& forward)
{
    return forward.route.traffic && forward.route.traffic->stopped;
}

} // namespace

SshLocalListener::~SshLocalListener()
{
    for (const Socket& socket : sockets_) {
        if (watched_)
            ssh_event_remove_fd(connection_.loop().event(), socket.get());
    }
}

bool SshLocalListener::takeTurn()
{
    if (stopped(forward_) || connection_.lost())
        return false;
    for (const Socket& socket : sockets_) {
        if (!watched_)
            ssh_event_add_fd(connection_.loop().event(), socket.get(), POLLIN, [](socket_t, int, void*) { return 0; }, nullptr);
        while (Socket client = acceptFrom(socket.get()))
            connection_.join(SshBridge::toServer(connection_, std::move(client), forward_.route));
    }
    watched_ = true;
    return true;
}

// As the protocol calls these two.
QByteArray SshRemoteListener::address() const
{
    return forward_.address.isEmpty() ? QByteArray("localhost") : forward_.address == u'*' ? QByteArray("") : forward_.address.toUtf8();
}

int SshRemoteListener::listen()
{
    const int result = connection_.askServer(this, [this] {
        return ssh_channel_listen_forward(connection_.session(), address(), forward_.port, &forward_.port);
    });
    if (result == SSH_OK) {
        step_ = Step::Listen;
        connection_.addForward(forward_);
    }
    return result;
}

QString SshRemoteListener::problem() const
{
    // The server does not say more than no.
    return ssh_is_connected(connection_.session())
        ? QCoreApplication::translate("Muxora", "The server refused. The port may be taken there, or the server may not allow forwarding.")
        : connection_.lastError();
}

bool SshRemoteListener::takeTurn()
{
    if (connection_.lost()) {
        if (step_ == Step::Ask && opened_)
            opened_(connection_.lastError());
        return false;
    }
    if (step_ == Step::Ask) {
        const int result = listen();
        if (result == SSH_AGAIN)
            return true; // Also when stopped: it may be too late to say no.
        if (opened_)
            opened_(result == SSH_OK ? QString() : problem());
        if (result != SSH_OK)
            return false;
    }
    if (step_ == Step::Listen && stopped(forward_)) {
        connection_.removeForward(forward_.port);
        step_ = Step::End;
    }
    return step_ == Step::Listen || connection_.askServer(this, [this] {
        return ssh_channel_cancel_forward(connection_.session(), address(), forward_.port);
    }) == SSH_AGAIN;
}

} // namespace muxora
