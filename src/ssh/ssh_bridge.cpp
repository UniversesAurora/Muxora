#include "ssh_bridge.hpp"

#include "keys/agent_pipe.hpp"
#include "local_socket.hpp"
#include "ssh_loop.hpp"
#include "x11/x11_greeting.hpp"
#include "x11/x11_server.hpp"

#include <QCoreApplication>
#include <QDataStream>
#include <QDeadlineTimer>
#include <QHostAddress>
#include <QNetworkInterface>
#include <array>
#include <mutex>
#include <thread>

#ifdef Q_OS_WIN
#include <winsock2.h>
#else
#include <poll.h>
#endif

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

bool isThisComputer(QHostAddress address)
{
    bool four = false;
    if (const quint32 inside = address.toIPv4Address(&four); four)
        address = QHostAddress(inside); // It may be written as an IPv6 one.
    return address.isLoopback() || address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6
        || QNetworkInterface::allAddresses().contains(address);
}

constexpr int chunk = 64 * 1024;
thread_local std::array<char, chunk> buffer; // Many bridges share few threads.

// As ssh says it to an agent, see PROTOCOL.agent of OpenSSH. libssh does not
// give away what the server has signed, so others could not believe it.
bool tellOfServer(Socket::Handle agent, const QByteArray& session)
{
    QByteArray message, framed;
    QDataStream(&message, QIODevice::WriteOnly) << quint8(27) << "session-bind@openssh.com"_ba << ""_ba << session << ""_ba << quint8(1);
    QDataStream output(&framed, QIODevice::WriteOnly); // A temporary one would take the bytes for a text that ends at a zero.
    output << message;
    constexpr char agreed = 6;
    char reply[5]; // With its length.
    int got = 0;
    if (writeSocket(agent, framed.constData(), int(framed.size())).bytes != framed.size())
        return false;
    for (const QDeadlineTimer latest(std::chrono::seconds(5)); got < int(sizeof reply) && !latest.hasExpired();) {
        waitForSocket(agent, false, 1000);
        const Moved moved = readSocket(agent, reply + got, int(sizeof reply) - got);
        if (moved.over)
            return false;
        got += moved.bytes;
    }
    return got == int(sizeof reply) && reply[4] == agreed;
}

} // namespace

struct SshBridge::Connecting {
    std::mutex mutex;
    std::optional<Socket> result;
    // Known once there is a result.
    bool forbidden = false;
    std::shared_ptr<X11Server> x11;
    QByteArray cookie; // That lets into it.
    QString error;
    std::stop_source stop;
};

SshBridge::SshBridge(SshConnection& connection, bool socketFirst, const SshRoute& route)
    : connection_(connection), socketFirst_(socketFirst), route_(route),
      step_(route.host.isEmpty() ? Step::Ask : Step::Open), proxy_(route.user, route.password)
{
    if (route_.traffic)
        ++route_.traffic->connections;
}

std::shared_ptr<SshBridge> SshBridge::toServer(SshConnection& connection, Socket socket, const SshRoute& route, Opened opened)
{
    std::shared_ptr<SshBridge> bridge(new SshBridge(connection, true, route));
    bridge->socket_ = std::move(socket);
    bridge->opened_ = std::move(opened);
    return bridge;
}

std::shared_ptr<SshBridge> SshBridge::fromServer(SshConnection& connection, ssh_channel channel, const SshRoute& route)
{
    std::shared_ptr<SshBridge> bridge(new SshBridge(connection, false, route));
    bridge->useChannel(channel);
    return bridge;
}

std::shared_ptr<SshBridge> SshBridge::toAgent(SshConnection& connection, ssh_channel channel, const QString& path, const QByteArray& session)
{
    std::shared_ptr<SshBridge> bridge(new SshBridge(connection, false, {}));
    bridge->step_ = Step::Open;
    bridge->connect_ = [path, session](Connecting&) {
        Socket agent = connectLocal(path);
        // Else it would take the server for Muxora itself.
        if (agent && path.contains(agentPipePrefix) && !tellOfServer(agent.get(), session))
            return Socket();
        return agent;
    };
    bridge->useChannel(channel);
    return bridge;
}

