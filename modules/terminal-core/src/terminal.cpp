#include <terminal_core/terminal.hpp>

#include "command_places.hpp"
#include "frame_reader.hpp"
#include "grid.hpp"
#include "highlighter.hpp"
#include "image_protocols.hpp"
#include "input_encoder.hpp"
#include "line_reader.hpp"
#include "marking.hpp"
#include "prompt_input.hpp"
#include "search.hpp"
#include "selection.hpp"

#include <QElapsedTimer>
#include <QScopedValueRollback>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <limits>
#include <span>

using namespace Qt::StringLiterals;

namespace terminal_core {
namespace {

using namespace detail;

// The library's advice for how long a program may hold its output back.
constexpr qint64 longestHoldMs = 1000;

QString text(GhosttyString string)
{
    return QString::fromUtf8(reinterpret_cast<const char*>(string.ptr), qsizetype(string.len));
}

GhosttyString borrowed(QByteArrayView bytes)
{
    return {reinterpret_cast<const uint8_t*>(bytes.data()), size_t(bytes.size())};
}

GhosttyColorRgb color(Rgb rgb)
{
    return {uint8_t(rgb >> 16), uint8_t(rgb >> 8), uint8_t(rgb)};
}

QString hyperlinkOf(const GhosttyGridRef& cell)
{
    size_t length = 0;
    ghostty_grid_ref_hyperlink_uri(&cell, nullptr, 0, &length);
    if (length == 0)
        return {};
    QByteArray address(qsizetype(length), Qt::Uninitialized);
    if (ghostty_grid_ref_hyperlink_uri(&cell, reinterpret_cast<uint8_t*>(address.data()), length, &length)
        != GHOSTTY_SUCCESS)
        return {};
    return QString::fromUtf8(address);
}

// Where the cursor was, also when that is after the last cell of its row.
struct CursorPlace {
    TrackedCell cell;
    bool afterCell = false;
};

using RowAndColumn = std::pair<qint64, int>;

RowAndColumn cursorPlace(GhosttyTerminal terminal)
{
    return {cursorRow(terminal), get<uint16_t>(terminal, GHOSTTY_TERMINAL_DATA_CURSOR_X)
                + get<bool>(terminal, GHOSTTY_TERMINAL_DATA_CURSOR_PENDING_WRAP)};
}

void keep(CursorPlace& place, GhosttyTerminal terminal, const RowAndColumn& at)
{
    place.afterCell = at.second == get<uint16_t>(terminal, GHOSTTY_TERMINAL_DATA_COLS);
    track(place.cell, terminal, pointAt(at.second - place.afterCell, at.first));
}

// The very first cell when that place is gone.
RowAndColumn placeOf(const CursorPlace& place)
{
    const auto point = pointOf(place.cell);
    return point ? RowAndColumn{point->y, point->x + place.afterCell} : RowAndColumn{0, 0};
}

// Callbacks and strings are passed as themselves, everything else by address.
template <typename T>
void set(GhosttyTerminal terminal, GhosttyTerminalOption option, const T& value)
{
    if constexpr (std::is_pointer_v<T>)
        ghostty_terminal_set(terminal, option, reinterpret_cast<const void*>(value));
    else
        ghostty_terminal_set(terminal, option, &value);
}

GhosttyTerminal newTerminal(const Size& size)
{
    GhosttyTerminal terminal = nullptr;
    if (ghostty_terminal_new(nullptr, &terminal, uint16_t(size.columns), uint16_t(size.rows)) != GHOSTTY_SUCCESS)
        throw std::bad_alloc();
    return terminal;
}

} // namespace

class Terminal::Private {
public:
    Private(const Options& options, Events events)
        : events(std::move(events))
        , size(options.size)
        , terminal(newTerminal(options.size))
        , selection(terminal.get())
        , promptInput(terminal.get())
        , commands(terminal.get())
        , historyLines(size_t(std::max<qsizetype>(options.historyLines, 0)))
        , historyBytes(historyLines > 0 ? size_t(std::max<qsizetype>(options.historyBytes, 0)) : 0)
        , imageBytes(options.imageBytes)
    {
        if (imageBytes > 0)
            images.emplace(imageBytes);
        GhosttyTerminal t = terminal.get();
        set(t, GHOSTTY_TERMINAL_OPT_USERDATA, this);
        set(t, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES, historyLines);
        // Only the limit in bytes can turn the history off altogether.
        set(t, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, historyBytes);
        set(t, GHOSTTY_TERMINAL_OPT_RESIZE_PULL_SCROLLBACK, options.resizeRevealsHistory);
        // Only what programs send themselves: the names of files, which they
        // may send as well, would be those of this computer. The library
        // leaves that off unless told.
        set(t, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT, uint64_t(options.imageBytes));
        resize(options.size);
        setColors(options.colors);
        connectEvents();
    }

    void resize(const Size& newSize)
    {
        if (newSize.columns != size.columns)
            counted.cell.reset(); // Lines take other rows then.
        size = newSize;
        if (marking)
            marking->hold(false);
        ghostty_terminal_resize(terminal.get(), uint16_t(size.columns), uint16_t(size.rows), uint32_t(size.cellWidth),
                                uint32_t(size.cellHeight));
        if (search)
            search->restart();
        if (marking)
            marking->check();
    }

    void setColors(const Colors& chosen)
    {
        colors = chosen;
        const bool wasDark = dark;
        GhosttyTerminal t = terminal.get();
        const GhosttyColorRgb background = color(colors.background);
        dark = ghostty_color_perceived_luminance(&background) <= 0.5;
        set(t, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, background);
        set(t, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, color(colors.foreground));
        const GhosttyColorRgb cursor = color(colors.cursor);
        ghostty_terminal_set(t, GHOSTTY_TERMINAL_OPT_COLOR_CURSOR, colors.cursor != 0 ? &cursor : nullptr);
        std::array<GhosttyColorRgb, 256> palette;
        ghostty_color_palette_default(palette.data());
        std::ranges::transform(colors.palette, palette.begin(), color);
        ghostty_terminal_set(t, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, palette.data());
        if (dark != wasDark && mode(t, GHOSTTY_MODE_REPORT_COLOR_SCHEME))
            report(dark ? "\x1b[?997;1n" : "\x1b[?997;2n");
    }

    // Also the one that is being typed.
    void forgetCommand()
    {
        promptInput.reset();
        commands.stop();
        outputStart.cell.reset();
    }

