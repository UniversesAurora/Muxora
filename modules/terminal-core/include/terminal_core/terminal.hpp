#pragma once

#include <terminal_core/frame.hpp>
#include <terminal_core/input.hpp>

#include <QByteArray>
#include <QByteArrayView>
#include <QList>
#include <QPoint>
#include <QRegularExpression>
#include <QStringList>
#include <array>
#include <functional>
#include <limits>
#include <memory>
#include <optional>

namespace terminal_core {

// Where a double click ends a word by default, as in VS Code; blanks always do.
inline constexpr QStringView defaultWordSeparators = u" ()[]{}',\"`\u2500\u2018\u2019\u201c\u201d|";

struct Size {
    int columns = 80;
    int rows = 24;
    int cellWidth = 8; // Pixels.
    int cellHeight = 16;

    friend bool operator==(const Size&, const Size&) = default;
};

struct Colors {
    Rgb foreground = 0xffcccccc;
    Rgb background = 0xff0c0c0c;
    Rgb cursor = 0; // Zero lets the view choose.
    // The first 16 of the palette; the rest is the standard colour cube.
    std::array<Rgb, 16> palette{0xff0c0c0c, 0xffc50f1f, 0xff13a10e, 0xffc19c00, 0xff0037da, 0xff881798, 0xff3a96dd,
                                0xffcccccc, 0xff767676, 0xffe74856, 0xff16c60c, 0xfff9f1a5, 0xff3b78ff, 0xffb4009e,
                                0xff61d6d6, 0xfff2f2f2};
};

struct Options {
    Size size;
    Colors colors;
    // History ends at whichever limit is reached first. It is dropped in
    // blocks of some hundred lines, so the limits are approximate.
    qsizetype historyLines = 10'000;
    qsizetype historyBytes = 64 * 1024 * 1024;
    // For each of the two screens; the oldest go first. Only a view that draws
    // images should allow any, as programs are told whether they can use them.
    qsizetype imageBytes = 0;
    // Whether growing the terminal brings lines back from the history. Windows
    // pseudo consoles redraw their own screen instead and need this off.
    bool resizeRevealsHistory = true;
};

// Turns an image file into an image with alpha, or nothing when it is not
// valid. sizeFor() gives the size to scale it to from the one it has, or an
// empty one to refuse it. Called on whichever thread writes to a terminal. Set
// before there is any terminal; without it, programs can only send pixels.
using ImageDecoder = std::optional<Image> (*)(QByteArrayView file, const std::function<QSize(QSize)>& sizeFor);
void setImageDecoder(ImageDecoder decoder);

struct Progress {
    enum class State : quint8 { None, Normal, Error, Indeterminate, Paused };

    State state = State::None;
    int percent = -1; // -1 when not reported.
};

// What a program says that it does (OSC 7501). It may have several records, by
// their IDs: "build/test" is below "build", and the program itself has none.
struct ProgramStatus {
    enum class State : quint8 { Idle, Working, Done, Blocked, Error, Clear }; // Clear removes the record and those below it.
    enum class Need : quint8 { Unknown, Permission, Answer, Login };           // Of Blocked.

    State state = State::Idle;
    Need need = Need::Unknown;
    int percent = -1; // -1 when not reported.
    QString id;
    QString title;
    QString message;
};

// A step of a command, reported by the shell's integration (OSC 133).
struct CommandMark {
    enum class Kind : quint8 { PromptStart, InputStart, OutputStart, CommandEnd };
    // Rows by numbers that stay theirs while they scroll; see Terminal::rowsNow().
    struct LineRange {
        qint64 from = 0;
        qint64 to = 0;

        friend bool operator==(const LineRange&, const LineRange&) = default;
    };

