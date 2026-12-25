#pragma once

#include <terminal_core/terminal.hpp>

#include <QByteArray>
#include <QByteArrayView>
#include <bitset>

namespace muxora {

// This side of a Telnet connection (RFC 854), without the connection itself.
//
// It only answers what the server asks for: some devices know so little of
// Telnet that they take a question for something that the user types.
class TelnetProtocol {
public:
    struct Step {
        QByteArray shown; // For the terminal.
        QByteArray sent;  // To the server.
    };

    // `terminal` is what to call ours, as in TERM.
    TelnetProtocol(const QByteArray& terminal, const terminal_core::Size& size);

    [[nodiscard]] Step received(QByteArrayView bytes);
    // By the user. Until the server says that it shows what it gets, or that
    // it wants each key, the user writes whole lines here.
    [[nodiscard]] Step typed(QByteArrayView bytes);
    [[nodiscard]] QByteArray resized(const terminal_core::Size& size);

private:
    enum class State { Text, Return, Command, Option, Details, DetailsCommand };

    void take(uchar byte, Step& step);
    void negotiate(uchar option, Step& step);
    void answer(Step& step) const;
    [[nodiscard]] QByteArray sizeReport() const;
    [[nodiscard]] bool writesLines() const;
    void write(char32_t character, Step& step);
    void erase(Step& step);
    // As the server is to get it.
    [[nodiscard]] QByteArray encoded(QByteArrayView text) const;

    QByteArray terminal_;
    terminal_core::Size size_;
    State state_ = State::Text;
    uchar command_ = 0; // That an option belongs to.
    QByteArray details_; // Of an option, which comes first.
    std::bitset<256> ours_;   // The options in use on this side,
    std::bitset<256> theirs_; // and on that of the server.

    QByteArray line_; // Not sent yet.
    QByteArray rest_; // The start of a character or a key at the end of what was typed.
};

} // namespace muxora
