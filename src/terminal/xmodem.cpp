#include "file_transfer.hpp"

#include "files/local_files.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <algorithm>
#include <charconv>
#include <limits>
#include <optional>
#include <utility>

#include <support.h>
extern "C" {
#include <xmodem.h>
}

namespace muxora {

namespace {

constexpr unsigned crcTries = 3; // Before falling back to an 8-bit checksum.

struct HeaderInfo {
    QByteArray name;
    std::optional<qint64> size;
    qint64 modified = 0;
};

std::optional<HeaderInfo> parseHeader(QByteArrayView block)
{
    const qsizetype nameEnd = block.indexOf('\0');
    if (nameEnd == 0)
        return HeaderInfo{}; // End of the batch.
    const QByteArrayView rawName = nameEnd > 0 ? block.first(nameEnd) : block;
    const qsizetype slash = std::max(rawName.lastIndexOf('/'), rawName.lastIndexOf('\\'));
    HeaderInfo header{QByteArray(rawName.sliced(slash + 1))};
    if (header.name.isEmpty() || header.name == "." || header.name == "..")
        return {};
    if (nameEnd < 0)
        return header;
    QByteArrayView fields = block.sliced(nameEnd + 1);
    if (const qsizetype end = fields.indexOf('\0'); end >= 0)
        fields = fields.first(end);
    while (!fields.isEmpty() && fields.front() == ' ')
        fields = fields.sliced(1);
    if (fields.isEmpty())
        return header;
    uint64_t size = 0;
    const char* first = fields.data();
    const char* last = first + fields.size();
    const auto [afterSize, sizeError] = std::from_chars(first, last, size, 10);
    if (sizeError != std::errc{} || (afterSize < last && *afterSize != ' ') || size > uint64_t(std::numeric_limits<qint64>::max()))
        return {};
    header.size = qint64(size);
    const char* timeStart = afterSize;
    while (timeStart < last && *timeStart == ' ')
        ++timeStart;
    uint64_t modified = 0;
    const auto [afterTime, timeError] = std::from_chars(timeStart, last, modified, 8);
    if (timeError == std::errc{} && afterTime > timeStart && modified <= uint64_t(std::numeric_limits<qint64>::max()))
        header.modified = qint64(modified);
    return header;
}

} // namespace

class FileTransfer::XmodemEngine {
public:
    XmodemEngine(FileTransfer& transfer, TransferProtocol protocol)
        : transfer_(transfer)
        , protocol_(protocol)
        , mode_((protocol == TransferProtocol::Ymodem ? YMODEM : XMODEM) | CRC)
    {
        xmodem_init(&xm_, this, &mode_, nullptr, progress, sendByte, receiveByte, isConnected, isCanceled, flushOutput);
        // Streaming without ACKs has no error recovery and overruns serial
        // consoles that have no flow control.
        xm_.g_mode_supported = false;
    }

    [[nodiscard]] bool canceledThere() const { return xm_.cancelled && !transfer_.canceled(); }

    bool receive(const QString& target)
    {
        if (protocol_ == TransferProtocol::Xmodem) {
            const FilePath path = LocalFiles::path(target);
            return transfer_.saveReceivedFile(path, path.name(), [this, name = path.name()](std::FILE* file) {
                transfer_.beginProgress(name, std::nullopt, false);
                qint64 size = 0;
                const bool complete = receiveBlocks(file, std::nullopt, &size) && !xm_.cancelled;
                return ReceivedFile{complete, size, 0};
            });
        }
        const FilePath folder = LocalFiles::path(target);
        LocalFiles files;
        for (;;) {
            uchar block[XMODEM_MAX_BLOCK_SIZE];
            if (receiveFirstBlock(block, 0) != SUCCESS || !acknowledge())
                return false;
            const auto header = parseHeader(QByteArrayView(reinterpret_cast<const char*>(block), xm_.block_size));
            if (!header)
                return false;
            if (header->name.isEmpty())
                return true;
            const bool saved = transfer_.saveReceivedFile(
                folder.child(files.nameFor(header->name)), header->name, [this, &header](std::FILE* file) {
                    transfer_.beginProgress(header->name, header->size, false);
                    qint64 size = 0;
                    const bool complete = receiveBlocks(file, header->size, &size) && !xm_.cancelled;
                    return ReceivedFile{complete, size, header->modified};
                });
            if (!saved)
                return false;
        }
    }

    // The other side does not answer a cancel, and looks for one only between
    // blocks. So what comes is the rest of a block, and then already what the
    // program or the device writes next.
    void skipRestOfBlock()
    {
        if (blockLeft_ == 0 && blocksCame_ && receiveByte(this, 1) != NOINP && blockLeft_ == 0)
            --transfer_.read_;
        while (blockLeft_ > 0 && receiveByte(this, 3) != NOINP) {}
    }

