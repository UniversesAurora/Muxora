#include "device_transport.hpp"

#include "telnet_protocol.hpp"

#include <QEventLoop>
#include <QIODevice>
#include <atomic>
#include <mutex>
#include <optional>
#include <thread>

namespace muxora {
namespace {

constexpr qsizetype queueLimit = 16 * 1024 * 1024;
constexpr qsizetype readSize = 64 * 1024;

} // namespace

// Its thread keeps it, and nobody waits for that: looking up the name of a
// server cannot be stopped.
class DeviceTransport::Device final {
public:
    Device(Open open, const QString& opening, std::unique_ptr<TelnetProtocol> protocol, Callbacks callbacks)
        : open_(std::move(open))
        , opening_(opening)
        , protocol_(std::move(protocol))
        , callbacks_(std::move(callbacks))
    {
    }

    void run()
    {
        call(&Callbacks::progress, opening_);
        TransportEnd end;
        QEventLoop loop;
        const std::unique_ptr<QIODevice> io = open_(stop_.get_token(), [&](const TransportEnd& reason) {
            end = reason;
            loop.quit();
        });
        if (io) {
            call(&Callbacks::opened);
            QObject::connect(io.get(), &QIODevice::readyRead, &loop, [&] { read(*io); });
            QObject::connect(io.get(), &QIODevice::bytesWritten, &loop, [&] { unsent_ = io->bytesToWrite(); });
            {
                const std::lock_guard lock(mutex_);
                loop_ = &loop;
                work_ = [&] { work(*io); };
                wake();
            }
            loop.exec();
            {
                const std::lock_guard lock(mutex_);
                loop_ = nullptr;
            }
            held_ = false;
            read(*io); // The last output, which may have come along with the end.
        }
        call(&Callbacks::ended, stop_.stop_requested() ? TransportEnd{0, {}} : end);
        const std::lock_guard lock(callbacksMutex_);
        callbacks_ = {};
    }

    bool write(QByteArrayView bytes)
    {
        const std::lock_guard lock(mutex_);
        if (queued_.size() + unsent_ > queueLimit)
            return false;
        queued_ += bytes;
        wake();
        return true;
    }

    qsizetype waiting()
    {
        const std::lock_guard lock(mutex_);
        return queued_.size() + unsent_;
    }

    void hold(bool hold)
    {
        held_ = hold;
        const std::lock_guard lock(mutex_);
        wake();
    }

    void resize(const terminal_core::Size& size)
    {
        const std::lock_guard lock(mutex_);
        size_ = size;
        wake();
    }

    void close()
    {
        stop_.request_stop();
        const std::lock_guard lock(mutex_);
        wake();
    }

    // Nothing is called from here on.
    void drop()
    {
        close();
        const std::lock_guard lock(callbacksMutex_);
        callbacks_ = {};
    }

private:
    // With the mutex locked.
    void wake()
    {
        if (loop_)
            QMetaObject::invokeMethod(loop_, work_, Qt::QueuedConnection);
    }

    void work(QIODevice& io)
    {
        QByteArray typed;
        std::optional<terminal_core::Size> size;
        {
            const std::lock_guard lock(mutex_);
            typed.swap(queued_);
            size.swap(size_);
            unsent_ += typed.size(); // So that waiting() never misses it.
        }
        if (protocol_ && size)
            send(io, protocol_->resized(*size));
        if (protocol_ && !typed.isEmpty())
            pass(io, protocol_->typed(typed));
        else
            send(io, typed);
        unsent_ = io.bytesToWrite();
        if (stop_.stop_requested())
            loop_->quit();
        else
            read(io); // What came before anyone listened, or while it was held.
    }

    void read(QIODevice& io)
    {
        while (!held_ && io.bytesAvailable() > 0) {
            const QByteArray bytes = io.read(readSize);
            if (bytes.isEmpty())
                return;
            if (protocol_)
                pass(io, protocol_->received(bytes));
            else
                call(&Callbacks::received, QByteArrayView(bytes));
        }
    }

    void pass(QIODevice& io, const TelnetProtocol::Step& step)
    {
        send(io, step.sent);
        if (!step.shown.isEmpty())
            call(&Callbacks::received, QByteArrayView(step.shown));
    }

    static void send(QIODevice& io, const QByteArray& bytes)
    {
        if (!bytes.isEmpty() && io.isWritable())
            io.write(bytes);
    }

    template <typename... Arguments>
    void call(std::function<void(Arguments...)> Callbacks::* callback, const std::type_identity_t<Arguments>&... arguments)
    {
        const std::lock_guard lock(callbacksMutex_);
        if (const auto& function = callbacks_.*callback)
            function(arguments...);
    }

    const Open open_;
    const QString opening_;
    std::stop_source stop_;
    std::atomic<bool> held_ = false;
    std::atomic<qsizetype> unsent_ = 0; // Of what the thread has taken from the queue.

    std::mutex mutex_;
    QByteArray queued_;
    std::optional<terminal_core::Size> size_; // That the other side does not know yet.
    QEventLoop* loop_ = nullptr; // While the device is open.
    std::function<void()> work_;

    // Of the thread.
    const std::unique_ptr<TelnetProtocol> protocol_;

    // Held during a callback.
    std::mutex callbacksMutex_;
    Callbacks callbacks_;
};

DeviceTransport::DeviceTransport(Open open, const QString& opening, std::unique_ptr<TelnetProtocol> protocol, Callbacks callbacks)
    : device_(std::make_shared<Device>(std::move(open), opening, std::move(protocol), std::move(callbacks)))
{
    std::thread([device = device_] { device->run(); }).detach();
}

DeviceTransport::~DeviceTransport() { device_->drop(); }

bool DeviceTransport::write(QByteArrayView bytes) { return device_->write(bytes); }

qsizetype DeviceTransport::waiting() const { return device_->waiting(); }

void DeviceTransport::hold(bool hold) { device_->hold(hold); }

void DeviceTransport::resize(const terminal_core::Size& size) { device_->resize(size); }

void DeviceTransport::close() { device_->close(); }

} // namespace muxora
