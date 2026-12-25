#include "telnet_protocol.hpp"

#include <QString>
#include <array>

namespace muxora {
namespace {

enum Command : uchar { End = 240, Interrupt = 244, Begin = 250, Will = 251, Wont = 252, Do = 253, Dont = 254, Escape = 255 };
enum Option : uchar { Binary = 0, Echo = 1, EachKey = 3, TerminalType = 24, WindowSize = 31 };
constexpr char is = 0;
constexpr char send = 1;

// Longer than any that a server has reason to send.
constexpr qsizetype longestDetails = 1024;

QByteArray message(std::initializer_list<uchar> bytes)
{
    return QByteArray(reinterpret_cast<const char*>(std::data(bytes)), qsizetype(bytes.size()));
}

QByteArray details(uchar option, const QByteArray& content)
{
    return message({Escape, Begin, option}) + QByteArray(content).replace('\xff', "\xff\xff") + message({Escape, End});
}

bool isControl(char32_t character)
{
    return character < 0x20 || character == 0x7f;
}

// How long the key or character is that the text begins with; 0 when more of
// it has to come.
qsizetype lengthOfFirst(QByteArrayView text)
{
    const auto first = uchar(text.front());
    if (first == 0x1b) {
        if (text.size() < 2)
            return 1; // The key Esc itself, which comes alone.
        if (text[1] != '[' && text[1] != 'O')
            return 2;
        for (qsizetype i = 2; i < text.size(); ++i) {
            if (text[i] >= 0x40 && text[i] <= 0x7e)
                return i + 1;
        }
        return 0;
    }
    const int length = first < 0xc0 ? 1 : first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
    return text.size() < length ? 0 : length;
}

} // namespace

TelnetProtocol::TelnetProtocol(const QByteArray& terminal, const terminal_core::Size& size)
    : terminal_(terminal)
    , size_(size)
{
}

TelnetProtocol::Step TelnetProtocol::received(QByteArrayView bytes)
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
    step.sent += message({Escape, ours ? (agreed ? Will : Wont) : (agreed ? Do : Dont), option});
    if (agreed && ours && option == WindowSize)
        step.sent += sizeReport();
    if (!line_.isEmpty() && !writesLines()) // The server takes over in the middle of one.
        step.sent += encoded(std::exchange(line_, {}));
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
    return details(WindowSize, message({uchar(size_.columns >> 8), uchar(size_.columns), uchar(size_.rows >> 8), uchar(size_.rows)}));
}

bool TelnetProtocol::writesLines() const
{
    return !theirs_[Echo] && !theirs_[EachKey];
}

QByteArray TelnetProtocol::encoded(QByteArrayView text) const
{
    QByteArray bytes = text.toByteArray();
    bytes.replace('\xff', "\xff\xff");
    if (!ours_[Binary])
        bytes.replace('\r', QByteArrayView("\r\0", 2));
    return bytes;
}

TelnetProtocol::Step TelnetProtocol::typed(QByteArrayView bytes)
{
    Step step;
    if (theirs_[Echo]) {
        step.sent = encoded(bytes);
        return step;
    }
    const bool lines = writesLines();
    if (!lines)
        step.sent = encoded(bytes);
    rest_ += bytes;
    qsizetype done = 0;
    while (done < rest_.size()) {
        const QByteArrayView left = QByteArrayView(rest_).sliced(done);
        const qsizetype length = lengthOfFirst(left);
        if (length == 0)
            break;
        done += length;
        const QByteArrayView first = left.first(length);
        if (first.front() == '\x1b')
            continue; // Nothing here moves in the line.
        const char32_t character = QString::fromUtf8(first).toUcs4().value(0);
        if (character == '\r') {
            step.shown += "\r\n";
            if (lines)
                step.sent += encoded(std::exchange(line_, {})) + "\r\n";
        } else if (!lines) {
            if (!isControl(character))
                step.shown += first;
        } else {
            write(character, step);
        }
    }
    rest_.remove(0, done);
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
        step.sent += message({Escape, Interrupt});
    } else if (character == backspace || character == deleteBack) {
        erase(step);
    } else if (character == deleteLine) {
        while (!line_.isEmpty())
            erase(step);
    } else if (!isControl(character)) {
        const QByteArray text = QString::fromUcs4(&character, 1).toUtf8();
        line_ += text;
        step.shown += text;
    }
}

// The last cell of the line, with all characters in it.
void TelnetProtocol::erase(Step& step)
{
    int columns = 0;
    while (!line_.isEmpty() && columns == 0) {
        qsizetype start = line_.size() - 1;
        while (start > 0 && (uchar(line_[start]) & 0xc0) == 0x80)
            --start;
        columns = terminal_core::columnsOf(QString::fromUtf8(line_.sliced(start)).toUcs4().value(0));
        line_.truncate(start);
    }
    step.shown += QByteArray("\b \b").repeated(columns);
}

} // namespace muxora
