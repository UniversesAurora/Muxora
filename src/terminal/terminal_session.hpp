#pragma once

#include "terminal/terminal_transport.hpp"

#include <terminal_core/shared_terminal.hpp>

#include <QObject>
#include <memory>
#include <mutex>

namespace muxora {

// A terminal together with what is at its other end. It outlives connections:
// when one ends, the terminal keeps its content and can be connected again.
class TerminalSession final : public QObject {
    Q_OBJECT

public:
    // Returns null and fills error when there is no connection to be had.
    using Connect = std::function<std::unique_ptr<TerminalTransport>(
        const terminal_core::Size& size, TerminalTransport::Callbacks callbacks, QString* error)>;

    TerminalSession(const terminal_core::Options& options, Connect connect, QObject* parent = nullptr);
    ~TerminalSession() override;

    [[nodiscard]] const std::shared_ptr<terminal_core::SharedTerminal>& terminal() const { return terminal_; }

    // Connects, the first time or again after ended().
    void start(const terminal_core::Size& size);
    [[nodiscard]] bool running() const { return running_; }
    void resize(const terminal_core::Size& size);
    [[nodiscard]] QStringList runningPrograms() const;

signals:
    void ended(const muxora::TransportEnd& end);
    // The program wants to replace the clipboard (OSC 52).
    void clipboardRequested(const QString& text);
    // The program says that it is in another directory: a file URL or a path.
    void directoryReported(const QString& location);
    // What was typed or pasted was not sent, as the program has long stopped
    // reading. On whichever thread sent it.
    void inputRefused();

private:
    void send(QByteArrayView bytes);
    // Passes on, on the thread of this object, the last of many.
    void post(std::optional<QString>& value, const QString& text, void (TerminalSession::*signal)(const QString&));
    void finish(int connection, const TransportEnd& end);

    Connect connect_;
    std::shared_ptr<terminal_core::SharedTerminal> terminal_;
    // Held while the transport is created, so that an answer to its very
    // first output waits until there is something to send it with.
    std::mutex transportMutex_;
    std::unique_ptr<TerminalTransport> transport_;
    std::mutex postedMutex_;
    std::optional<QString> clipboardText_; // Not passed on yet, as the next.
    std::optional<QString> directory_;
    int connection_ = 0;
    bool running_ = false;
};

} // namespace muxora