    void type(QByteArrayView bytes)
    {
        if (!events.typed || bytes.isEmpty())
            return;
        keep(readEnd, terminal.get(), cursorPlace(terminal.get()));
        events.typed(bytes);
    }

    void tell(const TypedInput& typed) const
    {
        if (events.input)
            events.input(typed);
    }

    void report(QByteArrayView bytes) const
    {
        if (events.reported && !bytes.isEmpty())
            events.reported(bytes);
    }

    void connectEvents();
    Frame read();
    void holdFrame();
    void takeOver(QPointF position, int shift);
    QString hyperlinkAt(int column, int row) const;
    std::optional<CommandMark::LineRange> output();
    qint64 countedTop(qint64 row);
    std::optional<qint64> firstCounted() const;

    Events events;
    Listener listener;
    std::optional<LineReader> lines; // When somebody listens.
    Size size;
    bool dark = true;
    bool pasting = false; // What the library sends meanwhile is what the user does.
    bool scrollOnOutput = false;
    TerminalHandle terminal;
    FrameReader reader;
    InputEncoder input;
    Selection selection;
    PromptInput promptInput;
    CommandPlaces commands;
    Colors colors;
    CursorPlace outputStart; // Of the command that runs, if any.
    struct {                 // The last row counted, its number, and the highest number ever given out.
        TrackedCell cell;
        qint64 number = 0;
        qint64 highest = 0;
    } counted;
    CursorPlace readEnd; // Of what came before the last input, or was found by readTo().
    CursorPlace lookedEnd; // By readTo(), without a match.
    size_t historyLines;
    size_t historyBytes;
    qsizetype imageBytes;
    std::optional<ImageProtocols> images; // When there may be any.
    std::optional<Highlighter> highlighter;
    std::optional<Search> search;
    std::optional<Marking> marking;
    MarkedRows marked;
    // The finished picture shown while the program draws the next one.
    std::optional<Frame> held;
    QHash<QPoint, QString> heldLinks; // By column and row.
    QElapsedTimer heldSince;
};

Frame Terminal::Private::read()
{
    uint64_t nextImage = 0;
    const auto now = uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    const bool moving = ghostty_kitty_graphics_animation_tick(get<GhosttyKittyGraphics>(terminal.get(), GHOSTTY_TERMINAL_DATA_KITTY_GRAPHICS),
                                                              now, &nextImage) == GHOSTTY_SUCCESS;
    Frame frame = reader.read(terminal.get(), {size.cellWidth, size.cellHeight});
    if (moving && !frame.images.isEmpty())
        frame.nextImageMs = int(std::min<uint64_t>(nextImage - std::min(nextImage, now), std::numeric_limits<int>::max()));
    if (highlighter && get<GhosttyTerminalScreen>(terminal.get(), GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN) == GHOSTTY_TERMINAL_SCREEN_PRIMARY)
        highlighter->apply(frame);
    if (search) {
        search->advance(); // Or its matches would be those of an earlier frame.
        marked.apply(frame, search->shown(frame.columns, int(frame.rowCount())));
    }
    if (marking) {
        const auto place = marking->place();
        const qint64 row = place ? place->y - frame.firstRow : -1;
        frame.cursor = {};
        if (row >= 0 && row < frame.rowCount()) {
            const QList<Cell>& cells = frame.row(row)->cells;
            frame.cursor = {.column = place->x, .row = int(row), .visible = true,
                            .wide = place->x < cells.size() && cells.at(place->x).columns == 2};
        }
    }
    return frame;
}

// The pointer has selected something, or nothing.
void Terminal::Private::takeOver(QPointF position, int shift)
{
    held.reset();
    if (!marking)
        return;
    const GhosttyPointCoordinate cell = shownCellAt(size, position, shift);
    if (selection.exists())
        marking->takeOver();
    else
        marking->put(cell.x, shownRow(terminal.get()) + cell.y);
}

void Terminal::Private::holdFrame()
{
    held = read();
    held->nextImageMs = -1; // It stands still.
    heldSince.start();
    // Soon the terminal only knows the links of the next picture.
    heldLinks.clear();
    for (int y = 0; y < held->rowCount(); ++y) {
        const Row& row = *held->row(y);
        for (int x = 0; row.links && x < row.cells.size(); ++x) {
            if (row.cells.at(x).hyperlink)
                heldLinks.insert({x, y}, hyperlinkAt(x, y));
        }
    }
}

QString Terminal::Private::hyperlinkAt(int column, int row) const
{
    GhosttyPoint point{};
    point.tag = GHOSTTY_POINT_TAG_VIEWPORT;
    point.value.coordinate = {uint16_t(column), uint32_t(row)};
    GhosttyGridRef cell{};
    if (ghostty_terminal_grid_ref(terminal.get(), point, &cell) != GHOSTTY_SUCCESS)
        return {};
    return hyperlinkOf(cell);
}

// The rows of what the command has written.
std::optional<CommandMark::LineRange> Terminal::Private::output()
{
    GhosttyTerminal t = terminal.get();
    const auto start = placeOf(outputStart), end = cursorPlace(t);
    if (end <= start)
        return std::nullopt;
    auto [first, column] = start;
    if (column > 0 && first < end.first) { // Often only the rest of the command line.
        QString rest;
        appendText(t, first, column, get<uint16_t>(t, GHOSTTY_TERMINAL_DATA_COLS), rest);
        first += rest.isEmpty();
    }
    const qint64 last = end.first - (end.second == 0);
    if (last < first)
        return std::nullopt;
    const qint64 top = countedTop(last);
    return CommandMark::LineRange{top + first, top + last};
}

// The same as firstCounted(), and goes on counting from a row.
qint64 Terminal::Private::countedTop(qint64 row)
{
    // When the last counted one is gone, so are all before it: any higher number will do.
    const qint64 top = firstCounted().value_or(counted.highest + 1);
    const qint64 anchor = std::max(row, cursorRow(terminal.get()));
    track(counted.cell, terminal.get(), pointAt(0, anchor));
    counted.number = top + anchor;
    counted.highest = std::max(counted.highest, top + historyRows(terminal.get()) + size.rows - 1);
    return top;
}

// The number of the oldest row there is.
std::optional<qint64> Terminal::Private::firstCounted() const
{
    const auto point = pointOf(counted.cell);
    return point ? std::optional(counted.number - point->y) : std::nullopt;
}

void Terminal::Private::connectEvents()
{
    GhosttyTerminal t = terminal.get();
    set(t, GHOSTTY_TERMINAL_OPT_WRITE_PTY,
        GhosttyTerminalWritePtyFn([](GhosttyTerminal, void* userdata, const uint8_t* data, size_t length) {
            auto* d = static_cast<Private*>(userdata);
            d->pasting ? d->type({data, qsizetype(length)}) : d->report({data, qsizetype(length)});
        }));
    set(t, GHOSTTY_TERMINAL_OPT_SIZE,
        GhosttyTerminalSizeFn([](GhosttyTerminal, void* userdata, GhosttySizeReportSize* out) {
            const Size& size = static_cast<Private*>(userdata)->size;
            *out = {uint16_t(size.rows), uint16_t(size.columns), uint32_t(size.cellWidth), uint32_t(size.cellHeight)};
            return true;
        }));
    set(t, GHOSTTY_TERMINAL_OPT_COLOR_SCHEME,
        GhosttyTerminalColorSchemeFn([](GhosttyTerminal, void* userdata, GhosttyColorScheme* out) {
            *out = static_cast<Private*>(userdata)->dark ? GHOSTTY_COLOR_SCHEME_DARK : GHOSTTY_COLOR_SCHEME_LIGHT;
            return true;
        }));
    if (images)
        set(t, GHOSTTY_TERMINAL_OPT_DEVICE_ATTRIBUTES,
            GhosttyTerminalDeviceAttributesFn([](GhosttyTerminal, void*, GhosttyDeviceAttributes* out) {
                out->primary.conformance_level = GHOSTTY_DA_CONFORMANCE_VT220;
                out->primary.features[0] = GHOSTTY_DA_FEATURE_SIXEL;
                out->primary.features[1] = GHOSTTY_DA_FEATURE_ANSI_COLOR;
                out->primary.num_features = 2;
                out->secondary.device_type = GHOSTTY_DA_DEVICE_TYPE_VT220;
                return true;
            }));
    set(t, GHOSTTY_TERMINAL_OPT_RENDER_HOLD,
        GhosttyTerminalRenderHoldFn([](GhosttyTerminal, void* userdata, bool begins) {
            auto* d = static_cast<Private*>(userdata);
            if (!begins) {
                d->held.reset();
                return;
            }
            d->holdFrame();
        }));
    if (events.titleChanged)
        set(t, GHOSTTY_TERMINAL_OPT_TITLE_CHANGED,
            GhosttyTerminalTitleChangedFn([](GhosttyTerminal terminal, void* userdata) {
                static_cast<Private*>(userdata)->events.titleChanged(
                    text(get<GhosttyString>(terminal, GHOSTTY_TERMINAL_DATA_TITLE)));
            }));
    if (events.workingDirectoryChanged)
        set(t, GHOSTTY_TERMINAL_OPT_PWD_CHANGED,
            GhosttyTerminalPwdChangedFn([](GhosttyTerminal terminal, void* userdata) {
                static_cast<Private*>(userdata)->events.workingDirectoryChanged(
                    text(get<GhosttyString>(terminal, GHOSTTY_TERMINAL_DATA_PWD)));
            }));
    if (events.bell)
        set(t, GHOSTTY_TERMINAL_OPT_BELL, GhosttyTerminalBellFn([](GhosttyTerminal, void* userdata) {
                static_cast<Private*>(userdata)->events.bell();
            }));
    if (events.notification)
        set(t, GHOSTTY_TERMINAL_OPT_DESKTOP_NOTIFICATION,
            GhosttyTerminalDesktopNotificationFn(
                [](GhosttyTerminal, void* userdata, const GhosttyTerminalDesktopNotification* notification) {
                    static_cast<Private*>(userdata)->events.notification(text(notification->title),
                                                                         text(notification->body));
                }));
    if (events.progressChanged)
        set(t, GHOSTTY_TERMINAL_OPT_PROGRESS_REPORT,
            GhosttyTerminalProgressReportFn(
                [](GhosttyTerminal, void* userdata, const GhosttyTerminalProgressReport* report) {
                    static_assert(int(Progress::State::Paused) == GHOSTTY_TERMINAL_PROGRESS_STATE_PAUSE);
                    static_cast<Private*>(userdata)->events.progressChanged(
                        {Progress::State(report->state), report->progress});
                }));
    if (events.programStatus)
        set(t, GHOSTTY_TERMINAL_OPT_PROGRAM_STATUS,
            GhosttyTerminalProgramStatusFn(
                [](GhosttyTerminal, void* userdata, const GhosttyTerminalProgramStatus* report) {
                    static_assert(int(ProgramStatus::State::Clear) == GHOSTTY_PROGRAM_STATUS_STATE_CLEAR);
                    static_assert(int(ProgramStatus::Need::Login) == GHOSTTY_PROGRAM_STATUS_KIND_AUTH);
                    static_cast<Private*>(userdata)->events.programStatus(
                        {ProgramStatus::State(report->state), ProgramStatus::Need(report->kind), report->progress,
                         text(report->id), text(report->title), text(report->message)});
                }));
    set(t, GHOSTTY_TERMINAL_OPT_SEMANTIC_PROMPT,
        GhosttyTerminalSemanticPromptFn(
            [](GhosttyTerminal terminal, void* userdata, const GhosttyTerminalSemanticPrompt* event) {
                static_assert(int(CommandMark::Kind::CommandEnd) + 1 == GHOSTTY_SEMANTIC_PROMPT_COMMAND_END);
                auto* d = static_cast<Private*>(userdata);
                const bool primary = get<GhosttyTerminalScreen>(terminal, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN)
                    == GHOSTTY_TERMINAL_SCREEN_PRIMARY;
                CommandMark mark{CommandMark::Kind(event->kind - GHOSTTY_SEMANTIC_PROMPT_PROMPT_START), {},
                                 primary ? text(event->command) : QString()};
                if (event->has_exit_code)
                    mark.exitCode = event->exit_code;
                if (primary && mark.kind == CommandMark::Kind::OutputStart) {
                    const auto typed = d->promptInput.read();
                    mark.prompt = d->promptInput.promptText();
                    mark.screenCommandEmpty = !typed || typed->text.trimmed().isEmpty();
                    if (mark.commandLine.isEmpty() && typed) {
                        // Its first blanks may tell shells not to remember it.
                        mark.commandLine = typed->text.first(typed->text.lastIndexOf(QRegularExpression(u"\\S"_s)) + 1);
                    }
                    keep(d->outputStart, terminal, cursorPlace(terminal));
                } else if (primary && d->outputStart.cell
                           && (mark.kind == CommandMark::Kind::CommandEnd || mark.kind == CommandMark::Kind::PromptStart)) {
                    mark.output = d->output();
                    d->outputStart.cell.reset();
                }
                d->promptInput.follow(*event);
                d->commands.follow(*event);
                if (d->events.commandMark)
                    d->events.commandMark(mark);
            }));
    set(t, GHOSTTY_TERMINAL_OPT_RESET,
        GhosttyTerminalResetFn([](GhosttyTerminal, void* userdata) { static_cast<Private*>(userdata)->forgetCommand(); }));
    if (events.unknownCommand) {
        set(t, GHOSTTY_TERMINAL_OPT_UNKNOWN_SEQUENCE,
            GhosttyTerminalUnknownSequenceFn([](GhosttyTerminal, void* userdata, const GhosttyTerminalUnknownSequence* sequence) {
                if (sequence->tag == GHOSTTY_TERMINAL_UNKNOWN_SEQUENCE_OSC && !sequence->value.osc.truncated)
                    static_cast<Private*>(userdata)->events.unknownCommand(text(sequence->value.osc.content));
            }));
        const size_t limit = 1'000'000; // Reserved by none that is shorter.
        ghostty_terminal_set(t, GHOSTTY_TERMINAL_OPT_UNKNOWN_MAX_BYTES, &limit);
    }
    if (events.clipboardWrite)
        set(t, GHOSTTY_TERMINAL_OPT_CLIPBOARD_WRITE,
            GhosttyTerminalClipboardWriteFn(
                [](GhosttyTerminal, void* userdata, const GhosttyClipboardWrite* request) {
                    const std::span contents(request->contents, request->contents_len);
                    const auto plain = std::ranges::find_if(contents, [](const GhosttyClipboardContent& content) {
                        return text(content.mime).startsWith(QLatin1String("text/plain"));
                    });
                    auto reply = GHOSTTY_INIT_SIZED(GhosttyClipboardWriteReply);
                    reply.result = plain == contents.end() ? GHOSTTY_CLIPBOARD_WRITE_RESULT_UNSUPPORTED
                        : static_cast<Private*>(userdata)->events.clipboardWrite(text(plain->data))
                        ? GHOSTTY_CLIPBOARD_WRITE_RESULT_SUCCESS
                        : GHOSTTY_CLIPBOARD_WRITE_RESULT_DENIED;
                    request->reply(request, &reply);
                }));
}

Terminal::Terminal(const Options& options, Events events)
    : d(std::make_unique<Private>(options, std::move(events)))
{
}

Terminal::~Terminal() = default;

void Terminal::write(QByteArrayView bytes)
{
    if (d->marking)
        d->marking->hold(true);
    for (QByteArrayView rest = bytes; !rest.isEmpty();) {
        const QByteArrayView part = rest.first(d->lines ? d->lines->untilRead(rest) : rest.size());
        rest = rest.sliced(part.size());
        if (d->images)
            d->images->write(d->terminal.get(), d->size, d->events.reported, part);
        else
            ghostty_terminal_vt_write(d->terminal.get(), reinterpret_cast<const uint8_t*>(part.data()), size_t(part.size()));
        if (d->lines)
            d->lines->read(d->listener.line);
        if (d->search)
            d->search->changed();
    }
    if (d->marking)
        d->marking->check();
    else if (d->scrollOnOutput && !bytes.isEmpty() && !d->selection.selecting()
             && shownRow(d->terminal.get()) != historyRows(d->terminal.get()))
        scrollToBottom();
    if (d->listener.bytes)
        d->listener.bytes(bytes);
}

void Terminal::setListener(Listener listener)
{
    if (!listener.line)
        d->lines.reset();
    else if (!d->lines)
        d->lines.emplace(d->terminal.get());
    d->listener = std::move(listener);
}

QString Terminal::unfinishedLine() const
{
    return d->lines ? d->lines->unfinished() : LineReader(d->terminal.get()).unfinished();
}

void Terminal::sendKey(const KeyInput& input)
{
    // The program still hears that a key it knows of is up again.
    const bool released = input.action == KeyInput::Action::Release;
    if (d->marking && !released)
        return;
    if (!released && input.key != Qt::Key_Shift && input.key != Qt::Key_Control && input.key != Qt::Key_Alt
        && input.key != Qt::Key_AltGr && input.key != Qt::Key_Meta)
        d->tell(input);
    d->type(d->input.key(d->terminal.get(), input));
}

void Terminal::sendText(const QString& text)
{
    if (d->marking)
        return;
    d->tell(TextInput{text});
    d->type(text.toUtf8());
}

bool Terminal::isSafeToPaste(const QString& text) const
{
    if (mode(d->terminal.get(), GHOSTTY_MODE_BRACKETED_PASTE))
        return !text.contains("\x1b[201~"_L1); // Which would end it.
    const QByteArray utf8 = text.toUtf8();
    return ghostty_paste_is_safe(utf8.constData(), size_t(utf8.size()));
}

void Terminal::paste(const QString& text)
{
    const QByteArray utf8 = text.toUtf8();
    const GhosttyString mime = borrowed("text/plain");
    auto request = GHOSTTY_INIT_SIZED(GhosttyPaste);
    request.location = GHOSTTY_CLIPBOARD_LOCATION_STANDARD;
    request.source = GHOSTTY_PASTE_SOURCE_CLIPBOARD;
    request.mimes = &mime;
    request.mimes_len = 1;
    request.allow_unsafe = true;
    request.reader.userdata = const_cast<QByteArray*>(&utf8);
    request.reader.read = [](void* userdata, GhosttyString, GhosttyWriter writer) {
        const auto& bytes = *static_cast<const QByteArray*>(userdata);
        return writer.write(writer.userdata, reinterpret_cast<const uint8_t*>(bytes.constData()), size_t(bytes.size()));
    };
    const QScopedValueRollback pasting(d->pasting, true);
    ghostty_terminal_paste(d->terminal.get(), &request, nullptr);
    d->tell(TextInput{text, true});
}

void Terminal::type(const TypedInput& input)
{
    if (const auto* key = std::get_if<KeyInput>(&input)) {
        KeyInput one = *key;
        one.action = KeyInput::Action::Press;
        sendKey(one);
        one.action = KeyInput::Action::Release;
        sendKey(one);
    } else if (const auto& text = std::get<TextInput>(input); text.pasted) {
        paste(text.text);
    } else {
        sendText(text.text);
    }
}

bool Terminal::moveCursorTo(QPointF position, int shift)
{
    if (d->marking)
        return false;
    const GhosttyPointCoordinate cell = shownCellAt(d->size, position, shift);
    const int steps = d->promptInput.stepsTo(cell.x, shownRow(d->terminal.get()) + cell.y);
    if (steps == 0)
        return false;
    const bool right = steps > 0;
    KeyInput press{KeyInput::Action::Press, right ? Qt::Key_Right : Qt::Key_Left, {}, {},
                   right ? 0x14du : 0x14bu, right ? 0x27u : 0x25u};
    KeyInput release = press;
    release.action = KeyInput::Action::Release;
    const QByteArray one = d->input.key(d->terminal.get(), press) + d->input.key(d->terminal.get(), release);
    for (int i = 0; i < std::abs(steps); ++i)
        d->tell(press);
    d->type(one.repeated(std::abs(steps)));
    return true;
}

void Terminal::sendFocus(bool focused)
{
    if (mode(d->terminal.get(), GHOSTTY_MODE_FOCUS_EVENT))
        d->report(focused ? "\x1b[I" : "\x1b[O");
}

bool Terminal::wantsMouse() const
{
    return !d->marking && get<bool>(d->terminal.get(), GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING);
}

bool Terminal::sendMouse(const MouseInput& input)
{
    if (d->marking)
        return false;
    if (wantsMouse()) {
        const QByteArray bytes = d->input.mouse(d->terminal.get(), d->size, input);
        if (!bytes.isEmpty() && input.action != MouseInput::Action::Move)
            keep(d->readEnd, d->terminal.get(), cursorPlace(d->terminal.get()));
        d->report(bytes);
        return true;
    }
    // Full-screen programs without mouse support have no history to scroll;
    // the wheel moves inside them with the arrow keys.
    const bool up = input.button == MouseInput::Button::WheelUp;
    const bool down = input.button == MouseInput::Button::WheelDown;
    if ((!up && !down) || !alternateScreen()
        || !mode(d->terminal.get(), GHOSTTY_MODE_MOUSE_ALTERNATE_SCROLL))
        return false;
    KeyInput key;
    key.key = up ? Qt::Key_Up : Qt::Key_Down;
    sendKey(key);
    return true;
}

void Terminal::resize(const Size& size)
{
    d->resize(size);
}

void Terminal::setColors(const Colors& colors)
{
    d->setColors(colors);
}

const Colors& Terminal::colors() const
{
    return d->colors;
}

void Terminal::setScrollOnOutput(bool enabled)
{
    d->scrollOnOutput = enabled;
}

void Terminal::setWordSeparators(QStringView separators)
{
    d->selection.setWordSeparators(separators);
}

void Terminal::setHistoryLimit(qsizetype lines, qsizetype bytes)
{
    const size_t maxLines = size_t(std::max<qsizetype>(lines, 0));
    const size_t maxBytes = maxLines > 0 ? size_t(std::max<qsizetype>(bytes, 0)) : 0;
    if (maxLines == d->historyLines && maxBytes == d->historyBytes)
        return;
    d->historyLines = maxLines;
    d->historyBytes = maxBytes;
    GhosttyTerminal t = d->terminal.get();
    set(t, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES, maxLines);
    set(t, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, maxBytes);
    d->held.reset();
    if (d->search)
        d->search->restart();
    if (d->marking)
        d->marking->check();
}

void Terminal::reset()
{
    ghostty_terminal_reset(d->terminal.get());
    d->forgetCommand();
    if (d->images)
        d->images.emplace(d->imageBytes);
    d->held.reset();
    if (d->search)
        d->search->restart();
    if (d->marking)
        d->marking.emplace(d->terminal.get());
}

void Terminal::clear()
{
    if (alternateScreen())
        return;
    const Cursor at = cursor();
    QByteArray erase = "\x1b[3J";
    if (at.row + 1 < d->size.rows)
        erase += "\x1b[" + QByteArray::number(at.row + 2) + ";1H\x1b[J";
    if (at.row > 0)
        erase += "\x1b[H\x1b[" + QByteArray::number(at.row) + "M";
    write(erase + "\x1b[1;" + QByteArray::number(at.column + 1) + "H");
    d->counted.cell.reset();
    scrollToBottom();
}

void Terminal::leaveProgram()
{
    d->forgetCommand();
    // Only from the other screen: this also moves the cursor back to where a
    // program has saved it, which is the corner when none has.
    if (alternateScreen())
        write("\x1b[?1049l");
    // Margins, a hidden cursor, and reports of mouse, focus and keys.
    write("\x1b[!p\x1b[?9001l\x1b[?1000l\x1b[?1002l\x1b[?1003l\x1b[?1004l\x1b[?2004l\x1b[?25h\x1b[m");
    // It may have stopped in the middle of what it has drawn.
    GhosttySelection all{};
    GhosttyPointCoordinate end{};
    if (ghostty_terminal_select_all(d->terminal.get(), &all) == GHOSTTY_SUCCESS
        && ghostty_terminal_point_from_grid_ref(d->terminal.get(), &all.end, GHOSTTY_POINT_TAG_ACTIVE, &end) == GHOSTTY_SUCCESS
        && end.y > get<uint16_t>(d->terminal.get(), GHOSTTY_TERMINAL_DATA_CURSOR_Y))
        write("\x1b[" + QByteArray::number(end.y + 1) + "H");
}

void Terminal::scroll(int rows)
{
    GhosttyTerminalScrollViewport request{};
    request.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA;
    request.value.delta = rows;
    ghostty_terminal_scroll_viewport(d->terminal.get(), request);
    d->held.reset();
}

void Terminal::scrollToRow(qint64 firstRow)
{
    GhosttyTerminalScrollViewport request{};
    request.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW;
    request.value.row = size_t(std::max<qint64>(firstRow, 0));
    ghostty_terminal_scroll_viewport(d->terminal.get(), request);
    d->held.reset();
}

void Terminal::scrollToBottom()
{
    GhosttyTerminalScrollViewport request{};
    request.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM;
    ghostty_terminal_scroll_viewport(d->terminal.get(), request);
    d->held.reset();
}

void Terminal::scrollToPrompt(int count)
{
    GhosttyTerminalScrollViewport request{};
    request.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA_PROMPT;
    request.value.delta_prompt = count;
    ghostty_terminal_scroll_viewport(d->terminal.get(), request);
    d->held.reset();
}

QList<Command> Terminal::commands() const
{
    return alternateScreen() ? QList<Command>() : d->commands.now();
}

void Terminal::pressSelection(QPointF position, qint64 timeNs, qint64 repeatIntervalNs, int shift)
{
    d->selection.press(d->size, position, timeNs, repeatIntervalNs, shift);
    d->takeOver(position, shift);
}

void Terminal::dragSelection(QPointF position, bool rectangle, int shift)
{
    d->selection.drag(d->size, position, rectangle, shift);
    d->takeOver(position, shift);
}

void Terminal::releaseSelection()
{
    d->selection.release();
}

int Terminal::selectionScroll() const
{
    return d->selection.scrollDirection();
}

void Terminal::scrollSelection(QPointF position, bool rectangle, int shift)
{
    d->selection.scroll(d->size, position, rectangle, shift);
    d->takeOver(position, 0);
}

void Terminal::selectAll()
{
    d->selection.selectAll();
    if (d->marking)
        d->marking->takeOver();
}

bool Terminal::selectWordAt(QPointF position, int shift)
{
    const bool selected = d->selection.selectWordAt(d->size, position, shift);
    if (selected)
        d->takeOver(position, shift);
    return selected;
}

bool Terminal::selectOutput()
{
    const bool found = d->selection.selectOutput();
    if (found && d->marking)
        d->marking->takeOver();
    return found;
}

void Terminal::clearSelection()
{
    d->selection.clear();
    if (d->marking)
        d->marking->select(MarkSelection::None);
}

bool Terminal::hasSelection() const
{
    return d->selection.exists();
}

QString Terminal::selectedText() const
{
    return d->selection.text();
}

QString Terminal::selectedHtml(const QString& style, const ShownColorsOf& shown) const
{
    return d->selection.html(style, d->reader.boldIsBright(), shown);
}

QString Terminal::allText() const
{
    GhosttySelection all{};
    return ghostty_terminal_select_all(d->terminal.get(), &all) == GHOSTTY_SUCCESS ? textOf(d->terminal.get(), all) : QString();
}

QByteArray Terminal::styledText(qint64 rows) const
{
    GhosttySelection last{};
    if (ghostty_terminal_select_all(d->terminal.get(), &last) != GHOSTTY_SUCCESS)
        return {};
    GhosttyPointCoordinate end{};
    ghostty_terminal_point_from_grid_ref(d->terminal.get(), &last.end, GHOSTTY_POINT_TAG_SCREEN, &end);
    if (end.y >= rows)
        last.start = cellAt(d->terminal.get(), 0, end.y - rows + 1);
    return styledTextOf(d->terminal.get(), last);
}

Size Terminal::size() const
{
    return d->size;
}

BufferSize Terminal::bufferSize() const
{
    return {d->size.columns, d->size.rows, historyRows(d->terminal.get())};
}

bool Terminal::rowWraps(qint64 row) const
{
    GhosttyTerminal t = d->terminal.get();
    const qint64 history = historyRows(t);
    return row >= -history && row < d->size.rows && wraps(t, history + row);
}

Cursor Terminal::cursor() const
{
    GhosttyTerminal t = d->terminal.get();
    return {.column = get<uint16_t>(t, GHOSTTY_TERMINAL_DATA_CURSOR_X),
            .row = get<uint16_t>(t, GHOSTTY_TERMINAL_DATA_CURSOR_Y),
            .visible = get<bool>(t, GHOSTTY_TERMINAL_DATA_CURSOR_VISIBLE)};
}

QStringList Terminal::rowTexts(qint64 first, qint64 last, int column, int columns) const
{
    GhosttyTerminal t = d->terminal.get();
    const qint64 history = historyRows(t);
    const int end = column + std::min(columns, d->size.columns - column);
    QStringList texts;
    for (qint64 row = std::max(first, -history); row <= std::min(last, qint64(d->size.rows) - 1); ++row) {
        QString text;
        appendText(t, history + row, column, end, text);
        texts << text;
    }
    return texts;
}

QString Terminal::textOfRows(qint64 first, qint64 last) const
{
    GhosttyTerminal t = d->terminal.get();
    const qint64 history = historyRows(t);
    first = std::max(first, -history);
    last = std::min(last, qint64(d->size.rows) - 1);
    return first > last ? QString()
                        : textOf(t, {cellAt(t, 0, history + first), cellAt(t, d->size.columns - 1, history + last), false});
}

std::optional<CellContent> Terminal::cell(qint64 row, int column) const
{
    GhosttyTerminal t = d->terminal.get();
    const qint64 history = historyRows(t);
    if (row < -history || row >= d->size.rows || column < 0 || column >= d->size.columns)
        return std::nullopt;
    const GhosttyGridRef ref = cellAt(t, column, history + row);
    GhosttyCell raw = 0;
    ghostty_grid_ref_cell(&ref, &raw);
    CellContent result;
    Cell& look = result.look;
    if (raw == 0)
        return result;
    GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
    ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide);
    look.columns = !appendCell(ref, raw, result.text) ? 0 : wide == GHOSTTY_CELL_WIDE_WIDE ? 2 : 1;
    ghostty_cell_get(raw, GHOSTTY_CELL_DATA_HAS_HYPERLINK, &look.hyperlink);
    if (look.hyperlink)
        result.hyperlink = hyperlinkOf(ref);

