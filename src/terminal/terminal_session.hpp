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

private:
    void send(QByteArrayView bytes);
    void requestClipboard();
    void finish(int connection, const TransportEnd& end);

    Connect connect_;
    std::shared_ptr<terminal_core::SharedTerminal> terminal_;
    // Held while the transport is created, so that an answer to its very
    // first output waits until there is something to send it with.
    std::mutex transportMutex_;
    std::unique_ptr<TerminalTransport> transport_;
    std::mutex clipboardMutex_;
    std::optional<QString> clipboardText_; // Not requested yet.
    int connection_ = 0;
    bool running_ = false;
};

} // namespace muxora