    Kind kind = Kind::PromptStart;
    std::optional<int> exitCode;     // CommandEnd only, when reported.
    QString commandLine;             // OutputStart only: as reported, or as it was on the screen.
    std::optional<LineRange> output; // CommandEnd, or PromptStart instead of it: what is there of it.
    QString prompt;                  // OutputStart only: text on the prompt row before input start.
    bool screenCommandEmpty = false; // OutputStart only: no visible characters were echoed after 133;B.
};

// What the user has typed at the prompt of a shell with integration (OSC 133),
// or on the cursor's row when asked manually without integration.
struct CommandLine {
    QString text; // Up to the cursor.
    QPoint start; // Column and row of the shown frame, above it when scrolled out.
    bool integrated = true;

    friend bool operator==(const CommandLine&, const CommandLine&) = default;
};

// What a terminal tells its owner. Called while the terminal processes output
// or input, on that thread: they must not call the terminal back, and should
// only store or post what they are given. Unset ones are skipped.
struct Events {
    // Bytes for the program, in the order in which they have to be sent: what
    // the user types, and what the terminal itself tells, such as answers to
    // queries, the focus and the pointer.
    std::function<void(QByteArrayView)> typed;
    // What was typed, before it became bytes, which are others in another
    // terminal. Each key once, as it goes down, and none that only changes
    // others. Terminal::type() does it again.
    std::function<void(const TypedInput&)> input;
    std::function<void(QByteArrayView)> reported;
    std::function<void(const QString& title)> titleChanged;
    // As reported: a file URL (OSC 7) or a plain path (OSC 9;9).
    std::function<void(const QString& location)> workingDirectoryChanged;
    std::function<void()> bell;
    std::function<void(const QString& title, const QString& body)> notification;
    std::function<void(const Progress&)> progressChanged;
    std::function<void(const ProgramStatus&)> programStatus;
    std::function<void(const CommandMark&)> commandMark;
    // The program wants to replace the clipboard (OSC 52). Returns whether
    // that is allowed. Programs can never read the clipboard.
    std::function<bool(const QString& text)> clipboardWrite;
    // An OSC that terminals do not know, from its number on: for what somebody
    // has agreed on with a program.
    std::function<void(const QString& content)> unknownCommand;
};

// Follows what the program writes, for example to keep it in a file. Called
// under the same rules as Events.
struct Listener {
    std::function<void(QByteArrayView)> bytes; // As it comes, after the lines that it finishes.
    // Text of a line once the program has gone on to the next, without colours
    // and drawn over as often as the program liked. Full-screen programs have
    // no such lines.
    std::function<void(const QString& text)> line;
};

// Colours for text that matches; zero keeps the program's own.
struct HighlightRule {
    QRegularExpression match;
    Rgb foreground = 0;
    Rgb background = 0;
};

// What to look for. Lines that wrap at the edge count as one, and nothing
// matches over several.
struct SearchPattern {
    QString text;
    bool caseSensitive = false;
    bool wholeWord = false;
    bool regularExpression = false;

    [[nodiscard]] QRegularExpression expression() const;
    friend bool operator==(const SearchPattern&, const SearchPattern&) = default;
};

struct SearchProgress {
    qsizetype found = 0;
    qsizetype current = -1; // From the newest; -1 before going to one.
    bool complete = true;

    friend bool operator==(const SearchProgress&, const SearchProgress&) = default;
};

// How keys move the user's own place in the text. Lines count as one where they
// only wrap at the edge; "big" words end at blanks only.
enum class MarkMotion : quint8 {
    Left, Right, Up, Down,
    WordStart, WordEnd, WordBack, BigWordStart, BigWordEnd, BigWordBack,
    LineStart, LineText, LineEnd,
    Bracket, // To the one that belongs to the next one in the line.
    ParagraphBack, ParagraphOn, // To the empty line around it.
    PromptBack, PromptOn, // Needs the shell's integration, as scrollToPrompt().
    ShownTop, ShownMiddle, ShownBottom,
    Top, Bottom,
    // What is shown moves, and the place only as far as it has to.
    HalfPageUp, HalfPageDown, PageUp, PageDown, RowUp, RowDown,
    ToTop, ToMiddle, ToBottom, // The place itself is shown there.
};
enum class MarkSelection : quint8 { None, Characters, Lines, Block };
// Where to go in the line: onto a character, or next to it.
struct MarkCharacter {
    char32_t character = 0;
    bool forward = true;
    bool before = false;
};

struct BufferSize {
    int columns = 0;
    int rows = 0;
    qint64 historyRows = 0;
};

struct CellContent {
    QString text; // Empty when it shows none.
    Cell look;    // Without its character. Colours are zero for the terminal's own.
    QString hyperlink;
};

// The colours that text and what is behind it have on the screen, zero for the
// terminal's own. The character of the cell is any.
using ShownColorsOf = std::function<std::pair<Rgb, Rgb>(const Cell& look)>;

// Rows count from the top of the screen, and history has negative ones.
struct FoundText {
    qint64 row = 0;
    int column = 0;
    qint64 endRow = 0;
    int endColumn = 0; // After the last cell.
    QString text;
};

// Of a shell with integration.
struct Command {
    enum class State : quint8 { Running, Succeeded, Failed, Ended }; // Ended: the shell did not say how.

