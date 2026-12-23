#include "ssh_bridge.hpp"

#include "ssh_loop.hpp"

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

constexpr int chunk = 64 * 1024;
thread_local std::array<char, chunk> buffer; // Many bridges share few threads.

} // namespace

// Somebody on a thread of their own, as finding an address may take long.
struct SshBridge::Connecting {
    std::mutex mutex;
    std::optional<Socket> result;
    std::stop_source stop;
};

SshBridge::SshBridge(SshConnection& connection, bool socketFirst, const QString& host, int port)
    : connection_(connection), socketFirst_(socketFirst), host_(host), port_(port),
      step_(host.isEmpty() ? Step::Ask : Step::Open)
{
}

std::shared_ptr<SshBridge> SshBridge::toServer(SshConnection& connection, Socket socket, const QString& host, int port,
                                               Opened opened)
{
    std::shared_ptr<SshBridge> bridge(new SshBridge(connection, true, host, port));
    bridge->socket_ = std::move(socket);
    bridge->opened_ = std::move(opened);
    return bridge;
}

std::shared_ptr<SshBridge> SshBridge::fromServer(SshConnection& connection, ssh_channel channel, const QString& host, int port)
{
    std::shared_ptr<SshBridge> bridge(new SshBridge(connection, false, host, port));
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
    if ((step_ == Step::Ask && !ask()) || (step_ == Step::Open && !open()))
        return false;
    if (step_ != Step::Joined) {
        waitFor(step_ == Step::Ask && socketFirst_ ? POLLIN : 0);
        return true;
    }
    toSocket();
    toChannel();
    if (broken_ || (unwritten_.isEmpty() && !arrived_ && (ssh_channel_is_closed(channel_) || (channelEnded_ && socketEnded_))))
        return false;
    waitFor(short((socketEnded_ || ssh_channel_window_size(channel_) == 0 ? 0 : POLLIN) | (unwritten_.isEmpty() ? 0 : POLLOUT)));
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
    answer(socks_.take(asked_));
    if (socks_.state() == SocksConversation::State::Asked) {
        host_ = socks_.host();
        port_ = socks_.port();
        step_ = Step::Open;
    }
    return socks_.state() != SocksConversation::State::Failed;
}

bool SshBridge::open()
{
    const std::optional<bool> done = socketFirst_ ? openChannel() : openSocket();
    if (!done)
        return true;
    if (opened_)
        std::exchange(opened_, {})(*done ? QString() : connection_.lastError());
    if (socks_.state() == SocksConversation::State::Asked)
        answer(socks_.answer(*done));
    if (!*done)
        return false;
    // What came right after the question is for the other end.
    if (!socketFirst_)
        unwritten_ = std::exchange(asked_, {});
    step_ = Step::Joined;
    return true;
}

std::optional<bool> SshBridge::openChannel()
{
    if (!channel_)
        useChannel(ssh_channel_new(connection_.session()));
    const int result = ssh_channel_open_forward(channel_, host_.toUtf8().constData(), port_, "127.0.0.1", 0);
    return result == SSH_AGAIN ? std::nullopt : std::optional(result == SSH_OK);
}

std::optional<bool> SshBridge::openSocket()
{
    if (!connecting_) {
        connecting_ = std::make_shared<Connecting>();
        // The loops are there until the process ends.
        std::thread([state = connecting_, host = host_, port = port_, &loop = connection_.loop()] {
            QString error;
            Socket socket = connectTcp(host, port, {}, state->stop.get_token(), &error);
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
    return bool(socket_);
}

// A few bytes to the one who asks, before anything else goes there.
void SshBridge::answer(const QByteArray& bytes)
{
    if (bytes.isEmpty())
        return;
    if (socketFirst_)
        broken_ = writeSocket(socket_.get(), bytes.constData(), int(bytes.size())).over;
    else
        ssh_channel_write(channel_, bytes.constData(), uint32_t(bytes.size()));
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
        if (!arrived_)
            break;
        const int count = ssh_channel_read_nonblocking(channel_, buffer.data(), chunk, 0);
        if (count > 0)
            unwritten_ = QByteArray(buffer.data(), count);
        else
            arrived_ = false;
    }
    if (!channelEnded_ && ssh_channel_is_eof(channel_)) {
        channelEnded_ = true;
        endWriting(socket_.get());
    }
}

void SshBridge::toChannel()
{
    while (!socketEnded_ && !ssh_channel_is_closed(channel_)) {
        // More would wait for the server.
        const int size = int(std::min<uint32_t>(chunk, ssh_channel_window_size(channel_)));
        if (size == 0)
            return;
        if (!asked_.isEmpty()) {
            const QByteArray next = asked_.first(std::min<qsizetype>(size, asked_.size()));
            ssh_channel_write(channel_, next.constData(), uint32_t(next.size()));
            asked_.remove(0, next.size());
            continue;
        }
        const Moved moved = readSocket(socket_.get(), buffer.data(), size);
        if (moved.bytes > 0) {
            ssh_channel_write(channel_, buffer.data(), uint32_t(moved.bytes));
        } else if (moved.over) {
            socketEnded_ = true;
            ssh_channel_send_eof(channel_);
        } else {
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
