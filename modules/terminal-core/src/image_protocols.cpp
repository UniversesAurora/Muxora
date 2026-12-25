#include "image_protocols.hpp"

#include "grid.hpp"

#include <QVarLengthArray>
#include <algorithm>
#include <cstring>
#include <utility>

namespace terminal_core::detail {
namespace {

constexpr char escape = '\x1b';
constexpr QByteArrayView itemPrefix = "1337;";

QVarLengthArray<int, 8> numbers(QByteArrayView parameters)
{
    QVarLengthArray<int, 8> result{0};
    for (const char c : parameters) {
        if (c == ';')
            result.append(0);
        else if (c >= '0' && c <= '9')
            result.last() = std::min(result.last() * 10 + (c - '0'), 100'000);
    }
    return result;
}

uint32_t pixel(GhosttyColorRgb color)
{
    return 0xFF000000u | uint32_t(color.b) << 16 | uint32_t(color.g) << 8 | color.r;
}

void give(GhosttyTerminal terminal, QByteArrayView bytes)
{
    if (!bytes.isEmpty())
        ghostty_terminal_vt_write(terminal, reinterpret_cast<const uint8_t*>(bytes.data()), size_t(bytes.size()));
}

// Cells, "px", "%" of the screen, or 0 for "auto".
double length(const QByteArray& text, int cell, int cells)
{
    double unit = cell;
    QByteArrayView number(text);
    if (number.endsWith("px")) {
        unit = 1;
        number.chop(2);
    } else if (number.endsWith('%')) {
        unit = cell * cells / 100.;
        number.chop(1);
    }
    return std::max(0., number.toDouble() * unit);
}

// The next escape character that may begin a sequence which matters here.
// Colors and movements make up much of the output, so this is all they cost.
qsizetype nextSequence(QByteArrayView text, qsizetype from)
{
    const char* const end = text.end();
    for (const char* at = text.begin() + from; at < end; ++at) {
        at = static_cast<const char*>(std::memchr(at, escape, size_t(end - at)));
        if (!at)
            break;
        if (end - at < 3)
            return at - text.begin();
        switch (at[1]) {
        case '[':
            if (at[2] != '?' && at[2] != '!')
                break;
            [[fallthrough]];
        case ']':
        case 'P':
        case 'c':
            return at - text.begin();
        default:
            break;
        }
    }
    return -1;
}

int cellsOf(int pixels, int cell)
{
    return (pixels + cell - 1) / cell;
}

} // namespace

struct ImageProtocols::Sequence {
    enum class Kind : quint8 { Other, Unfinished, Reset, Modes, Graphics, Sixel, Item };

