#include "ssh_bridge.hpp"

#include "ssh_loop.hpp"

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

} // namespace

// Somebody on a thread of their own, as finding an address may take long.
struct SshBridge::Connecting {
    std::mutex mutex;
    std::optional<Socket> result;
    bool forbidden = false; // Known once there is a result.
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
        // The loops are there until the process ends.
        std::thread([state = connecting_, host = route_.host, port = route_.port, own = route_.toThisComputer,
                     &loop = connection_.loop()] {
            QString error;
            TcpOptions options;
            if (!own)
                options.allows = [&](const QHostAddress& address) {
                    const bool here = isThisComputer(address);
                    state->forbidden = state->forbidden || here;
                    return !here;
                };
            Socket socket = connectTcp(host, port, options, state->stop.get_token(), &error);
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
