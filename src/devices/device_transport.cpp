#include "device_transport.hpp"

#include "device_protocol.hpp"

#include <QEventLoop>
#include <QIODevice>
#include <QTimer>
#include <atomic>
#include <mutex>
#include <optional>
#include <thread>

namespace muxora {
namespace {

constexpr qsizetype queueLimit = 16 * 1024 * 1024;
constexpr qsizetype readSize = 64 * 1024;

// The end of the first line in the bytes; 0 when there is none.
qsizetype endOfLine(const QByteArray& bytes)
{
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        if (bytes[i] == '\n' || (bytes[i] == '\r' && bytes.mid(i + 1, 1) != "\n"))
            return i + 1;
    }
    return 0;
}

} // namespace

// Its thread keeps it, and nobody waits for that: looking up the name of a
// server cannot be stopped.
class DeviceTransport::Device final {
public:
    Device(Open open, const QString& opening, std::unique_ptr<DeviceProtocol> protocol, Callbacks callbacks)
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

    bool write(QByteArrayView bytes, bool typed)
    {
        const std::lock_guard lock(mutex_);
        if (queuedSize_ + unsent_ > queueLimit)
            return false;
        if (queued_.isEmpty() || queued_.last().typed != typed)
            queued_.append({{}, typed});
        queued_.last().bytes += bytes;
        queuedSize_ += bytes.size();
        wake();
        return true;
    }

    bool run(std::function<void(QIODevice&)> action)
    {
        const std::lock_guard lock(mutex_);
        if (!loop_)
            return false;
        actions_.append(std::move(action));
        wake();
        return true;
    }

    void setText(const TextOptions& options)
    {
        const std::lock_guard lock(mutex_);
        text_ = options;
        wake();
    }

    qsizetype waiting()
    {
        const std::lock_guard lock(mutex_);
        return queuedSize_ + unsent_;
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
    struct Input {
        QByteArray bytes;
        bool typed = true;
    };

    // With the mutex locked.
    void wake()
    {
        if (loop_)
            QMetaObject::invokeMethod(loop_, work_, Qt::QueuedConnection);
    }

    void work(QIODevice& io)
    {
        QList<Input> inputs;
        QList<std::function<void(QIODevice&)>> actions;
        std::optional<terminal_core::Size> size;
        std::optional<TextOptions> text;
        {
            const std::lock_guard lock(mutex_);
            actions.swap(actions_);
            size.swap(size_);
            text.swap(text_);
            if (text)
                linePause_ = text->linePause;
            inputs = nextInputs();
        }
        if (text)
            protocol_->setText(*text);
        if (size)
            send(io, protocol_->resized(*size));
        for (const auto& action : std::as_const(actions))
            action(io);
        for (const Input& input : std::as_const(inputs)) {
            if (input.typed)
                pass(io, protocol_->typed(input.bytes), &Callbacks::echoed);
            else
                send(io, protocol_->data(input.bytes));
        }
        unsent_ = io.bytesToWrite();
        if (stop_.stop_requested())
            loop_->quit();
        else
            read(io); // What came before anyone listened, or while it was held.
    }

    // With the mutex locked: what can be sent now. The device may need a while
    // after each line.
    QList<Input> nextInputs()
    {
        QList<Input> inputs;
        while (!queued_.isEmpty() && !pausing_) {
            Input& first = queued_.first();
            const qsizetype line = first.typed && linePause_.count() > 0 ? endOfLine(first.bytes) : 0;
            if (line == 0) {
                inputs.append(queued_.takeFirst());
            } else {
                inputs.append({first.bytes.first(line), true});
                first.bytes.remove(0, line);
                if (first.bytes.isEmpty())
                    queued_.removeFirst();
                pausing_ = true;
                QTimer::singleShot(linePause_, loop_, [this] {
                    pausing_ = false;
                    work_();
                });
            }
            queuedSize_ -= inputs.last().bytes.size();
            unsent_ += inputs.last().bytes.size(); // So that waiting() never misses it.
        }
        return inputs;
    }

    void read(QIODevice& io)
    {
        while (!held_ && io.bytesAvailable() > 0) {
            const QByteArray bytes = io.read(readSize);
            if (bytes.isEmpty())
                return;
            pass(io, protocol_->received(bytes), &Callbacks::received);
        }
    }

    void pass(QIODevice& io, const DeviceProtocol::Step& step, std::function<void(QByteArrayView)> Callbacks::* show)
    {
        send(io, step.sent);
        if (!step.shown.isEmpty())
            call(show, QByteArrayView(step.shown));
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
    QList<Input> queued_;
    qsizetype queuedSize_ = 0;
    QList<std::function<void(QIODevice&)>> actions_;
    std::optional<terminal_core::Size> size_; // That the other side does not know yet.
    std::optional<TextOptions> text_;
    QEventLoop* loop_ = nullptr; // While the device is open.
    std::function<void()> work_;

    // Of the thread.
    const std::unique_ptr<DeviceProtocol> protocol_;
    std::chrono::milliseconds linePause_{0};
    bool pausing_ = false;

    // Held during a callback.
    std::mutex callbacksMutex_;
    Callbacks callbacks_;
};

DeviceTransport::DeviceTransport(Protocol kind, Open open, const QString& opening,
                                 std::unique_ptr<DeviceProtocol> protocol, Callbacks callbacks)
    : kind_(kind)
    , device_(std::make_shared<Device>(std::move(open), opening, std::move(protocol), std::move(callbacks)))
{
    std::thread([device = device_] { device->run(); }).detach();
}

DeviceTransport::~DeviceTransport() { device_->drop(); }

bool DeviceTransport::write(QByteArrayView bytes) { return device_->write(bytes, true); }

bool DeviceTransport::writeData(QByteArrayView bytes) { return device_->write(bytes, false); }

void DeviceTransport::setText(const TextOptions& options) { device_->setText(options); }

qsizetype DeviceTransport::waiting() const { return device_->waiting(); }

void DeviceTransport::hold(bool hold) { device_->hold(hold); }

void DeviceTransport::resize(const terminal_core::Size& size) { device_->resize(size); }

void DeviceTransport::close() { device_->close(); }

DeviceTransport::Access DeviceTransport::access() const
{
    return [device = std::weak_ptr(device_)](std::function<void(QIODevice&)> action) {
        const auto still = device.lock();
        return still && still->run(std::move(action));
    };
}

} // namespace muxora
