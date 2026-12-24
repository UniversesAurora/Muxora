#include "zmodem.hpp"

#include "files/file_copy.hpp"
#include "files/local_files.hpp"

#include <support.h>
extern "C" {
#include <zmodem.h>
}

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <memory>
#include <utility>

namespace muxora {

namespace {

constexpr char cancelByte = 0x18;
constexpr int cancelCount = 5; // In a row they end a transfer, and never occur in one.
constexpr qsizetype outputBlock = 16 * 1024;
// What the connection may still have to send before there is more for it. The
// protocol has a limit of its own, but it is made for lines that lose bytes.
constexpr qsizetype mostWaiting = 256 * 1024;
// Of what the other side sends: while the user chooses, or where the disk is
// slower than the connection.
constexpr qsizetype mostReceived = 4 * 1024 * 1024;
// For an answer. All that is on the way comes first, which over a slow
// connection takes a while.
constexpr unsigned answerSeconds = 60;
constexpr int tellInterval = 100; // Milliseconds.

using File = std::unique_ptr<std::FILE, decltype([](std::FILE* file) { std::fclose(file); })>;

// None when it cannot be opened, with "x" also when there is one already.
File openFile(const QString& path, const char* mode)
{
    return File(std::fopen(QFile::encodeName(path).constData(), mode));
}

QString sizeText(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

} // namespace

std::optional<ZmodemStart::Found> ZmodemStart::find(QByteArrayView output)
{
    // A header in hexadecimal digits: "**", ZDLE, "B", the type 00 (ZRQINIT)
    // or 01 (ZRINIT), four bytes and a checksum of two.
    constexpr qsizetype length = 18;
    const QByteArray all = begun_.isEmpty() ? QByteArray::fromRawData(output.data(), output.size()) : begun_ + output;
    const auto startsAt = [&](qsizetype at) {
        const QByteArrayView start = QByteArrayView(all).sliced(at).first(std::min(length, all.size() - at));
        for (qsizetype i = 0; i < start.size(); ++i) {
            const char c = start[i];
            if (i < 5 ? c != "**\x18" "B0"[i] : i == 5 ? c != '0' && c != '1' : !std::isxdigit(uchar(c)))
                return false;
        }
        return true;
    };
    qsizetype begun = all.size();
    for (qsizetype at = all.indexOf(cancelByte); at >= 0; at = all.indexOf(cancelByte, at + 1)) {
        if (at < 2 || !startsAt(at - 2))
            continue;
        begun = at - 2;
        if (all.size() - begun < length)
            break;
        Found found{all[begun + 5] == '0', std::max(qsizetype(0), begun - begun_.size()), QByteArray(all.constData() + begun, all.size() - begun)};
        begun_.clear();
        return found;
    }
    if (begun == all.size())
        begun -= all.endsWith("**") ? 2 : all.endsWith('*') ? 1 : 0;
    begun_ = QByteArray(all.constData() + begun, all.size() - begun);
    return {};
}

class ZmodemTransfer::Engine {
public:
    explicit Engine(ZmodemTransfer& transfer)
        : transfer_(transfer)
    {
        zmodem_init(&zm_, this, nullptr, progress, sendByte, receiveByte, isConnected, isCanceled, isDataWaiting, nullptr);
        zm_.recv_span = receiveSpan;
        zm_.recv_timeout = answerSeconds;
        zm_.init_timeout = answerSeconds;
    }

    [[nodiscard]] bool canceledThere() const { return cancels_ >= cancelCount; }

