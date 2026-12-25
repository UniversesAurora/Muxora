#include "telnet_protocol.hpp"

#include <QString>
#include <utility>

namespace muxora {
namespace {

enum Byte : uchar { End = 240, Begin = 250, Will = 251, Wont = 252, Do = 253, Dont = 254, Escape = 255 };
enum Option : uchar { Binary = 0, Echo = 1, EachKey = 3, TerminalType = 24, WindowSize = 31 };
constexpr char is = 0;
constexpr char send = 1;

// Longer than any that a server has reason to send.
constexpr qsizetype longestDetails = 1024;

QByteArray bytesOf(std::initializer_list<uchar> bytes)
{
    return QByteArray(reinterpret_cast<const char*>(std::data(bytes)), qsizetype(bytes.size()));
}

QByteArray details(uchar option, const QByteArray& content)
{
    return bytesOf({Escape, Begin, option}) + QByteArray(content).replace('\xff', "\xff\xff") + bytesOf({Escape, End});
}

} // namespace

TelnetProtocol::TelnetProtocol(const QByteArray& terminal, const terminal_core::Size& size)
    : terminal_(terminal)
    , size_(size)
{
}

DeviceProtocol::Step TelnetProtocol::received(QByteArrayView bytes)
{
    Step step;
    step.shown.reserve(bytes.size());
    for (const char byte : bytes)
        take(uchar(byte), step);
    return step;
}

void TelnetProtocol::take(uchar byte, Step& step)
{
    switch (state_) {
    case State::Return:
        state_ = State::Text;
        if (byte == 0)
            return; // A return without a new line is sent like that.
        [[fallthrough]];
    case State::Text:
        if (byte == Escape) {
            state_ = State::Command;
            return;
        }
        step.shown += char(byte);
        if (byte == '\r' && !theirs_[Binary])
            state_ = State::Return;
        return;
    case State::Command:
        state_ = State::Text;
        if (byte == Escape)
            step.shown += char(byte);
        else if (byte >= Will) {
            command_ = byte;
            state_ = State::Option;
        } else if (byte == Begin) {
            details_.clear();
            state_ = State::Details;
        }
        return;
    case State::Option:
        state_ = State::Text;
        negotiate(byte, step);
        return;
    case State::Details:
        if (byte == Escape)
            state_ = State::DetailsCommand;
        else if (details_.size() < longestDetails)
            details_ += char(byte);
        return;
    case State::DetailsCommand:
        if (byte == End) {
            state_ = State::Text;
            answer(step);
        } else {
            state_ = State::Details;
            if (byte == Escape && details_.size() < longestDetails)
                details_ += char(byte);
        }
        return;
    }
}

void TelnetProtocol::negotiate(uchar option, Step& step)
{
    const bool on = command_ == Will || command_ == Do;
    const bool ours = command_ == Do || command_ == Dont;
    auto inUse = ours ? ours_[option] : theirs_[option];
    if (inUse == on)
        return; // Nothing new. An answer could go back and forth for ever.
    const bool known = ours ? option == Binary || option == EachKey || option == TerminalType || option == WindowSize
                            : option == Binary || option == EachKey || option == Echo;
    if (known)
        inUse = on;
    const bool agreed = on && known;
    step.sent += bytesOf({Escape, ours ? (agreed ? Will : Wont) : (agreed ? Do : Dont), option});
    if (agreed && ours && option == WindowSize)
        step.sent += sizeReport();
    if (!line_.isEmpty() && !writesLines()) // The server takes over in the middle of one.
        step.sent += text(encoded(std::exchange(line_, {})));
}

void TelnetProtocol::answer(Step& step) const
{
    if (details_.size() == 2 && uchar(details_[0]) == TerminalType && details_[1] == send && ours_[TerminalType])
        step.sent += details(TerminalType, is + terminal_.toUpper()); // As RFC 1091 lists them.
}

QByteArray TelnetProtocol::resized(const terminal_core::Size& size)
{
    const bool changed = size.columns != size_.columns || size.rows != size_.rows;
    size_ = size;
    return changed && ours_[WindowSize] ? sizeReport() : QByteArray();
}

QByteArray TelnetProtocol::sizeReport() const
{
    return details(WindowSize, bytesOf({uchar(size_.columns >> 8), uchar(size_.columns), uchar(size_.rows >> 8), uchar(size_.rows)}));
}

bool TelnetProtocol::writesLines() const
{
    return !theirs_[Echo] && !theirs_[EachKey];
}

QByteArray TelnetProtocol::message(Command command)
{
    return bytesOf({Escape, uchar(command)});
}

QByteArray TelnetProtocol::data(QByteArrayView bytes)
{
    QByteArray sent = text(bytes);
    if (!ours_[Binary])
        sent.replace("\r\n", QByteArrayView("\r\0\n", 3)); // Which the server could take for one new line.
    return sent;
}

QByteArray TelnetProtocol::text(QByteArrayView bytes) const
{
    QByteArray sent;
    sent.reserve(bytes.size());
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        sent += bytes[i];
        if (uchar(bytes[i]) == Escape)
            sent += bytes[i];
        else if (bytes[i] == '\r' && !ours_[Binary] && (i + 1 == bytes.size() || bytes[i + 1] != '\n'))
            sent += '\0'; // Else the next byte would belong to it.
    }
    return sent;
}

DeviceProtocol::Step TelnetProtocol::typed(QByteArrayView bytes)
{
    Step step;
    const QList<char32_t> typed = characters(bytes);
    const bool lines = writesLines();
    if (!lines)
        step.sent = text(bytes);
    if (theirs_[Echo])
        return step;
    for (const char32_t character : typed) {
        if (character == U'\r' || character == U'\n') {
            step.shown += "\r\n";
            if (lines)
                step.sent += text(encoded(std::exchange(line_, {})) + (character == U'\r' ? "\r\n" : "\n"));
        } else if (lines) {
            write(character, step);
        } else if (!isControl(character)) {
            step.shown += encoded(QString::fromUcs4(&character, 1));
        }
    }
    return step;
}

void TelnetProtocol::write(char32_t character, Step& step)
{
    constexpr char32_t interrupt = 0x03;
    constexpr char32_t backspace = 0x08;
    constexpr char32_t deleteLine = 0x15;
    constexpr char32_t deleteBack = 0x7f;
    if (character == interrupt) {
        line_.clear();
        step.shown += "^C\r\n";
        step.sent += message(Command::Interrupt);
    } else if (character == backspace || character == deleteBack) {
        erase(step);
    } else if (character == deleteLine) {
        while (!line_.isEmpty())
            erase(step);
    } else if (!isControl(character)) {
        const QString written = QString::fromUcs4(&character, 1);
        line_ += written;
        step.shown += encoded(written);
    }
}

// The last cell of the line, with all characters in it.
void TelnetProtocol::erase(Step& step)
{
    int columns = 0;
    while (!line_.isEmpty() && columns == 0) {
        const QStringView last = QStringView(line_).last(line_.back().isLowSurrogate() ? 2 : 1);
        columns = terminal_core::columnsOf(last.toUcs4().front());
        line_.chop(last.size());
    }
    step.shown += QByteArray("\b \b").repeated(columns);
}

} // namespace muxora
