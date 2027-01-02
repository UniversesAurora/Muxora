#pragma once

#include "terminal/text_options.hpp"

#include <terminal_core/terminal.hpp>

#include <QByteArray>
#include <QByteArrayView>
#include <QCoreApplication>
#include <QString>
#include <QStringList>
#include <functional>
#include <optional>

namespace muxora {

// Why a connection is over.
struct TransportEnd {
    std::optional<int> exitCode; // When a program ended by itself or was ended.
    QString error;               // When something failed instead, for the user to read.
    // What failed, when trying again may help: the connection that was there
    // broke, or there was no way to get one.
    enum class Network { Works, Lost, Unreachable } network = Network::Works;
    bool hungUp = false; // Disconnected at the user's or script's request.

    [[nodiscard]] bool failed() const { return !error.isEmpty() || exitCode.value_or(0) != 0; }
    [[nodiscard]] QString text() const
    {
        return error.isEmpty() ? QCoreApplication::translate("Muxora", "The program ended with code %1.").arg(exitCode.value_or(0))
                               : error.trimmed();
    }
};

// Where a terminal's bytes come from and go to: a program on this computer or
// a server. write(), resize() and close() may be called from any thread and
// never wait.
class TerminalTransport {
public:
    enum class Protocol { Local, Ssh, Telnet, Raw, Serial };

    // Called on a thread of the transport's own, one at a time. Nothing comes
    // after ended(), and nothing at all once the transport is destroyed; the
    // destructor waits for a call that is under way, so a callback must not
    // wait for the thread that destroys the transport.
    struct Callbacks {
        std::function<void(QByteArrayView bytes)> received;
        std::function<void(const TransportEnd& end)> ended;
        // Only of one that takes a while to connect: what it is doing, for the
        // user to read.
        std::function<void(const QString& text)> progress;
        // That the output of the program comes next.
        std::function<void()> opened;
        // What the user typed, where the other side does not show it.
        std::function<void(QByteArrayView bytes)> echoed;
    };

    virtual ~TerminalTransport() = default;

    // What kind of connection this transport is.
    [[nodiscard]] virtual Protocol protocol() const { return Protocol::Local; }

    // Returns false, and sends nothing, when the other side has not taken what
    // it was sent for so long that no more is kept.
    virtual bool write(QByteArrayView bytes) = 0;
    // The same with what nobody types, such as a file, for those who treat
    // that in another way.
    virtual bool writeData(QByteArrayView bytes) { return write(bytes); }
    // Whether a console of this computer is on the way, which changes what it
    // does not know and breaks long lines.
    [[nodiscard]] virtual bool throughConsole() const { return false; }
    // What is written and received has this encoding already; the rest is for
    // those who show what is typed themselves.
    virtual void setText(const TextOptions&) {}
    // How much of that it still has, for whoever has a lot to write. 0 where
    // that does not happen.
    [[nodiscard]] virtual qsizetype waiting() const { return 0; }
    // Whether to leave with the other side what it still sends, as nobody can
    // take it yet. Only where there may be more than there is memory for.
    virtual void hold(bool) {}
    virtual void resize(const terminal_core::Size& size) = 0;
    // The terminal has cleared all but the row of the cursor, see
    // Terminal::clear(). For those who keep a screen of their own.
    virtual void clear() {}
    // Ends the connection; ended() still follows.
    virtual void close() = 0;
    // Names of programs that would be cut off by closing now, as far as this
    // side can tell. The shell itself does not count.
    [[nodiscard]] virtual QStringList runningPrograms() const { return {}; }
};

// Text for the user to read among the output of a program. Whatever in it a
// terminal would obey is left out, since it may come from a server.
[[nodiscard]] inline QByteArray plainOutput(const QString& text)
{
    QString plain;
    for (const QChar c : text) {
        if (c == u'\n')
            plain += u"\r\n";
        else if (c.category() != QChar::Other_Control)
            plain += c;
    }
    return plain.toUtf8();
}

// The same in one line, in place of what the line said before.
[[nodiscard]] inline QByteArray statusLine(QString text)
{
    // Cut off at the edge, since only one line is replaced the next time.
    return "\r\x1b[2K\x1b[?7l" + plainOutput(text.replace(u'\n', u' ')) + "\x1b[?7h";
}

} // namespace muxora