    bool receive(const QString& folder)
    {
        // So far sz has only said, maybe several times, that it waits. Answered
        // each time, it would take the second answer for that to its first file
        // and miss what comes after it.
        if (transfer_.wait(0) && !transfer_.input_.contains(QByteArray(cancelCount, cancelByte)))
            transfer_.read_ = transfer_.input_.size();
        int frame = 0;
        while ((frame = zmodem_recv_init(&zm_)) == ZFILE) {
            if (!receiveFile(LocalFiles::path(folder)))
                return false;
        }
        if (frame != ZFIN)
            return false;
        transfer_.flush();
        for (int i = 0; i < 2 && transfer_.wait(1000) && transfer_.input_[transfer_.read_] == 'O'; ++i)
            ++transfer_.read_; // "Over and out".
        return true;
    }

    bool send(const QStringList& files)
    {
        if (zmodem_get_zrinit(&zm_) != ZRINIT)
            return false;
        // One that cannot answer while it receives gets one block at a time.
        zm_.no_streaming = !zm_.can_full_duplex;
        zm_.files_remaining = unsigned(files.size());
        for (const QString& file : files)
            zm_.bytes_remaining += QFileInfo(file).size();
        for (const QString& file : files) {
            const qint64 size = QFileInfo(file).size();
            if (!sendFile(file, size))
                return false;
            --zm_.files_remaining;
            zm_.bytes_remaining -= size;
        }
        if (zmodem_get_zfin(&zm_) != ZFIN)
            return false;
        skipRepeatedEnds();
        return true;
    }

private:
    bool receiveFile(const FilePath& folder)
    {
        const QByteArray name = zm_.current_file_name;
        if (name.isEmpty() || name == "." || name == "..") {
            zmodem_send_zskip(&zm_);
            return true;
        }
        LocalFiles files;
        FileError error;
        FilePath target = folder.child(files.nameFor(name));
        const FilePath wanted = target.parent().child(target.name() + ".filepart");
        std::optional<FilePath> part = wanted;
        File file = openFile(LocalFiles::native(*part), "wbx");
        while (!file && errno == EEXIST && (part = freeName(files, wanted, &error)))
            file = openFile(LocalFiles::native(*part), "wbx");
        if (!file) {
            tellFailure(name, part ? qt_error_string() : error.text);
            return false;
        }
        begin(name, QCoreApplication::translate("Muxora", "Receiving %1: %2% of %3, %4/s. Ctrl+C cancels."));
        // The size it was said to have is only an estimate. It is all there once
        // the other side says that it ends here.
        const bool complete = zmodem_recv_file_data(&zm_, file.get(), 0) <= zm_.max_errors
            && zm_.rxd_header_pos == uint32_t(zm_.current_file_pos);
        bool written = !std::ferror(file.get());
        written = std::fclose(file.release()) == 0 && written;
        if (!written || !complete || zm_.cancelled || transfer_.gone_) {
            if (!written)
                tellFailure(name, QCoreApplication::translate("Muxora", "It could not be written."));
            files.remove(*part, false, &error);
            return false;
        }
        if (zm_.current_file_time > 0)
            files.setModified(*part, zm_.current_file_time, &error);
        while (!files.rename(*part, target, false, &error)) {
            const auto free = error.kind == FileError::Kind::Exists ? freeName(files, target, &error) : std::nullopt;
            if (!free) {
                tellFailure(name, error.text);
                files.remove(*part, false, &error);
                return false;
            }
            target = *free;
        }
        transfer_.callbacks_.tell(QCoreApplication::translate("Muxora", "Received %1 (%2)")
                                      .arg(LocalFiles::native(target), sizeText(zm_.current_file_pos)), true);
        return true;
    }

    bool sendFile(const QString& path, qint64 size)
    {
        const QByteArray name = QFileInfo(path).fileName().toUtf8();
        const File file = openFile(path, "rb");
        if (!file || size > ZMODEM_FILE_SIZE_MAX) {
            tellFailure(name, file ? QCoreApplication::translate("Muxora", "It is too large for ZMODEM.") : qt_error_string());
            return true; // The others may do.
        }
        begin(name, QCoreApplication::translate("Muxora", "Sending %1: %2% of %3, %4/s. Ctrl+C cancels."));
        if (!zmodem_send_file(&zm_, QByteArray(name).data(), file.get(), false, nullptr, nullptr))
            return false;
        transfer_.callbacks_.tell((zm_.file_skipped ? QCoreApplication::translate("Muxora", "The server did not take %1 (%2). It may have one already.")
                                                    : QCoreApplication::translate("Muxora", "Sent %1 (%2)"))
                                      .arg(QString::fromUtf8(name), sizeText(size)), true);
        return true;
    }

