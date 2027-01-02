#include "zmodem.hpp"

#include "file_transfer.hpp"
#include "files/local_files.hpp"

#include <QCoreApplication>
#include <QFileInfo>
#include <algorithm>
#include <cctype>
#include <memory>

#include <support.h>
extern "C" {
#include <zmodem.h>
}

namespace muxora {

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
    for (qsizetype at = all.indexOf(char(CAN)); at >= 0; at = all.indexOf(char(CAN), at + 1)) {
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

class FileTransfer::ZmodemEngine {
public:
    explicit ZmodemEngine(FileTransfer& transfer)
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
        return transfer_.saveReceivedFile(folder.child(files.nameFor(name)), name, [this, &name](std::FILE* file) {
            transfer_.beginProgress(name, zm_.current_file_size, false);
            // The size it was said to have is only an estimate. It is all there
            // once the other side says that it ends here.
            const bool complete = zmodem_recv_file_data(&zm_, file, 0) <= zm_.max_errors
                && zm_.rxd_header_pos == uint32_t(zm_.current_file_pos)
                && !zm_.cancelled;
            return ReceivedFile{complete, zm_.current_file_pos, zm_.current_file_time};
        });
    }

    bool sendFile(const QString& path, qint64 size)
    {
        const QByteArray name = QFileInfo(path).fileName().toUtf8();
        const File file = openFile(path, "rb");
        if (!file || size > ZMODEM_FILE_SIZE_MAX) {
            transfer_.tellFailure(name, file ? QCoreApplication::translate("Muxora", "It is too large for ZMODEM.") : qt_error_string());
            return true; // The others may do.
        }
        transfer_.beginProgress(name, size, true);
        if (!zmodem_send_file(&zm_, QByteArray(name).data(), file.get(), false, nullptr, nullptr))
            return false;
        transfer_.tell((zm_.file_skipped ? QCoreApplication::translate("Muxora", "The server did not take %1 (%2). It may have one already.")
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

    static ZmodemEngine& self(void* engine) { return *static_cast<ZmodemEngine*>(engine); }

    static void progress(void* engine, int64_t position)
    {
        self(engine).transfer_.reportProgress(position);
    }

    static int sendByte(void* engine, BYTE byte, unsigned)
    {
        return self(engine).transfer_.putByte(byte) ? 0 : 1;
    }

    static int receiveByte(void* engine, unsigned seconds)
    {
        ZmodemEngine& e = self(engine);
        const int byte = e.transfer_.getByte(seconds);
        if (byte == NOINP)
            return NOINP;
        // The engine does not count those it drops after an error.
        if (!e.canceledThere())
            e.cancels_ = char(byte) == cancelByte ? e.cancels_ + 1 : 0;
        return byte;
    }

    // As much as is there and stands for itself.
    static size_t receiveSpan(void* engine, uint8_t* to, size_t size, const uint8_t* plain)
    {
        FileTransfer& t = self(engine).transfer_;
        size_t count = 0;
        while (count < size && t.read_ < t.input_.size() && plain[uchar(t.input_[t.read_])])
            to[count++] = uint8_t(t.input_[t.read_++]);
        if (count > 0 && !self(engine).canceledThere())
            self(engine).cancels_ = 0;
        return count;
    }

    static BOOL isDataWaiting(void* engine, unsigned seconds)
    {
        return self(engine).transfer_.waitForInput(seconds);
    }

    static BOOL isConnected(void* engine) { return !self(engine).transfer_.gone(); }
    static BOOL isCanceled(void* engine) { return self(engine).transfer_.canceled() || self(engine).canceledThere(); }

    FileTransfer& transfer_;
    zmodem_t zm_;
    int cancels_ = 0; // In a row.
};

void FileTransfer::receive(const QString& folder)
{
    if (trzsz_) {
        receiveTrzsz(folder);
        return;
    }
    start([this, folder](bool* canceledThere) {
        const auto engine = std::make_unique<ZmodemEngine>(*this);
        const bool ok = engine->receive(folder);
        *canceledThere = engine->canceledThere();
        return ok;
    });
}

void FileTransfer::send(const QStringList& files)
{
    if (trzsz_) {
        sendTrzsz(files);
        return;
    }
    start([this, files](bool* canceledThere) {
        const auto engine = std::make_unique<ZmodemEngine>(*this);
        const bool ok = engine->send(files);
        *canceledThere = engine->canceledThere();
        return ok;
    });
}

} // namespace muxora