    const auto fromPalette = [t](GhosttyColorPaletteIndex index) {
        std::array<GhosttyColorRgb, 256> palette{};
        ghostty_terminal_get(t, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE, palette.data());
        return rgb(palette[index]);
    };
    const auto colorOf = [&](const GhosttyStyleColor& color) {
        return color.tag == GHOSTTY_STYLE_COLOR_RGB     ? rgb(color.value.rgb)
            : color.tag == GHOSTTY_STYLE_COLOR_PALETTE ? fromPalette(color.value.palette)
                                                       : Rgb(0);
    };
    GhosttyStyle style{};
    ghostty_grid_ref_style(&ref, &style);
    look.foreground = colorOf(style.fg_color);
    look.background = colorOf(style.bg_color);
    look.underlineColor = colorOf(style.underline_color);
    look.attributes = quint8(style.flags & 0xff);
    look.underline = Underline(GHOSTTY_STYLE_UNDERLINE(style));
    // An erased cell has its background instead of a character.
    GhosttyCellContentTag content = GHOSTTY_CELL_CONTENT_CODEPOINT;
    ghostty_cell_get(raw, GHOSTTY_CELL_DATA_CONTENT_TAG, &content);
    if (content == GHOSTTY_CELL_CONTENT_BG_COLOR_RGB) {
        GhosttyColorRgb color{};
        ghostty_cell_get(raw, GHOSTTY_CELL_DATA_COLOR_RGB, &color);
        look.background = rgb(color);
    } else if (content == GHOSTTY_CELL_CONTENT_BG_COLOR_PALETTE) {
        GhosttyColorPaletteIndex index = 0;
        ghostty_cell_get(raw, GHOSTTY_CELL_DATA_COLOR_PALETTE, &index);
        look.background = fromPalette(index);
    }
    return result;
}

