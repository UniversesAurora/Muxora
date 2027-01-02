#include "file_transfer.hpp"

#include "files/file_copy.hpp"
#include "files/local_files.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFile>
#include <QLocale>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <utility>

namespace muxora {

namespace {

constexpr qsizetype outputBlock = 16 * 1024;
// What the connection may still have to send before there is more for it. The
// protocol has a limit of its own, but it is made for lines that lose bytes.
constexpr qsizetype mostWaiting = 256 * 1024;
// Of what the other side sends: while the user chooses, or where the disk is
// slower than the connection.
constexpr qsizetype mostReceived = 4 * 1024 * 1024;
constexpr int tellInterval = 100; // Milliseconds.

} // namespace

FileTransfer::FileTransfer(Callbacks callbacks, const std::optional<TrzszTrigger>& trzsz)
    : callbacks_(std::move(callbacks)), trzsz_(trzsz)
{
}

FileTransfer::~FileTransfer()
{
    const std::lock_guard lock(mutex_);
    gone_ = true;
    wake_.notify_one();
}

void FileTransfer::received(QByteArrayView bytes)
{
    const std::lock_guard lock(mutex_);
    received_ += bytes;
    if (!held_ && received_.size() > mostReceived)
        callbacks_.hold(held_ = true);
    wake_.notify_one();
}

void FileTransfer::cancel()
{
    {
        const std::lock_guard lock(mutex_);
        canceled_ = true;
        interrupted_ = thread_.joinable();
        wake_.notify_one();
    }
    if (trzsz_)
        startTrzsz([](TrzszEngine&) { return false; });
    else
        start([](bool*) { return false; });
}

QByteArray FileTransfer::rest()
{
    thread_.join();
    if (held_)
        callbacks_.hold(false);
    return input_.sliced(read_) + received_;
}

void FileTransfer::start(std::function<bool(bool* canceledThere)> work, std::function<void()> skipRest)
{
    if (thread_.joinable())
        return;
    thread_ = std::jthread([this, work = std::move(work), skipRest = std::move(skipRest)] {
        bool canceledThere = false;
        if (!work(&canceledThere) && !gone_)
            leave(canceledThere, skipRest);
        flush();
        if (!gone_)
            callbacks_.finished();
    });
}

// None when it cannot be opened, with "x" also when there is one already.
FileTransfer::File FileTransfer::openFile(const QString& path, const char* mode)
{
    return File(std::fopen(QFile::encodeName(path).constData(), mode));
}

QString FileTransfer::sizeText(qint64 bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

bool FileTransfer::wait(int milliseconds)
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

bool FileTransfer::waitForInput(unsigned seconds)
{
    if (read_ < input_.size())
        return true;
    if (seconds > 0)
        flush(); // Or there is nothing to wait for.
    return wait(int(seconds) * 1000);
}

int FileTransfer::getByte(unsigned seconds)
{
    return waitForInput(seconds) ? int(uchar(input_[read_++])) : -1;
}

bool FileTransfer::putByte(uchar byte)
{
    output_ += char(byte);
    return output_.size() < outputBlock || flush();
}

bool FileTransfer::put(QByteArrayView bytes)
{
    while (!bytes.isEmpty()) {
        const qsizetype size = std::min(outputBlock, bytes.size());
        output_ += bytes.first(size);
        bytes = bytes.sliced(size);
        if (output_.size() >= outputBlock && !flush())
            return false;
    }
    return true;
}

bool FileTransfer::flush()
{
    if (output_.isEmpty())
        return true;
    std::unique_lock lock(mutex_);
    while (!interrupted_ && !gone_ && callbacks_.waiting() > mostWaiting)
        wake_.wait_for(lock, std::chrono::milliseconds(5));
    lock.unlock();
    return callbacks_.send(std::exchange(output_, {}));
}

bool FileTransfer::saveReceivedFile(FilePath target, const QByteArray& displayName,
                                    const std::function<ReceivedFile(std::FILE*)>& write)
{
    LocalFiles files;
    FileError error;
    const FilePath wanted = target.parent().child(target.name() + ".filepart");
    std::optional<FilePath> part = wanted;
    File file = openFile(LocalFiles::native(*part), "wbx");
    while (!file && errno == EEXIST && (part = freeName(files, wanted, &error)))
        file = openFile(LocalFiles::native(*part), "wbx");
    if (!file) {
        tellFailure(displayName, part ? qt_error_string() : error.text);
        return false;
    }
    const ReceivedFile received = write(file.get());
    bool written = !std::ferror(file.get());
    written = std::fclose(file.release()) == 0 && written;
    if (!written || !received.complete || canceled_ || gone_) {
        if (!written)
            tellFailure(displayName, QCoreApplication::translate("Muxora", "It could not be written."));
        files.remove(*part, false, &error);
        return false;
    }
    if (received.modified > 0)
        files.setModified(*part, received.modified, &error);
    while (!files.rename(*part, target, false, &error)) {
        const auto free = error.kind == FileError::Kind::Exists ? freeName(files, target, &error) : std::nullopt;
        if (!free) {
            tellFailure(displayName, error.text);
            files.remove(*part, false, &error);
            return false;
        }
        target = *free;
    }
    callbacks_.tell(QCoreApplication::translate("Muxora", "Received %1 (%2)")
                        .arg(LocalFiles::native(target), sizeText(received.size)), true);
    return true;
}

void FileTransfer::beginProgress(const QByteArray& name, std::optional<qint64> size, bool sending)
{
    progressName_ = QString::fromUtf8(name);
    progressSize_ = size;
    progressText_ = sending ? QCoreApplication::translate("Muxora", "Sending %1: %2% of %3, %4/s. Ctrl+C cancels.")
        : size              ? QCoreApplication::translate("Muxora", "Receiving %1: %2% of %3, %4/s. Ctrl+C cancels.")
                            : QCoreApplication::translate("Muxora", "Receiving %1: %2, %3/s. Ctrl+C cancels.");
    progressTime_.start();
    progressTold_ = -tellInterval;
}

void FileTransfer::reportProgress(qint64 position)
{
    const qint64 now = progressTime_.elapsed();
    if (now - progressTold_ < tellInterval)
        return;
    progressTold_ = now;
    const QString speed = sizeText(position * 1000 / std::max<qint64>(now, 1));
    if (!progressSize_) {
        callbacks_.tell(progressText_.arg(progressName_, sizeText(position), speed), false);
        return;
    }
    const qint64 size = std::max<qint64>(*progressSize_, position);
    callbacks_.tell(progressText_.arg(progressName_, QString::number(size ? position * 100 / size : 100), sizeText(size), speed), false);
}

void FileTransfer::tellFailure(const QByteArray& name, const QString& why)
{
    callbacks_.tell(QString::fromUtf8(name) + u": " + why, true);
}

void FileTransfer::skipToAnswer()
{
    int count = 0;
    // It answers with the same, unless it is not there any more. Then
    // something else may write without an end.
    const QDeadlineTimer latest(std::chrono::seconds{answerSeconds});
    while (count < cancelCount && !latest.hasExpired() && wait(3000))
        count = input_[read_++] == cancelByte ? count + 1 : 0;
}

// Has the program end the transfer too, and drops what of it was on the way,
// so that the terminal goes on with what the program writes next.
void FileTransfer::leave(bool canceledThere, const std::function<void()>& skipRest)
{
    {
        const std::lock_guard lock(mutex_);
        interrupted_ = false;
    }
    if (trzsz_) {
        skipRest();
    } else if (!canceledThere) {
        callbacks_.tell(QCoreApplication::translate("Muxora", "Canceling the transfer…"), false);
        output_ += QByteArray(10, cancelByte) + QByteArray(10, '\b');
        flush();
        skipRest ? skipRest() : skipToAnswer();
    }
    // Also the last answers to blocks of XMODEM: ACK and NAK.
    while (!trzsz_ && wait(50) && QByteArrayView("\x18\b\x06\x15").contains(input_[read_]))
        ++read_;
    callbacks_.tell(canceled_       ? QCoreApplication::translate("Muxora", "The transfer was canceled.")
                    : canceledThere ? QCoreApplication::translate("Muxora", "The program has canceled the transfer.")
                                    : QCoreApplication::translate("Muxora", "The transfer failed."), true);
}

} // namespace muxora