    // rz of lrzsz says up to three times that it is done, which other programs
    // leave in the terminal.
    void skipRepeatedEnds()
    {
        constexpr QByteArrayView end = "**\x18" "B0800000000022d\r\n"; // ZFIN
        transfer_.flush();
        QByteArray& input = transfer_.input_;
        for (qsizetype same = 0; transfer_.wait(1000); same = (same + 1) % end.size()) {
            if ((input[transfer_.read_] & 0x7F) != end[same]) {
                input = end.first(same) + input.sliced(transfer_.read_);
                transfer_.read_ = 0;
                return;
            }
            ++transfer_.read_;
        }
    }

    void tellFailure(const QByteArray& name, const QString& why)
    {
        transfer_.callbacks_.tell(QString::fromUtf8(name) + u": " + why, true);
    }

    void begin(const QByteArray& name, const QString& text)
    {
        name_ = QString::fromUtf8(name);
        text_ = text;
        time_.start();
        told_ = -tellInterval;
    }

    static Engine& self(void* engine) { return *static_cast<Engine*>(engine); }

    static void progress(void* engine, int64_t position)
    {
        Engine& e = self(engine);
        const qint64 now = e.time_.elapsed();
        if (now - e.told_ < tellInterval)
            return;
        e.told_ = now;
        const qint64 size = std::max<qint64>(e.zm_.current_file_size, position);
        e.transfer_.callbacks_.tell(e.text_.arg(e.name_, QString::number(size ? position * 100 / size : 100), sizeText(size),
                                                sizeText(position * 1000 / std::max<qint64>(now, 1))), false);
    }

    static int sendByte(void* engine, BYTE byte, unsigned)
    {
        ZmodemTransfer& t = self(engine).transfer_;
        t.output_ += char(byte);
        return t.output_.size() < outputBlock || t.flush() ? 0 : 1;
    }

    static int receiveByte(void* engine, unsigned seconds)
    {
        Engine& e = self(engine);
        if (!isDataWaiting(engine, seconds))
            return NOINP;
        const char byte = e.transfer_.input_[e.transfer_.read_++];
        // The engine does not count those it drops after an error.
        if (!e.canceledThere())
            e.cancels_ = byte == cancelByte ? e.cancels_ + 1 : 0;
        return uchar(byte);
    }

    // As much as is there and stands for itself.
    static size_t receiveSpan(void* engine, uint8_t* to, size_t size, const uint8_t* plain)
    {
        ZmodemTransfer& t = self(engine).transfer_;
        size_t count = 0;
        while (count < size && t.read_ < t.input_.size() && plain[uchar(t.input_[t.read_])])
            to[count++] = uint8_t(t.input_[t.read_++]);
        if (count > 0 && !self(engine).canceledThere())
            self(engine).cancels_ = 0;
        return count;
    }

    static BOOL isDataWaiting(void* engine, unsigned seconds)
    {
        ZmodemTransfer& t = self(engine).transfer_;
        if (t.read_ < t.input_.size())
            return true;
        if (seconds > 0)
            t.flush(); // Or there is nothing to wait for.
        return t.wait(int(seconds) * 1000);
    }

    static BOOL isConnected(void* engine) { return !self(engine).transfer_.gone_; }
    static BOOL isCanceled(void* engine) { return self(engine).transfer_.canceled_ || self(engine).canceledThere(); }