    qint64 row = 0; // Of its prompt, from the top of the history.
    State state = State::Running;

    friend bool operator==(const Command&, const Command&) = default;
};

struct UnreadMatch {
    qsizetype pattern = 0; // Its place in the list.
    QString line;
    QStringList captured; // The first is all that matches.
};

// A terminal: takes what a program writes, keeps screen and history, and turns
// input into what the program expects. It knows nothing of where the bytes
// come from or how a frame is drawn.
//
// Not thread-safe. Its owner uses it from one thread at a time.
class Terminal final {
public:
    explicit Terminal(const Options& options, Events events = {});
    ~Terminal();
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    void write(QByteArrayView bytes);

    void setListener(Listener listener);
    // What is there of the line that the listener gets next, or of the cursor's
    // without one. Also while selecting and marking.
    [[nodiscard]] QString unfinishedLine() const;

    // Neither these nor the text below while marking.
    void sendKey(const KeyInput& input);
    // Text from an input method, which is neither a key nor a paste.
    void sendText(const QString& text);
    void paste(const QString& text);
    // Not when the text could run commands by itself, for example because it
    // has line breaks and the program did not ask for marked pastes.
    [[nodiscard]] bool isSafeToPaste(const QString& text) const;
    void type(const TypedInput& input); // Any of the above.
    // Moves the cursor of the shell there, by as many arrow keys as the user
    // would need. Without the shell's integration only within the cursor's row.
    // Returns false when there is nothing to do.
    bool moveCursorTo(QPointF position, int shift = 0);
    void sendFocus(bool focused);
    // Returns false when the program does not want this event; the view then
    // selects or scrolls instead.
    bool sendMouse(const MouseInput& input);
    [[nodiscard]] bool wantsMouse() const;

    void resize(const Size& size);
    void setColors(const Colors& colors);
    [[nodiscard]] const Colors& colors() const;
    // Whether new output brings the viewport back from history to the bottom.
    void setScrollOnOutput(bool enabled);
    // Characters that end a word when selecting with the pointer; blanks always do.
    void setWordSeparators(QStringView separators);
    // Changes the history limit immediately; lowering it drops older complete
    // pages right away, and zero lines disables and clears history.
    void setHistoryLimit(qsizetype lines, qsizetype bytes);
    // Of a program that does not choose a cursor itself.
    void setUsualCursor(CursorShape shape, bool blinking);
    // Bold text in one of the first eight colours of the palette has the bright
    // one instead, as xterm shows it.
    void setBoldIsBright(bool bright);
    // Wherever the text is shown, also in the history, but not in programs that
    // fill the screen. Later rules win.
    void setHighlights(const QList<HighlightRule>& rules);
    // Forgets screen, history and modes, as after a new start.
    void reset();
    // Forgets the history and all of the screen but the row of the cursor,
    // which goes to the top. Nothing while a program has the other screen, as
    // it knows what it has drawn where.
    void clear();
    // After a program that may have been cut off: ends the modes it has left
    // on, shows the usual screen, and puts the cursor where more can be written
    // without covering any text.
    void leaveProgram();