QList<FoundText> Terminal::find(const SearchPattern& pattern, qint64 firstRow, qsizetype most) const
{
    const QRegularExpression expression = pattern.expression();
    if (pattern.text.isEmpty() || !expression.isValid())
        return {};
    GhosttyTerminal t = d->terminal.get();
    const qint64 history = historyRows(t);
    const qint64 from = std::clamp(firstRow, -history, qint64(d->size.rows)) + history;
    QList<FoundText> result;
    for (const auto& [first, last] : Search(t, expression).all(from, most)) {
        const GhosttyGridRef end = cellAt(t, last.x, last.y);
        GhosttyCell cell = 0;
        GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
        ghostty_grid_ref_cell(&end, &cell);
        ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
        result.append({first.y - history, first.x, last.y - history,
                       last.x + (wide == GHOSTTY_CELL_WIDE_WIDE ? 2 : 1),
                       textOf(t, {cellAt(t, first.x, first.y), end, false})});
    }
    return result;
}

std::optional<CommandMark::LineRange> Terminal::rowsNow(const CommandMark::LineRange& output) const
{
    const auto top = d->firstCounted();
    if (!top || output.from < *top || alternateScreen())
        return std::nullopt;
    const qint64 screen = *top + historyRows(d->terminal.get());
    return CommandMark::LineRange{output.from - screen, output.to - screen};
}

