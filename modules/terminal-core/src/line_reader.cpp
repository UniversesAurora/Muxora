#include "line_reader.hpp"

#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <array>
#include <utility>

using namespace Qt::StringLiterals;

namespace terminal_core::detail {
namespace {

template<typename Text>
Text formatted(GhosttyTerminal terminal, const GhosttySelection& selection, GhosttyFormatterFormat format, Text (*made)(QByteArrayView))
{
    using FormatterHandle = UniqueHandle<GhosttyFormatter, ghostty_formatter_free>;
    const auto formatter = create<FormatterHandle>([terminal](const GhosttyAllocator* allocator, GhosttyFormatter* out) {
        return ghostty_formatter_terminal_new(allocator, out, terminal);
    });
    const bool yes = true;
    const bool unwrap = !selection.rectangle; // Each row of a block is one of its own.
    const GhosttyFormatterExtras none = GHOSTTY_FORMATTER_EXTRAS_NONE;
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_EMIT, &format);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_EXTRAS, &none);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_UNWRAP, &unwrap);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_TRIM, &yes);
    ghostty_formatter_set(formatter.get(), GHOSTTY_FORMATTER_OPT_SELECTION, &selection);
    uint8_t* bytes = nullptr;
    size_t length = 0;
    if (ghostty_formatter_format_alloc(formatter.get(), nullptr, &bytes, &length) != GHOSTTY_SUCCESS)
        return {};
    const Text text = made({bytes, qsizetype(length)});
    ghostty_free(nullptr, bytes, length);
    return text;
}

} // namespace

QString textOf(GhosttyTerminal terminal, const GhosttySelection& selection)
{
    return formatted<QString>(terminal, selection, GHOSTTY_FORMATTER_FORMAT_PLAIN, [](QByteArrayView text) { return QString::fromUtf8(text); });
}

QString htmlOf(GhosttyTerminal terminal, const GhosttySelection& selection, const QString& style)
{
    QString html = formatted<QString>(terminal, selection, GHOSTTY_FORMATTER_FORMAT_HTML,
                                      [](QByteArrayView text) { return QString::fromUtf8(text); });
    if (html.isEmpty())
        return html;
    // Word runs lines and blanks together in any other element, and begins a
    // line with every <div>. The text has neither tags nor quotes of its own.
    html.replace(u"<div style=\"display: inline;"_s, u"<span style=\""_s).replace(u"</div>"_s, u"</span>"_s);
    html.replace(html.indexOf(u"<div"), 4, u"<pre"_s).replace(html.lastIndexOf(u"</span>"), 7, u"</pre>"_s);
    // So what stands between two quotes is an attribute, and the first is the
    // style of the whole.
    QStringList parts = html.split(u'"');
    const auto name = [](const GhosttyColorRgb& color) { return QString::asprintf("#%02x%02x%02x", color.r, color.g, color.b); };
    std::array<GhosttyColorRgb, 256> palette{};
    ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE, palette.data());
    // Mail and word processors know no variables.
    static const QRegularExpression variable(u"var\\(--vt-palette-(\\d+)\\)"_s);
    for (qsizetype i = 3; i < parts.size(); i += 2) {
        for (auto match = variable.match(parts[i]); match.hasMatch(); match = variable.match(parts[i]))
            parts[i].replace(match.capturedStart(), match.capturedLength(), name(palette.at(match.captured(1).toUInt())));
    }
    parts[1] += u" color: %1; background-color: %2; "_s.arg(name(get<GhosttyColorRgb>(terminal, GHOSTTY_TERMINAL_DATA_COLOR_FOREGROUND)),
                                                            name(get<GhosttyColorRgb>(terminal, GHOSTTY_TERMINAL_DATA_COLOR_BACKGROUND)))
        + style.toHtmlEscaped();
    return parts.join(u'"');
}

QByteArray styledTextOf(GhosttyTerminal terminal, const GhosttySelection& selection)
{
    return formatted<QByteArray>(terminal, selection, GHOSTTY_FORMATTER_FORMAT_VT, [](QByteArrayView text) { return text.toByteArray(); });
}

LineReader::LineReader(GhosttyTerminal terminal)
    : terminal_(terminal)
{
    setNext(cursorRow(terminal));
}

qsizetype LineReader::untilRead(QByteArrayView bytes)
{
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        const char byte = bytes.at(i);
        const Sequence before = std::exchange(sequence_, Sequence::None);
        if (byte == '\x1b') {
            sequence_ = Sequence::Escape;
        } else if (before == Sequence::Escape && byte == '[') {
            sequence_ = Sequence::Control;
            parameter_ = '0';
        } else if (before == Sequence::Escape && byte == 'c') {
            erased_ = Erased::Everything;
            return i + 1;
        } else if (before == Sequence::Control && byte >= '0' && byte <= '9') {
            sequence_ = Sequence::Control;
            parameter_ = byte;
        } else if (before == Sequence::Control && byte == 'J' && (parameter_ == '0' || parameter_ == '2')) {
            erased_ = parameter_ == '0' ? Erased::Below : Erased::Screen;
            return i + 1;
        } else if (byte == '\n') {
            return i + 1;
        }
    }
    return bytes.size();
}

void LineReader::read(const std::function<void(const QString&)>& finished)
{
    if (get<GhosttyTerminalScreen>(terminal_, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN) == GHOSTTY_TERMINAL_SCREEN_ALTERNATE)
        return;
    const qint64 cursor = cursorRow(terminal_);
    qint64 row = next();
    // Other lines will come where the erased ones were.
    const Erased erased = std::exchange(erased_, Erased::Nothing);
    if (erased == Erased::Everything) {
        row = cursor;
    } else if (erased == Erased::Screen) {
        row = std::min(row, historyRows(terminal_));
    } else if (erased == Erased::Below) {
        row = std::min(row, cursor + (get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_X) > 0));
    }
    // Not at once: the cursor often only moves to the first of them now.
    while (erased == Erased::Nothing && row < cursor) {
        qint64 last = row;
        while (last < cursor && wraps(terminal_, last))
            ++last;
        if (last == cursor)
            break;
        finished(text(row, last));
        row = last + 1;
    }
    setNext(row);
}

QString LineReader::unfinished() const
{
    return text(next(), std::max(next(), cursorRow(terminal_)));
}

// The cursor's when that line is gone.
qint64 LineReader::next() const
{
    const auto point = pointOf(next_);
    return point ? qint64(point->y) : cursorRow(terminal_);
}

void LineReader::setNext(qint64 row)
{
    track(next_, terminal_, pointAt(0, row));
}

QString LineReader::text(qint64 firstRow, qint64 lastRow) const
{
    const int columns = get<uint16_t>(terminal_, GHOSTTY_TERMINAL_DATA_COLS);
    return textOf(terminal_, {cellAt(terminal_, 0, firstRow), cellAt(terminal_, columns - 1, lastRow), false});
}

} // namespace terminal_core::detail