std::shared_ptr<SshBridge> SshBridge::toX11(SshConnection& connection, ssh_channel channel, const QByteArray& cookie, bool trusted)
{
    std::shared_ptr<SshBridge> bridge(new SshBridge(connection, false, {}));
    bridge->cookie_ = cookie;
    bridge->connect_ = [trusted](Connecting& state) {
        const auto server = X11Server::get(&state.error);
        const auto real = server ? server->cookie(trusted) : std::nullopt;
        if (!real) {
            if (server)
                state.error = QCoreApplication::translate("Muxora", "The X server does not let in programs that are not trusted. ForwardX11Trusted lets them do everything.");
            return Socket();
        }
        state.cookie = *real;
        state.x11 = server;
        return connectTcp(server->host(), server->port(), {}, state.stop.get_token(), &state.error);
    };
    bridge->useChannel(channel);
    return bridge;
}

SshBridge::~SshBridge()
{
    if (connecting_)
        connecting_->stop.request_stop();
    waitFor(0);
    if (channel_)
        ssh_channel_free(channel_);
    if (route_.traffic)
        --route_.traffic->connections;
}

void SshBridge::useChannel(ssh_channel channel)
{
    channel_ = channel;
    callbacks_.userdata = this;
    // Takes nothing, so that the server sends no more than can be passed on.
    callbacks_.channel_data_function = [](ssh_session, ssh_channel, void*, uint32_t, int, void* self) {
        static_cast<SshBridge*>(self)->arrived_ = true;
        return 0;
    };
    ssh_callbacks_init(&callbacks_);
    ssh_set_channel_callbacks(channel_, &callbacks_);
}

bool SshBridge::takeTurn()
{
    if (connection_.lost()) {
        if (opened_)
            opened_(connection_.lastError());
        return false;
    }
    if (route_.traffic && route_.traffic->stopped)
        return false;
    if ((step_ == Step::Ask && !ask()) || (step_ == Step::Open && !open())) {
        toSocket(); // Why not.
        toChannel();
        return false;
    }
    toSocket();
    toChannel();
    if (broken_)
        return false;
    if (step_ != Step::Joined) {
        waitFor(short((step_ == Step::Ask && socketFirst_ ? POLLIN : 0) | (unwritten_.isEmpty() ? 0 : POLLOUT)));
        return true;
    }
    if ((unwritten_.isEmpty() && !arrived_ && (ssh_channel_is_closed(channel_) || (channelEnded_ && socketEnded_ && unsent_.isEmpty()))))
        return false;
    waitFor(short((socketEnded_ || !unsent_.isEmpty() || ssh_channel_window_size(channel_) == 0 ? 0 : POLLIN) | (unwritten_.isEmpty() ? 0 : POLLOUT)));
    return true;
}

bool SshBridge::ask()
{
    if (socketFirst_) {
        const Moved moved = readSocket(socket_.get(), buffer.data(), chunk);
        if (moved.over)
            return false;
        asked_.append(buffer.data(), moved.bytes);
    } else if (std::exchange(arrived_, false)) {
        asked_.append(buffer.data(), std::max(0, ssh_channel_read_nonblocking(channel_, buffer.data(), chunk, 0)));
    } else if (ssh_channel_is_eof(channel_)) {
        return false;
    }
    if (!cookie_.isEmpty()) {
        const auto check = x11_greeting::check(asked_, cookie_);
        if (check == x11_greeting::Check::Right)
            step_ = Step::Open;
        return check != x11_greeting::Check::Wrong;
    }
    answer(proxy_.take(asked_));
    if (proxy_.state() == ProxyConversation::State::Asked) {
        route_.host = proxy_.host();
        route_.port = proxy_.port();
        step_ = Step::Open;
    }
    return proxy_.state() != ProxyConversation::State::Failed;
}

bool SshBridge::open()
{
    const std::optional<Result> done = socketFirst_ ? openChannel() : openSocket();
    if (!done)
        return true;
    if (opened_)
        std::exchange(opened_, {})(*done == Result::Connected ? QString() : connection_.lastError());
    if (proxy_.state() == ProxyConversation::State::Asked)
        answer(proxy_.answer(*done));
    if (!cookie_.isEmpty()) {
        if (*done != Result::Connected)
            answer(x11_greeting::refusal(asked_, connecting_->error));
        else
            asked_ = x11_greeting::withCookie(asked_, connecting_->cookie);
        if (connecting_->x11)
            connection_.keep(connecting_->x11);
    }
    if (*done != Result::Connected)
        return false;
    // What came right after the question is for the other end.
    (socketFirst_ ? unsent_ : unwritten_) += std::exchange(asked_, {});
    step_ = Step::Joined;
    return true;
}

