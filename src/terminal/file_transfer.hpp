#pragma once

#include "files/file_system.hpp"
#include "terminal/trzsz.hpp"

#include <QByteArray>
#include <QByteArrayView>
#include <QElapsedTimer>
#include <QString>
#include <QStringList>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace muxora {

enum class TransferProtocol { Xmodem, Ymodem };

// The other side of a file transfer in a terminal, on a thread of its own. The
// protocols are those of Synchronet.
class FileTransfer {
public:
    // Called on the thread.
    struct Callbacks {
        std::function<bool(QByteArrayView bytes)> send;
        std::function<qsizetype()> waiting; // How much of that is not on its way yet.
        // Whether to let the other side wait before it sends more. Also called
        // by received().
        std::function<void(bool hold)> hold;
        // How far it is, or something that stays for the user to read.
        std::function<void(const QString& text, bool stays)> tell;
        std::function<void()> finished;
    };
    // With `trzsz` what a program has asked for that way.
    explicit FileTransfer(Callbacks callbacks, const std::optional<TrzszTrigger>& trzsz = {});
    ~FileTransfer(); // The connection is gone, so without another word.

    void received(QByteArrayView bytes);
    // What to do, the first time that one of these is called. Without a
    // protocol it is ZMODEM or trzsz; for XMODEM `target` is the file, for YMODEM the
    // folder.
    void receive(const QString& folder);
    void send(const QStringList& files);
    void receive(TransferProtocol protocol, const QString& target);
    void send(TransferProtocol protocol, const QStringList& files);
    // Once more when the program does not answer to that.
    void cancel();
    // What the program has written since, once it is finished.
    [[nodiscard]] QByteArray rest();

private:
    static constexpr char cancelByte = 0x18;
    static constexpr int cancelCount = 5; // In a row they end ZMODEM, and never occur in it.
    static constexpr unsigned answerSeconds = 60;

    class TrzszEngine;
    class XmodemEngine;
    class ZmodemEngine;

    struct CloseFile {
        void operator()(std::FILE* file) const { std::fclose(file); }
    };
    using File = std::unique_ptr<std::FILE, CloseFile>;

    struct ReceivedFile {
        bool complete = false;
        qint64 size = 0;
        qint64 modified = 0;
    };

    // `skipRest` drops what of the transfer is still on the way when it ends
    // early, and for trzsz also tells the program; without it, that is what
    // ZMODEM programs answer.
    void start(std::function<bool(bool* canceledThere)> work, std::function<void()> skipRest = {});
    void startTrzsz(const std::function<bool(TrzszEngine&)>& work);
    void receiveTrzsz(const QString& folder);
    void sendTrzsz(const QStringList& files);
    void skipToAnswer();
    [[nodiscard]] static File openFile(const QString& path, const char* mode);
    [[nodiscard]] static QString sizeText(qint64 bytes);
    [[nodiscard]] bool wait(int milliseconds); // For something to read.
    [[nodiscard]] bool waitForInput(unsigned seconds);
    [[nodiscard]] int getByte(unsigned seconds);
    [[nodiscard]] bool putByte(uchar byte);
    [[nodiscard]] bool put(QByteArrayView bytes);
    bool flush();
    [[nodiscard]] bool saveReceivedFile(FilePath target, const QByteArray& displayName,
                                        const std::function<ReceivedFile(std::FILE*)>& write);
    void beginProgress(const QByteArray& name, std::optional<qint64> size, bool sending);
    void reportProgress(qint64 position);
    void tell(const QString& text, bool stays) { callbacks_.tell(text, stays); }
    void tellFailure(const QByteArray& name, const QString& why);
    [[nodiscard]] bool canceled() const { return canceled_; }
    [[nodiscard]] bool gone() const { return gone_; }
    void leave(bool canceledThere, const std::function<void()>& skipRest);

    Callbacks callbacks_;
    const std::optional<TrzszTrigger> trzsz_;
    std::mutex mutex_;
    std::condition_variable wake_;
    QByteArray received_;
    bool held_ = false;
    bool interrupted_ = false;
    std::atomic<bool> canceled_ = false;
    std::atomic<bool> gone_ = false;
    // Of the thread.
    QByteArray input_;
    qsizetype read_ = 0;
    QByteArray output_;
    QString progressName_;
    QString progressText_;
    std::optional<qint64> progressSize_;
    QElapsedTimer progressTime_;
    qint64 progressTold_ = 0;
    std::jthread thread_;
};

} // namespace muxora