qint64 Terminal::numberOfRow(qint64 row)
{
    const qint64 fromTop = historyRows(d->terminal.get()) + row;
    return d->countedTop(fromTop) + fromTop;
}

std::optional<CommandMark::LineRange> Terminal::outputSoFar()
{
    return d->outputStart.cell && !alternateScreen() ? d->output() : std::nullopt;
}

QList<UnreadMatch> Terminal::readTo(const QList<QRegularExpression>& patterns, bool again)
{
    constexpr qint64 mostRows = 10'000; // Or a long history would take too long.
    GhosttyTerminal t = d->terminal.get();
    const RowAndColumn end = cursorPlace(t);
    const RowAndColumn start = std::max(placeOf(again ? d->readEnd : d->lookedEnd), {end.first - mostRows, 0});
    RowAndColumn line = start;
    while (line < end) {
        QString text;
        qint64 row = line.first;
        bool goesOn = true;
        for (; goesOn; ++row) {
            appendText(t, row, row == start.first ? start.second : 0, row == end.first ? end.second : d->size.columns, text);
            goesOn = row < end.first && wraps(t, row);
        }
        const RowAndColumn next = std::min(RowAndColumn{row, 0}, end);
        // Behind a question the cursor stands after a blank, which patterns may ask for or not.
        QString withBlank = text;
        if (row > end.first && end.second > 0) {
            QString lastCell;
            appendText(t, end.first, end.second - 1, end.second, lastCell);
            if (lastCell.isEmpty())
                withBlank += u' ';
        }
        QList<UnreadMatch> matches;
        for (const QRegularExpression& pattern : patterns) {
            auto match = pattern.match(text);
            if (!match.hasMatch() && withBlank != text)
                match = pattern.match(withBlank);
            if (match.hasMatch())
                matches.append({&pattern - patterns.constData(), text, match.capturedTexts()});
        }
        if (!matches.isEmpty()) {
            keep(d->readEnd, t, next);
            keep(d->lookedEnd, t, next);
            return matches;
        }
        if (row > end.first)
            break; // The program may go on with this line.
        line = next;
    }
    keep(d->lookedEnd, t, line);
    return {};
}