std::optional<SshBridge::Result> SshBridge::openChannel()
{
    if (!channel_)
        useChannel(ssh_channel_new(connection_.session()));
    const int result = ssh_channel_open_forward(channel_, route_.host.toUtf8().constData(), route_.port, "127.0.0.1", 0);
    if (result == SSH_AGAIN)
        return {};
    return result == SSH_OK ? Result::Connected : Result::Unreachable;
}

std::optional<SshBridge::Result> SshBridge::openSocket()
{
    if (!connecting_) {
        connecting_ = std::make_shared<Connecting>();
        if (!connect_)
            connect_ = [route = route_](Connecting& state) {
                TcpOptions options;
                if (!route.toThisComputer)
                    options.allows = [&](const QHostAddress& address) {
                        const bool here = isThisComputer(address);
                        state.forbidden = state.forbidden || here;
                        return !here;
                    };
                return connectTcp(route.host, route.port, options, state.stop.get_token(), &state.error);
            };
        // The loops are there until the process ends.
        std::thread([state = connecting_, connect = connect_, &loop = connection_.loop()] {
            Socket socket = connect(*state);
            {
                const std::lock_guard lock(state->mutex);
                state->result = std::move(socket);
            }
            loop.post([] {});
        }).detach();
    }
    const std::lock_guard lock(connecting_->mutex);
    if (!connecting_->result)
        return {};
    socket_ = std::move(*connecting_->result);
    return socket_ ? Result::Connected : connecting_->forbidden ? Result::Forbidden : Result::Unreachable;
}

// To the one who asks.
void SshBridge::answer(const QByteArray& bytes)
{
    (socketFirst_ ? unwritten_ : unsent_) += bytes;
}

void SshBridge::toSocket()
{
    for (;;) {
        if (!unwritten_.isEmpty()) {
            const Moved moved = writeSocket(socket_.get(), unwritten_.constData(), int(unwritten_.size()));
            broken_ = broken_ || moved.over;
            unwritten_.remove(0, moved.bytes);
            if (broken_ || !unwritten_.isEmpty())
                return;
        }
        if (!arrived_ || step_ != Step::Joined)
            break;
        const int count = ssh_channel_read_nonblocking(channel_, buffer.data(), chunk, 0);
        if (count > 0) {
            unwritten_ = QByteArray(buffer.data(), count);
            if (route_.traffic)
                route_.traffic->fromServer += count;
        } else {
            arrived_ = false;
        }
    }
    if (step_ == Step::Joined && !channelEnded_ && ssh_channel_is_eof(channel_)) {
        channelEnded_ = true;
        endWriting(socket_.get());
    }
}

void SshBridge::toChannel()
{
    while (channel_ && ssh_channel_is_open(channel_)) {
        // More would wait for the server.
        const int size = int(std::min<uint32_t>(chunk, ssh_channel_window_size(channel_)));
        if (!unsent_.isEmpty()) {
            const int sent = size ? ssh_channel_write(channel_, unsent_.constData(), uint32_t(std::min<qsizetype>(size, unsent_.size()))) : 0;
            broken_ = broken_ || sent < 0;
            if (sent <= 0) // Such as while new keys are agreed on.
                return;
            unsent_.remove(0, sent);
            if (route_.traffic)
                route_.traffic->toServer += sent;
            continue;
        }
        if (size == 0 || socketEnded_ || step_ != Step::Joined)
            return;
        const Moved moved = readSocket(socket_.get(), buffer.data(), size);
        unsent_ = QByteArray(buffer.data(), moved.bytes);
        if (moved.over) {
            socketEnded_ = true;
            ssh_channel_send_eof(channel_);
        } else if (moved.bytes == 0) {
            return;
        }
    }
}

void SshBridge::waitFor(short events)
{
    if (events == waitingFor_)
        return;
    // libssh cannot change what is there.
    if (waitingFor_)
        ssh_event_remove_fd(connection_.loop().event(), socket_.get());
    waitingFor_ = events;
    if (events)
        ssh_event_add_fd(connection_.loop().event(), socket_.get(), events, [](socket_t, int, void*) { return 0; }, nullptr);
}

} // namespace muxora