    // Rows up are negative.
    void scroll(int rows);
    void scrollToRow(qint64 firstRow);
    void scrollToBottom();
    // To the n-th prompt from the top of what is shown, up when negative. Needs
    // the shell's integration (OSC 133), as does selectOutput().
    void scrollToPrompt(int count);
    // The newest ones that are still in history and screen, the oldest first.
    // None while a full-screen program runs.
    [[nodiscard]] QList<Command> commands() const;

    // Selecting with a pointer, at pixels from the corner of the first cell.
    // `shift`: by how many pixels the view has moved all rows up, so that a part
    // of the row below shows, which must be there then.
    // Presses that follow each other within the interval select words, then
    // lines. A drag past the top or bottom wants to scroll on: while
    // selectionScroll() is not zero, call scrollSelection() from a timer.
    void pressSelection(QPointF position, qint64 timeNs, qint64 repeatIntervalNs, int shift = 0);
    void dragSelection(QPointF position, bool rectangle = false, int shift = 0);
    void releaseSelection();
    [[nodiscard]] int selectionScroll() const; // -1 up, 1 down.
    void scrollSelection(QPointF position, bool rectangle = false, int shift = 0);
    void selectAll();
    // Keeps a selection that `position` lies in, and returns false then or when
    // there is no word.
    bool selectWordAt(QPointF position, int shift = 0);
    // Of the last command. Returns false when there is none.
    bool selectOutput();
    void clearSelection();
    [[nodiscard]] bool hasSelection() const;
    [[nodiscard]] QString selectedText() const;
    // The same with its looks, as HTML for other programs. `style` is CSS for
    // all of it, such as the font.
    [[nodiscard]] QString selectedHtml(const QString& style, const ShownColorsOf& shown) const;
    [[nodiscard]] QString allText() const; // History and screen.
    // The last rows that hold something, with their looks: a terminal that gets
    // this written shows them again.
    [[nodiscard]] QByteArray styledText(qint64 rows) const;

    // What is there, for others than the view. Rows count from the top of the
    // screen, and history has negative ones.
    [[nodiscard]] Size size() const;
    [[nodiscard]] BufferSize bufferSize() const;
    [[nodiscard]] bool rowWraps(qint64 row) const;
    // Without its looks.
    [[nodiscard]] Cursor cursor() const;
    // Without the blanks at the ends of rows, and without rows and columns that
    // are not there.
    [[nodiscard]] QStringList rowTexts(qint64 first, qint64 last, int column = 0,
                                       int columns = std::numeric_limits<int>::max()) const;
    // The same rows as they would be copied: lines that only wrap at the edge are one.
    [[nodiscard]] QString textOfRows(qint64 first, qint64 last) const;
    [[nodiscard]] std::optional<CellContent> cell(qint64 row, int column) const;
    // The oldest first, from a row on.
    [[nodiscard]] QList<FoundText> find(const SearchPattern& pattern, qint64 firstRow, qsizetype most) const;
    // Where the output of a command is now, in rows like above. Nothing once
    // some of it is gone, or while a program has the other screen.
    [[nodiscard]] std::optional<CommandMark::LineRange> rowsNow(const CommandMark::LineRange& output) const;
    // The number that rowsNow() knows a row of the usual screen by.
    [[nodiscard]] qint64 numberOfRow(qint64 row);
    // What the command that runs has written until now, like CommandMark::output.
    [[nodiscard]] std::optional<CommandMark::LineRange> outputSoFar();

    // For waiting until the program writes something: looks for the first line
    // with a match in what it has written since the last input, up to the
    // cursor. What comes up to the end of that line then counts as read, so it
    // gives a match for each pattern that the line has. Without one, the next
    // call goes on from there unless it is to look at all of it again.
    [[nodiscard]] QList<UnreadMatch> readTo(const QList<QRegularExpression>& patterns, bool again);

