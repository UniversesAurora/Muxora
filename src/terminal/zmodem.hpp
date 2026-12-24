#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace muxora {

// Notices in the output of a program that it is about to transfer files.
class ZmodemStart {
public:
    struct Found {
        bool programSends = false; // sz, otherwise rz.
        qsizetype before = 0;      // How much of the output comes first.
        QByteArray rest;           // From the start on.
    };
    [[nodiscard]] std::optional<Found> find(QByteArrayView output);

private:
    QByteArray begun_; // What may be a start, at the end of the output so far.
};

// The other side of rz or sz, on a thread of its own. The protocol is that of
// Synchronet.
class ZmodemTransfer {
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
    explicit ZmodemTransfer(Callbacks callbacks);
    ~ZmodemTransfer(); // The connection is gone, so without another word.

    void received(QByteArrayView bytes);
    // What to do, the first time that one of these is called.
    void receive(const QString& folder);
    void send(const QStringList& files);
    // Once more when the program does not answer to that.
    void cancel();
    // What the program has written since, once it is finished.
    [[nodiscard]] QByteArray rest();

private:
    class Engine;
    void start(std::function<bool(Engine&)> work);
    [[nodiscard]] bool wait(int milliseconds); // For something to read.
    bool flush();
    void leave(bool canceledThere);

    Callbacks callbacks_;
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
    std::jthread thread_;
};

} // namespace muxora