    Kind kind = Kind::Other;
    qsizetype size = 0;
    QByteArrayView parameters;
    char last = 0;
};

// What the text begins with, as far as it matters here.
ImageProtocols::Sequence ImageProtocols::sequenceAt(QByteArrayView text)
{
    using enum Sequence::Kind;
    if (text.size() == 1)
        return {Unfinished};
    const QByteArrayView rest = text.sliced(2);
    switch (text[1]) {
    case 'c':
        return {Reset, 2};
    case ']':
        for (const QByteArrayView item : {"1337;File=", "1337;MultipartFile=", "1337;FilePart=", "1337;FileEnd", "1337;ReportCellSize"}) {
            if (rest.startsWith(item))
                return {Item, 2 + itemPrefix.size()};
            if (item.startsWith(rest))
                return {Unfinished};
        }
        return {};
    case '[':
    case 'P': {
        const auto end = std::ranges::find_if(rest, [](char c) { return c < 0x20 || c > 0x3f; });
        const QByteArrayView parameters = rest.first(end - rest.begin());
        if (end == rest.end())
            return {rest.size() < 64 ? Unfinished : Other}; // No sequence of these is that long.
        Sequence sequence{Other, 3 + parameters.size(), parameters, *end};
        const bool isPrivate = parameters.startsWith('?');
        if (text[1] == 'P') {
            if (*end == 'q' && std::ranges::all_of(parameters, [](char c) { return c == ';' || (c >= '0' && c <= '9'); }))
                sequence.kind = Sixel;
        } else if (isPrivate && (*end == 'h' || *end == 'l')) {
            sequence.kind = Modes;
        } else if (isPrivate && *end == 'S') {
            sequence.kind = Graphics;
        } else if (parameters == "!" && *end == 'p') {
            sequence.kind = Reset;
        }
        return sequence;
    }
    default:
        return {};
    }
}

void ImageProtocols::write(GhosttyTerminal terminal, const Size& size, const Answer& answer, QByteArrayView bytes)
{
    terminal_ = terminal;
    size_ = size;
    answer_ = &answer;

    QByteArray joined;
    if (!held_.isEmpty()) {
        joined = std::exchange(held_, {}).append(bytes);
        bytes = joined;
    }
    qsizetype plain = 0; // What is known to be for the core.
    while (true) {
        if (string_ != String::None) {
            bytes = bytes.sliced(readString(bytes));
            if (string_ != String::None) {
                held_ = bytes.toByteArray();
                return;
            }
        }
        const qsizetype start = nextSequence(bytes, plain);
        if (start < 0) {
            give(terminal, bytes);
            return;
        }
        const Sequence sequence = sequenceAt(bytes.sliced(start));
        if (sequence.kind == Sequence::Kind::Other) {
            plain = start + 1;
            continue;
        }
        if (sequence.kind == Sequence::Kind::Reset || sequence.kind == Sequence::Kind::Modes) {
            follow(sequence); // The core has to know them too.
            plain = start + sequence.size;
            continue;
        }
        give(terminal, bytes.first(start));
        if (sequence.kind == Sequence::Kind::Unfinished) {
            held_ = bytes.sliced(start).toByteArray();
            return;
        }
        give(terminal, "\x18"); // Ends what the escape character would have ended.
        begin(sequence);
        bytes = bytes.sliced(start + sequence.size);
        plain = 0;
    }
}

void ImageProtocols::follow(const Sequence& sequence)
{
    if (sequence.kind == Sequence::Kind::Reset) {
        file_.reset();
        drawsAtOrigin_ = false;
        staysAtRight_ = false;
        return;
    }
    for (const int mode : numbers(sequence.parameters)) {
        if (mode == 80)
            drawsAtOrigin_ = sequence.last == 'h';
        else if (mode == 8452)
            staysAtRight_ = sequence.last == 'h';
    }
}

void ImageProtocols::begin(const Sequence& sequence)
{
    if (sequence.kind == Sequence::Kind::Graphics) {
        answerGraphics(sequence.parameters);
    } else if (sequence.kind == Sequence::Kind::Item) {
        string_ = String::Item;
    } else {
        const auto parameters = numbers(sequence.parameters);
        const bool isTransparent = parameters.size() > 1 && parameters[1] == 1;
        const auto color = [this](GhosttyTerminalData which) { return pixel(get<GhosttyColorRgb>(terminal_, which)); };
        sixel_.emplace(color(GHOSTTY_TERMINAL_DATA_COLOR_FOREGROUND),
                       isTransparent ? 0 : color(GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND), maximumBytes_);
        string_ = String::Sixel;
    }
}

qsizetype ImageProtocols::readString(QByteArrayView text)
{
    const auto end = std::ranges::find_if(text, [this](char c) {
        return c == escape || c == '\x18' || c == '\x1a' || (c == '\a' && string_ == String::Item);
    });
    const qsizetype size = end - text.begin();
    const QByteArrayView part = text.first(size);
    if (string_ == String::Sixel) {
        sixel_->read(part);
    } else if (item_.size() + part.size() <= maximumBytes_) {
        item_.append(part);
    } else {
        itemTooLong_ = true;
    }
    if (end == text.end() || (*end == escape && size + 1 == text.size()))
        return size;

    const bool isTerminated = *end == '\a' || (*end == escape && text[size + 1] == '\\');
    if (isTerminated && !itemTooLong_)
        finishString();
    else
        file_.reset();
    string_ = String::None;
    sixel_.reset();
    item_.clear();
    itemTooLong_ = false;
    if (*end != escape)
        return size + 1;
    return isTerminated ? size + 2 : size; // Another sequence begins.
}

void ImageProtocols::finishString()
{
    if (string_ == String::Item)
        finishItem();
    else if (const std::optional<Image> image = sixel_->finish())
        drawsAtOrigin_ ? placeAtOrigin(*image) : place(*image, staysAtRight_ ? Cursor::Right : Cursor::Below);
}

void ImageProtocols::finishItem()
{
    if (item_ == "ReportCellSize") {
        if (*answer_)
            (*answer_)("\x1b]1337;ReportCellSize=" + QByteArray::number(size_.cellHeight) + ".0;"
                       + QByteArray::number(size_.cellWidth) + ".0;1.0\x1b\\");
    } else if (item_.startsWith("FilePart=")) {
        const QByteArrayView part = QByteArrayView(item_).sliced(9);
        if (file_ && file_->content.size() + part.size() <= maximumBytes_)
            file_->content.append(part);
        else
            file_.reset();
    } else if (item_.startsWith("FileEnd")) {
        if (const auto file = std::exchange(file_, {}))
            show(*file);
    } else {
        const qsizetype options = item_.indexOf('=') + 1;
        const qsizetype colon = item_.indexOf(':');
        file_ = File{colon < 0 ? item_.sliced(options) : item_.sliced(options, colon - options),
                     colon < 0 ? QByteArray() : item_.sliced(colon + 1)};
        if (item_.startsWith("File="))
            show(*std::exchange(file_, {}));
    }
}

void ImageProtocols::show(const File& file)
{
    double width = 0;
    double height = 0;
    bool isInline = false; // Otherwise it is a download.
    bool keepsRatio = true;
    bool movesCursor = true;
    for (const QByteArray& option : file.options.split(';')) {
        const qsizetype equals = option.indexOf('=');
        const QByteArray name = option.first(std::max<qsizetype>(0, equals));
        const QByteArray value = option.sliced(equals + 1);
        if (name == "inline")
            isInline = value == "1";
        else if (name == "width")
            width = length(value, size_.cellWidth, size_.columns);
        else if (name == "height")
            height = length(value, size_.cellHeight, size_.rows);
        else if (name == "preserveAspectRatio")
            keepsRatio = value != "0";
        else if (name == "doNotMoveCursor")
            movesCursor = value != "1";
    }
    if (!isInline || !imageDecoder())
        return;
    const std::optional<Image> image = imageDecoder()(QByteArray::fromBase64(file.content), [&](QSize natural) {
        QSizeF size = natural;
        if (width > 0 && height > 0)
            size = keepsRatio ? size.scaled(width, height, Qt::KeepAspectRatio) : QSizeF(width, height);
        else if (width > 0)
            size *= width / size.width();
        else if (height > 0)
            size *= height / size.height();
        const double pixels = size.width() * size.height();
        const bool fits = std::max(size.width(), size.height()) <= SixelImage::maximumSide && pixels * 4 <= double(maximumBytes_);
        return fits ? size.toSize().expandedTo({1, 1}) : QSize();
    });
    if (image)
        place(*image, movesCursor ? Cursor::Right : Cursor::Stays);
}

void ImageProtocols::place(const Image& image, Cursor cursor)
{
    // One that a program has not sent to its end would take this as its rest.
    // Any that fails ends it, and files are not allowed.
    give(terminal_, "\x1b_Ga=t,t=f,q=2;\x1b\\");
    const QByteArray pixels = image.pixels.toBase64();
    QByteArray keys = "a=T,f=32,C=1,q=2,s=" + QByteArray::number(image.size.width()) + ",v=" + QByteArray::number(image.size.height()) + ',';
    constexpr qsizetype longest = 4096; // As the protocol says.
    for (qsizetype start = 0; start < pixels.size(); start += longest) {
        const QByteArrayView part = QByteArrayView(pixels).sliced(start).first(std::min(longest, pixels.size() - start));
        give(terminal_, "\x1b_G" + keys + (start + longest < pixels.size() ? "m=1;" : "m=0;") + part + "\x1b\\");
        keys = "q=2,";
    }
    if (cursor == Cursor::Stays)
        return;
    int column = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_X);
    if (cursor == Cursor::Right)
        column = std::min(column + cellsOf(image.size.width(), size_.cellWidth), size_.columns - 1);
    // Down to the last row, which scrolls at the bottom.
    give(terminal_, QByteArray("\x1b" "D").repeated(cellsOf(image.size.height(), size_.cellHeight) - 1));
    give(terminal_, "\x1b[" + QByteArray::number(column + 1) + 'G');
}

void ImageProtocols::placeAtOrigin(const Image& image)
{
    const auto row = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_Y);
    const auto column = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_X);
    const auto setOriginMode = [this](bool on) {
        const GhosttyTerminalModeConfig config{GHOSTTY_MODE_ORIGIN, on};
        ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_MODE, &config);
    };
    const bool hadOriginMode = mode(terminal_, GHOSTTY_MODE_ORIGIN);
    setOriginMode(false);
    give(terminal_, "\x1b[H");
    place(image, Cursor::Stays);
    give(terminal_, "\x1b[" + QByteArray::number(row + 1) + ';' + QByteArray::number(column + 1) + 'H');
    setOriginMode(hadOriginMode);
}

void ImageProtocols::answerGraphics(QByteArrayView parameters)
{
    if (!*answer_)
        return;
    const auto values = numbers(parameters);
    const int item = values[0];
    const int action = values.size() > 1 ? values[1] : 0;
    QByteArray result = "1"; // No such item.
    if (item == 1 || item == 2) {
        if (action != 1 && action != 2 && action != 4) // All but setting it.
            result = "2";
        else if (item == 1)
            result = "0;" + QByteArray::number(SixelImage::colors);
        else
            result = "0;" + QByteArray::number(std::min(size_.columns * size_.cellWidth, SixelImage::maximumSide)) + ';'
                + QByteArray::number(std::min(size_.rows * size_.cellHeight, SixelImage::maximumSide));
    }
    (*answer_)("\x1b[?" + QByteArray::number(item) + ';' + result + 'S');
}

} // namespace terminal_core::detail