    // Looks through history and screen; frames then mark what was found. An
    // empty text ends that, and so does one that is no regular expression.
    void search(const SearchPattern& pattern);
    // Looks through some more. False once all is seen, until there is output.
    bool searchOn();
    // Goes to the next match, the newest first, and round at the end. Shows it.
    bool selectMatch(bool newer = false);
    [[nodiscard]] SearchProgress searchProgress() const;
    // Where something was found until now, from the top of the history.
    [[nodiscard]] QList<qint64> matchRows(qint64 apart = 1) const;

    // Marking gives the user a place of their own in history and screen, which
    // frames show as the cursor, to go through the text and select it with keys.
    // What is shown stays while the program writes on. Pointer and search move
    // the place too. Ending it shows the newest output.
    void startMarking();
    void stopMarking();
    // What is selected from the place on; nothing at all when not marking.
    // Becomes None by itself when the program or a limit removes that text.
    [[nodiscard]] std::optional<MarkSelection> marking() const;
    // These only while marking.
    void moveMark(MarkMotion motion, int count = 1);
    // To the count-th one. False when there is none. Again, it passes the one
    // that it already stands next to.
    bool moveMark(const MarkCharacter& wanted, int count = 1, bool again = false);
    void selectFromMark(MarkSelection selection);
    // These select from the first character to the place. False when there is
    // nothing: the word at the place, and what a motion goes over, in whole
    // lines when it goes by lines. The second shows nothing else.
    bool selectWordAtMark(bool big = false);
    bool selectOver(MarkMotion motion, int count = 1);
    // Goes to the start of the word there. Empty when there is none.
    QString goToWordAtMark();
    void swapMark(); // To the other end of what is selected.
    // While the user still types what to search for: returnMark() goes back to
    // where the first rememberMark() was, until keepMark().
    void rememberMark();
    void returnMark();
    void keepMark();

    // The picture to show now. While a program holds its output back to draw
    // a complete screen, this stays at the last finished one, for a second at
    // most.
    [[nodiscard]] Frame frame();
    // Whether frame() is such a held picture. The program may never finish the
    // next one, so ask again later even when no more output arrives.
    [[nodiscard]] bool holdsFrame() const;

    [[nodiscard]] QString title() const;
    [[nodiscard]] QString workingDirectory() const;
    [[nodiscard]] bool alternateScreen() const;
    // True when ANSI SRM (mode 12) is reset so the terminal echoes locally.
    [[nodiscard]] bool localEcho() const;
    // None while a command runs, on the other screen, while selecting and
    // while marking. Without the shell's integration, `manual` takes the text
    // left of the cursor on its row.
    [[nodiscard]] std::optional<CommandLine> commandLine(bool manual = false) const;
    // Input text to the right of the cursor on the active command line (trailing blanks stripped).
    [[nodiscard]] QString commandLineAfterCursor(bool manual = false) const;
    // Cursor's row text left of the cursor without consulting OSC 133; none on alternate screen,
    // while selecting, or while marking.
    [[nodiscard]] std::optional<CommandLine> cursorRowLine() const;
    // Cursor's row text right of the cursor (trailing blanks stripped) without consulting OSC 133.
    [[nodiscard]] QString cursorRowAfterCursor() const;
    // Prompt text before the current command input, or before the cursor on a non-integrated row.
    [[nodiscard]] QString promptText(bool manual = false) const;
    void clearCommandLine();
    // Address of the link in a cell of the shown frame; empty without one.
    [[nodiscard]] QString hyperlinkAt(int column, int row) const;
    [[nodiscard]] qsizetype memoryBytes() const;
    // Does a small part of what makes the history take less memory, and says
    // whether there is more to do. For when nothing else happens: afterwards,
    // reading the history takes longer once.
    bool compressHistory();
    // Another number when there is something new to compress.
    [[nodiscard]] quint64 historyActivity() const;

private:
    class Private;
    std::unique_ptr<Private> d;
};

// How many cells a character covers: 0 when it joins the one before.
[[nodiscard]] int columnsOf(char32_t character);

} // namespace terminal_core