    bool send(const QStringList& files)
    {
        xm_.total_files = ulong(files.size());
        for (const QString& path : files)
            xm_.total_bytes += std::max<qint64>(0, QFileInfo(path).size());
        bool anySent = false;
        for (const QString& path : files) {
            const QByteArray name = QFileInfo(path).fileName().toUtf8();
            const qint64 size = QFileInfo(path).size();
            const File file = openFile(path, "rb");
            if (!file) {
                transfer_.tellFailure(name, qt_error_string());
                if (protocol_ == TransferProtocol::Xmodem)
                    return false;
                if (xm_.total_files > xm_.sent_files)
                    --xm_.total_files;
                xm_.total_bytes = std::max<int64_t>(0, xm_.total_bytes - std::max<qint64>(0, size));
                continue;
            }
            transfer_.beginProgress(name, size, true);
            if (!xmodem_send_file(&xm_, name.constData(), file.get(), nullptr, nullptr))
                return false;
            anySent = true;
            ++xm_.sent_files;
            xm_.sent_bytes += size;
            transfer_.tell(QCoreApplication::translate("Muxora", "Sent %1 (%2)")
                               .arg(QString::fromUtf8(name), sizeText(size)), true);
        }
        if (!anySent)
            return false;
        return protocol_ != TransferProtocol::Ymodem || sendEndOfBatch();
    }

private:
    // Asks for the first block of a file until the other side starts, which its
    // user may still have to tell it.
    int receiveFirstBlock(uchar* block, unsigned number)
    {
        constexpr unsigned tries = 30;
        const unsigned usual = std::exchange(xm_.recv_timeout, 3);
        int result = NOINP;
        unsigned unanswered = 0;
        for (unsigned i = 0; i < tries && isConnected(this) && !isCanceled(this); ++i) {
            xmodem_put_nak(&xm_, number);
            result = xmodem_get_block(&xm_, block, number);
            if (result == SUCCESS || result == EOT || result == CAN)
                break;
            if (result == NOINP && ++unanswered >= crcTries)
                mode_ &= ~CRC;
        }
        xm_.recv_timeout = usual;
        return result;
    }

    bool acknowledge() { return transfer_.putByte(ACK) && transfer_.flush(); }

    bool receiveBlocks(std::FILE* file, std::optional<qint64> expectedSize, qint64* writtenSize)
    {
        uchar block[XMODEM_MAX_BLOCK_SIZE];
        unsigned number = 1;
        unsigned errors = 0;
        qint64& written = *writtenSize;
        int result = receiveFirstBlock(block, number);
        while (isConnected(this) && !isCanceled(this)) {
            if (result == EOT)
                return (!expectedSize || written == *expectedSize) && acknowledge();
            if (result == SUCCESS) {
                errors = 0;
                // XMODEM has no file size, so any 0x1A bytes at the end stay,
                // as with rx of lrzsz; YMODEM cuts off the padding by size.
                const qint64 count = expectedSize ? std::min<qint64>(xm_.block_size, *expectedSize - written) : qint64(xm_.block_size);
                if (std::fwrite(block, 1, size_t(count), file) != size_t(count))
                    return false;
                written += count;
                ++number;
                transfer_.reportProgress(written);
                if (!acknowledge())
                    return false;
            } else if (result == CAN || ++errors > xm_.max_errors) {
                return false;
            } else {
                xmodem_put_nak(&xm_, number);
            }
            result = xmodem_get_block(&xm_, block, number);
        }
        return false;
    }

    bool sendEndOfBatch()
    {
        if (!xmodem_get_mode(&xm_))
            return false;
        uchar end[XMODEM_MIN_BLOCK_SIZE]{};
        for (unsigned errors = 0; errors <= xm_.max_errors && isConnected(this) && !isCanceled(this); ++errors) {
            while (transfer_.getByte(0) != NOINP && isConnected(this)) {}
            if (xmodem_put_block(&xm_, end, sizeof(end), 0) == 0 && xmodem_get_ack(&xm_, 1, 0) == ACK)
                return true;
        }
        return false;
    }

    static XmodemEngine& self(void* engine) { return *static_cast<XmodemEngine*>(engine); }

    static void progress(void* engine, unsigned, int64_t offset, int64_t, time_t)
    {
        self(engine).transfer_.reportProgress(offset);
    }

    static int sendByte(void* engine, uchar byte, unsigned)
    {
        self(engine).blockLeft_ = 0;
        return self(engine).transfer_.putByte(byte) ? 0 : 1;
    }

    static int receiveByte(void* engine, unsigned seconds)
    {
        XmodemEngine& e = self(engine);
        const int byte = e.transfer_.getByte(seconds);
        if (byte == NOINP)
            return byte;
        if (e.blockLeft_ > 0) {
            --e.blockLeft_;
        } else if (byte == SOH || byte == STX) {
            e.blocksCame_ = true;
            e.blockLeft_ = 2 + (byte == SOH ? XMODEM_MIN_BLOCK_SIZE : XMODEM_MAX_BLOCK_SIZE) + (e.mode_ & CRC ? 2 : 1);
        }
        return byte;
    }

    static BOOL isConnected(void* engine) { return !self(engine).transfer_.gone(); }
    static BOOL isCanceled(void* engine) { return self(engine).transfer_.canceled() || self(engine).xm_.cancelled; }
    static void flushOutput(void* engine) { self(engine).transfer_.flush(); }

    FileTransfer& transfer_;
    TransferProtocol protocol_;
    long mode_ = 0;
    xmodem_t xm_;
    int blockLeft_ = 0; // Bytes of the block that is coming in.
    bool blocksCame_ = false;
};

void FileTransfer::receive(TransferProtocol protocol, const QString& target)
{
    const auto engine = std::make_shared<XmodemEngine>(*this, protocol);
    start([engine, target](bool* canceledThere) {
        const bool ok = engine->receive(target);
        *canceledThere = engine->canceledThere();
        return ok;
    }, [engine] { engine->skipRestOfBlock(); });
}

void FileTransfer::send(TransferProtocol protocol, const QStringList& files)
{
    const auto engine = std::make_shared<XmodemEngine>(*this, protocol);
    start([engine, files](bool* canceledThere) {
        const bool ok = engine->send(files);
        *canceledThere = engine->canceledThere();
        return ok;
    }, [] {}); // Only answers of one byte, if any.
}

} // namespace muxora
