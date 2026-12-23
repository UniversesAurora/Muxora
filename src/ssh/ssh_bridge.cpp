#include "ssh_bridge.hpp"

#include "ssh_loop.hpp"

#include <array>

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

SshBridge::SshBridge(std::shared_ptr<SshConnection> connection, const QString& host, int port, Socket socket, Opened opened)
    : connection_(std::move(connection)), socket_(std::move(socket)), host_(host.toUtf8()), port_(port),
      opened_(std::move(opened)), channel_(nullptr)
{
}

SshBridge::~SshBridge()
{
    waitFor(0);
    if (channel_)
        ssh_channel_free(channel_);
}

bool SshBridge::takeTurn()
{
    if (connection_->lost()) {
        if (opened_)
            opened_(connection_->lastError());
        return false;
    }
    if (opened_) {
        if (!channel_) {
            channel_ = ssh_channel_new(connection_->session());
            callbacks_.userdata = this;
            // Takes nothing, so that the server sends no more than the socket
            // can pass on.
            callbacks_.channel_data_function = [](ssh_session, ssh_channel, void*, uint32_t, int, void* self) {
                static_cast<SshBridge*>(self)->arrived_ = true;
                return 0;
            };
            ssh_callbacks_init(&callbacks_);
            ssh_set_channel_callbacks(channel_, &callbacks_);
        }
        const int result = ssh_channel_open_forward(channel_, host_.constData(), port_, "127.0.0.1", 0);
        if (result == SSH_AGAIN)
            return true;
        std::exchange(opened_, {})(result == SSH_OK ? QString() : connection_->lastError());
        if (result != SSH_OK)
            return false;
    }
    toSocket();
    toChannel();
    if (broken_ || (unwritten_.isEmpty() && !arrived_ && (ssh_channel_is_closed(channel_) || (channelEnded_ && socketEnded_))))
        return false;
    waitFor(short((socketEnded_ || ssh_channel_window_size(channel_) == 0 ? 0 : POLLIN) | (unwritten_.isEmpty() ? 0 : POLLOUT)));
    return true;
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
        ssh_event_remove_fd(connection_->loop().event(), socket_.get());
    waitingFor_ = events;
    if (events)
        ssh_event_add_fd(connection_->loop().event(), socket_.get(), events, [](socket_t, int, void*) { return 0; }, nullptr);
}

} // namespace muxora