QRegularExpression SearchPattern::expression() const
{
    QString pattern = regularExpression ? text : QRegularExpression::escape(text);
    if (wholeWord)
        pattern = uR"((?<![\p{L}\p{N}_])(?:%1)(?![\p{L}\p{N}_]))"_s.arg(pattern);
    return QRegularExpression(pattern, caseSensitive ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
}

void Terminal::setUsualCursor(CursorShape shape, bool blinking)
{
    const GhosttyCursorStyle style = shape == CursorShape::Bar ? GHOSTTY_CURSOR_STYLE_BAR
        : shape == CursorShape::Underline                              ? GHOSTTY_CURSOR_STYLE_UNDERLINE
                                                                       : GHOSTTY_CURSOR_STYLE_BLOCK;
    set(d->terminal.get(), GHOSTTY_TERMINAL_OPT_DEFAULT_CURSOR_STYLE, style);
    set(d->terminal.get(), GHOSTTY_TERMINAL_OPT_DEFAULT_CURSOR_BLINK, blinking);
}

void Terminal::setBoldIsBright(bool bright)
{
    d->reader.setBoldIsBright(bright);
}

void Terminal::setHighlights(const QList<HighlightRule>& rules)
{
    d->highlighter.reset();
    if (!rules.isEmpty())
        d->highlighter.emplace(rules);
}

void Terminal::search(const SearchPattern& pattern)
{
    d->search.reset();
    const QRegularExpression expression = pattern.expression();
    if (!pattern.text.isEmpty() && expression.isValid())
        d->search.emplace(d->terminal.get(), expression);
}

bool Terminal::searchOn()
{
    return d->search && d->search->advance();
}

bool Terminal::selectMatch(bool newer)
{
    d->held.reset();
    if (!d->search)
        return false;
    const auto place = d->search->select(newer, d->marking ? d->marking->place() : std::nullopt);
    if (!place)
        return false;
    const qint64 row = place->y;
    const qint64 shown = shownRow(d->terminal.get());
    if (row < shown || row >= shown + d->size.rows)
        scrollToRow(row - d->size.rows / 2);
    if (d->marking)
        d->marking->moveTo(place->x, row);
    return true;
}

void Terminal::startMarking()
{
    d->held.reset();
    if (!d->marking)
        d->marking.emplace(d->terminal.get());
}

void Terminal::stopMarking()
{
    if (!d->marking)
        return;
    d->marking.reset();
    clearSelection();
    scrollToBottom();
}

std::optional<MarkSelection> Terminal::marking() const
{
    return d->marking ? std::optional(d->marking->selection()) : std::nullopt;
}

void Terminal::moveMark(MarkMotion motion, int count)
{
    Q_ASSERT(d->marking);
    d->held.reset();
    d->marking->move(motion, count);
}

bool Terminal::moveMark(const MarkCharacter& wanted, int count, bool again)
{
    Q_ASSERT(d->marking);
    d->held.reset();
    return d->marking->move(wanted, count, again);
}

void Terminal::selectFromMark(MarkSelection selection)
{
    Q_ASSERT(d->marking);
    d->held.reset();
    d->marking->select(selection);
}

bool Terminal::selectWordAtMark(bool big)
{
    Q_ASSERT(d->marking);
    d->held.reset();
    return d->marking->selectWord(big);
}

QString Terminal::goToWordAtMark()
{
    Q_ASSERT(d->marking);
    d->held.reset();
    return d->marking->goToWord();
}

bool Terminal::selectOver(MarkMotion motion, int count)
{
    Q_ASSERT(d->marking);
    d->held.reset();
    return d->marking->selectOver(motion, count);
}

void Terminal::swapMark()
{
    Q_ASSERT(d->marking);
    d->held.reset();
    d->marking->swapEnds();
}

void Terminal::rememberMark()
{
    Q_ASSERT(d->marking);
    d->marking->remember();
}

void Terminal::returnMark()
{
    Q_ASSERT(d->marking);
    d->held.reset();
    d->marking->goBack();
}

void Terminal::keepMark()
{
    Q_ASSERT(d->marking);
    d->marking->settle();
}

SearchProgress Terminal::searchProgress() const
{
    return d->search ? d->search->progress() : SearchProgress();
}

QList<qint64> Terminal::matchRows(qint64 apart) const
{
    return d->search ? d->search->rows(apart) : QList<qint64>();
}

Frame Terminal::frame()
{
    if (d->held && d->heldSince.hasExpired(longestHoldMs)) {
        const GhosttyTerminalModeConfig release{GHOSTTY_MODE_SYNCHRONIZED_OUTPUT, false};
        ghostty_terminal_set(d->terminal.get(), GHOSTTY_TERMINAL_OPT_MODE, &release);
        d->held.reset();
    }
    return d->held ? *d->held : d->read();
}

bool Terminal::holdsFrame() const
{
    return d->held.has_value();
}

QString Terminal::title() const
{
    return text(get<GhosttyString>(d->terminal.get(), GHOSTTY_TERMINAL_DATA_TITLE));
}

QString Terminal::workingDirectory() const
{
    return text(get<GhosttyString>(d->terminal.get(), GHOSTTY_TERMINAL_DATA_PWD));
}

bool Terminal::alternateScreen() const
{
    return get<GhosttyTerminalScreen>(d->terminal.get(), GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN)
        == GHOSTTY_TERMINAL_SCREEN_ALTERNATE;
}

bool Terminal::localEcho() const
{
    return !mode(d->terminal.get(), GHOSTTY_MODE_SEND_RECEIVE_MODE);
}

std::optional<CommandLine> Terminal::commandLine(bool manual) const
{
    return d->marking || alternateScreen() || d->selection.active() ? std::nullopt : d->promptInput.read(manual);
}

QString Terminal::commandLineAfterCursor(bool manual) const
{
    return d->marking || alternateScreen() || d->selection.active() ? QString() : d->promptInput.readAfterCursor(manual);
}

std::optional<CommandLine> Terminal::cursorRowLine() const
{
    return d->marking || alternateScreen() || d->selection.active()
        ? std::nullopt
        : std::optional<CommandLine>(d->promptInput.readCursorRow());
}

QString Terminal::cursorRowAfterCursor() const
{
    return d->marking || alternateScreen() || d->selection.active()
        ? QString()
        : d->promptInput.readCursorRowAfterCursor();
}

QString Terminal::promptText(bool manual) const
{
    return d->marking || alternateScreen() || d->selection.active() ? QString() : d->promptInput.promptText(manual);
}

void Terminal::clearCommandLine()
{
    d->forgetCommand();
}

QString Terminal::hyperlinkAt(int column, int row) const
{
    return d->held ? d->heldLinks.value({column, row}) : d->hyperlinkAt(column, row);
}

qsizetype Terminal::memoryBytes() const
{
    auto usage = GHOSTTY_INIT_SIZED(GhosttyTerminalMemoryUsage);
    ghostty_terminal_get(d->terminal.get(), GHOSTTY_TERMINAL_DATA_MEMORY_USAGE, &usage);
    return qsizetype(usage.primary_resident_bytes + usage.primary_image_bytes + usage.alternate_resident_bytes + usage.alternate_image_bytes);
}

bool Terminal::compressHistory()
{
    GhosttyTerminalCompressionResult result{};
    ghostty_terminal_compress(d->terminal.get(), GHOSTTY_TERMINAL_COMPRESSION_MODE_INCREMENTAL, &result);
    return result == GHOSTTY_TERMINAL_COMPRESSION_RESULT_PENDING;
}

quint64 Terminal::historyActivity() const
{
    uint64_t activity = 0;
    ghostty_terminal_compression_activity(d->terminal.get(), &activity);
    return activity;
}

namespace {
ImageDecoder currentDecoder = nullptr;
}

ImageDecoder detail::imageDecoder()
{
    return currentDecoder;
}

void setImageDecoder(ImageDecoder decoder)
{
    currentDecoder = decoder;
    const GhosttySysDecodePngFn decode = [](void*, const GhosttyAllocator* allocator, const uint8_t* data, size_t length, GhosttySysImage* out) {
        const QByteArrayView file(data, qsizetype(length));
        if (!file.startsWith("\x89PNG"))
            return false;
        const std::optional<Image> image = currentDecoder(file, [](QSize size) { return size; });
        if (!image)
            return false;
        out->data = ghostty_alloc(allocator, size_t(image->pixels.size()));
        if (!out->data)
            return false;
        std::memcpy(out->data, image->pixels.constData(), size_t(image->pixels.size()));
        out->data_len = size_t(image->pixels.size());
        out->width = uint32_t(image->size.width());
        out->height = uint32_t(image->size.height());
        return true;
    };
    ghostty_sys_set(GHOSTTY_SYS_OPT_DECODE_PNG, reinterpret_cast<const void*>(decode));
}

int columnsOf(char32_t character)
{
    return ghostty_unicode_codepoint_width(character);
}

} // namespace terminal_core