    ZmodemTransfer& transfer_;
    zmodem_t zm_;
    int cancels_ = 0; // In a row.
    QString name_;
    QString text_;
    QElapsedTimer time_;
    qint64 told_ = 0;
};

ZmodemTransfer::ZmodemTransfer(Callbacks callbacks)
    : callbacks_(std::move(callbacks))
{
}

ZmodemTransfer::~ZmodemTransfer()
{
    const std::lock_guard lock(mutex_);
    gone_ = true;
    wake_.notify_one();
}

void ZmodemTransfer::received(QByteArrayView bytes)
{
    const std::lock_guard lock(mutex_);
    received_ += bytes;
    if (!held_ && received_.size() > mostReceived)
        callbacks_.hold(held_ = true);
    wake_.notify_one();
}

void ZmodemTransfer::receive(const QString& folder)
{
    start([folder](Engine& engine) { return engine.receive(folder); });
}

void ZmodemTransfer::send(const QStringList& files)
{
    start([files](Engine& engine) { return engine.send(files); });
}

void ZmodemTransfer::cancel()
{
    {
        const std::lock_guard lock(mutex_);
        canceled_ = true;
        interrupted_ = thread_.joinable();
        wake_.notify_one();
    }
    start([](Engine&) { return false; });
}

QByteArray ZmodemTransfer::rest()
{
    thread_.join();
    if (held_)
        callbacks_.hold(false);
    return input_.sliced(read_) + received_;
}

void ZmodemTransfer::start(std::function<bool(Engine&)> work)
{
    if (thread_.joinable())
        return;
    thread_ = std::jthread([this, work = std::move(work)] {
        const auto engine = std::make_unique<Engine>(*this);
        if (!work(*engine) && !gone_)
            leave(engine->canceledThere());
        flush();
        if (!gone_)
            callbacks_.finished();
    });
}

bool ZmodemTransfer::wait(int milliseconds)
{
    if (read_ < input_.size())
        return true;
    std::unique_lock lock(mutex_);
    wake_.wait_for(lock, std::chrono::milliseconds(milliseconds), [this] { return !received_.isEmpty() || interrupted_ || gone_; });
    if (interrupted_)
        return false;
    input_ = std::exchange(received_, {});
    read_ = 0;
    if (held_)
        callbacks_.hold(held_ = false);
    return !input_.isEmpty();
}

bool ZmodemTransfer::flush()
{
    if (output_.isEmpty())
        return true;
    std::unique_lock lock(mutex_);
    while (!interrupted_ && !gone_ && callbacks_.waiting() > mostWaiting)
        wake_.wait_for(lock, std::chrono::milliseconds(5));
    lock.unlock();
    return callbacks_.send(std::exchange(output_, {}));
}

// Has the program end the transfer too, and drops what of it was on the way,
// so that the terminal goes on with what the program writes next.
void ZmodemTransfer::leave(bool canceledThere)
{
    {
        const std::lock_guard lock(mutex_);
        interrupted_ = false;
    }
    if (!canceledThere) {
        callbacks_.tell(QCoreApplication::translate("Muxora", "Canceling the transfer…"), false);
        output_ += QByteArray(10, cancelByte) + QByteArray(10, '\b');
        flush();
        int count = 0;
        // It answers with the same, unless it is not there any more. Then
        // something else may write without an end.
        const QDeadlineTimer latest(std::chrono::seconds{answerSeconds});
        while (count < cancelCount && !latest.hasExpired() && wait(3000))
            count = input_[read_++] == cancelByte ? count + 1 : 0;
    }
    while (wait(50) && (input_[read_] == cancelByte || input_[read_] == '\b'))
        ++read_;
    callbacks_.tell(canceled_        ? QCoreApplication::translate("Muxora", "The transfer was canceled.")
                    : canceledThere ? QCoreApplication::translate("Muxora", "The program has canceled the transfer.")
                                    : QCoreApplication::translate("Muxora", "The transfer failed."), true);
}

} // namespace muxora
