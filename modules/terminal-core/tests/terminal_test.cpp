#include <terminal_core/terminal.hpp>

#include <terminal_core/shared_terminal.hpp>

#include <QThreadPool>
#include <QtTest>
#include <limits>

using namespace terminal_core;
using namespace Qt::StringLiterals;

namespace {

Options screen(int columns, int rows)
{
    Options options;
    options.size = {columns, rows, 10, 20};
    return options;
}

QString rowText(const Frame& frame, int row)
{
    QString text;
    const Row& content = *frame.rows.at(row);
    for (int column = 0; column < content.cells.size(); ++column) {
        const Cell& cell = content.cells.at(column);
        if (cell.columns == 0)
            continue;
        if (content.clusters.contains(column))
            text += content.clusters.value(column);
        else
            text += cell.character ? QString::fromUcs4(&cell.character, 1) : u" "_s;
    }
    while (text.endsWith(u' '))
        text.chop(1);
    return text;
}

QStringList screenText(Terminal& terminal)
{
    const Frame frame = terminal.frame();
    QStringList lines;
    for (int row = 0; row < frame.rows.size(); ++row)
        lines.append(rowText(frame, row));
    return lines;
}

Options withImages(int columns, int rows)
{
    Options options = screen(columns, rows);
    options.imageBytes = 1024 * 1024;
    return options;
}

// A command of kitty's graphics protocol.
QByteArray graphics(QByteArrayView control, QByteArrayView data = {})
{
    return "\x1b_G" + control + ";" + data.toByteArray().toBase64() + "\x1b\\";
}

// An image file of one color, as decodeSample() reads it: "IMG", width,
// height and the color.
QByteArray sampleFile(int width, int height, QByteArrayView color = "\x10\x20\x30\xff")
{
    return "IMG"_ba + char(width) + char(height) + color;
}

std::optional<Image> decodeSample(QByteArrayView file, const std::function<QSize(QSize)>& sizeFor)
{
    if (file.size() != 9 || !file.startsWith("IMG"))
        return std::nullopt;
    const QSize size = sizeFor({file.at(3), file.at(4)});
    if (size.isEmpty())
        return std::nullopt;
    return Image{size, true, file.last(4).toByteArray().repeated(size.width() * size.height())};
}

KeyInput press(Qt::Key key, Qt::KeyboardModifiers modifiers = {}, const QString& text = {}, quint32 scanCode = 0,
               quint32 virtualKey = 0)
{
    return {KeyInput::Action::Press, key, modifiers, text, scanCode, virtualKey};
}

// Row and column of the cursor; nothing while it is not shown.
std::optional<std::pair<int, int>> cursorOf(Terminal& terminal)
{
    const Cursor cursor = terminal.frame().cursor;
    return cursor.visible ? std::optional(std::pair(cursor.row, cursor.column)) : std::nullopt;
}

} // namespace

namespace terminal_core {

char* toString(const CommandLine& line)
{
    return QTest::toString(u"CommandLine(%1, start=(%2,%3), integrated=%4)"_s
                               .arg(line.text)
                               .arg(line.start.x())
                               .arg(line.start.y())
                               .arg(line.integrated));
}

} // namespace terminal_core

class TerminalTest : public QObject {
    Q_OBJECT

private slots:
    void showsOutput_data();
    void showsOutput();
    void reportsColoursAndAttributes();
    void appliesPaletteToPrintedText();
    void joinsCombiningCharactersAndWideCells();
    void keepsUnchangedRowObjects();
    void reportsCursor();
    void dropsHistoryAtItsLimit();
    void changesHistoryLimitAtRuntime();
    void scrollsThroughHistory();
    void rewrapsLinesOnResize();
    void showsImages();
    void showsSixelAndItermImages_data();
    void showsSixelAndItermImages();
    void placesCursorAfterImages_data();
    void placesCursorAfterImages();
    void sizesItermImages_data();
    void sizesItermImages();
    void refusesImagesOverLimit_data();
    void refusesImagesOverLimit();
    void dropsCancelledImages_data();
    void dropsCancelledImages();
    void movesImagesWithTheText();
    void playsAnimatedImages();
    void takesOnlyImagesThatAreSent();
    void reportsEvents();
    void givesOutFinishedLines_data();
    void givesOutFinishedLines();
    void givesTextWithItsLooks();
    void findsPromptsAndOutput();
    void tellsWhereCommandsAre_data();
    void tellsWhereCommandsAre();
    void commandsKeepTheirPlace();
    void findsText();
    void findsPatterns_data();
    void findsPatterns();
    void findsFromRowAndStopsAtLimit();
    void keepsSearching();
    void marksWhatWasFound();
    void highlightsWhatMatches();
    void showsTheUsualCursor();
    void showsBoldTextBright();
    void asksBeforeReplacingClipboard();
    void answersQueries();
    void encodesKeys_data();
    void encodesKeys();
    void recordsKeysForWindowsConsoles();
    void typesTheSameInATerminalThatWantsOtherBytes();
    void sendsPastes();
    void sendsMouseOnlyWhenWanted();
    void turnsWheelIntoArrowsOnAlternateScreen();
    void sendsFocusOnlyWhenWanted();
    void holdsUnfinishedScreens();
    void findsHyperlinks();
    void tellsWhichRowsWrap();
    void tellsWhichRowsBlink();
    void selectsWithPointer();
    void givesTheSelectionWithItsLooks();
    void movesMark_data();
    void movesMark();
    void selectsFromMark_data();
    void selectsFromMark();
    void movesMarkToCharacters_data();
    void movesMarkToCharacters();
    void selectsWordAtMark();
    void selectsOverMotions_data();
    void selectsOverMotions();
    void scrollsWithMark();
    void markStaysOnItsText();
    void markGoesOnInANarrowerTerminal();
    void markKeepsToWhatWasWritten();
    void keepsWhatIsShownAfterAProgram();
    void copiesNothingInPlaceOfWhatWasCleared();
    void markLosesWhatIsGone_data();
    void markLosesWhatIsGone();
    void searchesFromMark();
    void pointerMovesMark();
    void scrollsWhileSelecting();
    void identifiesCommandLine_data();
    void identifiesCommandLine();
    void identifiesManualCommandLine_data();
    void identifiesManualCommandLine();
    void readsCommandLineAfterCursorAndPromptText();
    void commandLineFollowsResize_data();
    void commandLineFollowsResize();
    void hidesCommandLineWhileMarkingSelectingOrReset();
    void reportsLocalEchoMode();
    void readsCursorRowDuringRunningCommandAndHidesInModalStates();
    void capturesExecutedCommandLine_data();
    void capturesExecutedCommandLine();
    void tellsWhereACommandWrote_data();
    void tellsWhereACommandWrote();
    void readsRowsThatKeepTheirNumber();
    void readsOutputWhileTheCommandRuns();
    void tracksCommandOutputAcrossScrollingAndEviction();
    void clearsAllButTheRowOfTheCursor();
    void readsUpToAMatch();
    void sharesTerminalBetweenThreads();
    void keepsQuietHistorySmall();
    void handlesRowBelowViewport();
    void separatesWordsByChosenCharacters();
    void movesCursorToClickedCommandCell_data();
    void movesCursorToClickedCommandCell();
    void tellsCtrlAltFromAltGr();
    void scrollsToBottomOnOutputWhenAsked();
};

// What was written again must look the same, also at another width.
void TerminalTest::givesTextWithItsLooks()
{
    Terminal terminal(screen(20, 4));
    terminal.write("gone\r\n");
    terminal.write("\x1b[1;31mred\x1b[0m \x1b[38;5;200mpink\x1b[48;2;1;2;3m!\x1b[m\r\n\r\n");
    terminal.write("\xe4\xbd\xa0\xe5\xa5\xbd e\xcc\x81 and a line that wraps\r\n");
    terminal.write("\x1b]8;;https://example.com\x1b\\link\x1b]8;;\x1b\\\r\n\r\n");
    const QByteArray text = terminal.styledText(5);
    Terminal again(screen(40, 6));
    again.write(text);
    QCOMPARE(screenText(again), QStringList({u"red pink!"_s, {}, u"\u4f60\u597d e\u0301 and a line that wraps"_s, u"link"_s, {}, {}}));
    Terminal original(screen(40, 6));
    original.write("\x1b[1;31mred\x1b[0m \x1b[38;5;200mpink\x1b[48;2;1;2;3m!");
    const Row before = *original.frame().rows.first();
    const Row after = *again.frame().rows.first();
    for (int column = 0; column < 9; ++column) {
        QCOMPARE(after.cells.at(column).foreground, before.cells.at(column).foreground);
        QCOMPARE(after.cells.at(column).background, before.cells.at(column).background);
    }
    QCOMPARE(again.hyperlinkAt(0, 3), u"https://example.com"_s);
    QCOMPARE(Terminal(screen(20, 4)).styledText(5), QByteArray());
}

void TerminalTest::showsOutput_data()
{
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<QStringList>("expected");
    QTest::newRow("text") << "one\r\ntwo"_ba << QStringList{u"one"_s, u"two"_s, {}, {}};
    QTest::newRow("wraps") << "0123456789ab"_ba << QStringList{u"0123456789"_s, u"ab"_s, {}, {}};
    QTest::newRow("cursor-movement") << "\x1b[3;4Hx\x1b[1;1Hy\x1b[2Bz"_ba << QStringList{u"y"_s, {}, u" z x"_s, {}};
    QTest::newRow("erases") << "abcdef\x1b[3D\x1b[K\r\nxx\x1b[1K"_ba << QStringList{u"abc"_s, {}, {}, {}};
    QTest::newRow("scrolls-region") << "a\r\nb\r\nc\r\nd\x1b[2;3r\x1b[3;1H\ne"_ba
                                    << QStringList{u"a"_s, u"c"_s, u"e"_s, u"d"_s};
    QTest::newRow("alternate-screen") << "shell\x1b[?1049h\x1b[Heditor"_ba << QStringList{u"editor"_s, {}, {}, {}};
    QTest::newRow("leaves-alternate-screen")
        << "shell\x1b[?1049h\x1b[Heditor\x1b[?1049l"_ba << QStringList{u"shell"_s, {}, {}, {}};
    QTest::newRow("invalid-utf-8") << "a\xff\x62"_ba << QStringList{u"a\ufffdb"_s, {}, {}, {}};
}

void TerminalTest::showsOutput()
{
    QFETCH(QByteArray, output);
    QFETCH(QStringList, expected);
    Terminal whole(screen(10, 4));
    whole.write(output);
    QCOMPARE(screenText(whole), expected);

    // Networks and pipes cut the stream anywhere.
    Terminal bytewise(screen(10, 4));
    for (const char byte : output)
        bytewise.write({&byte, 1});
    QCOMPARE(screenText(bytewise), expected);
}

void TerminalTest::reportsColoursAndAttributes()
{
    Terminal terminal(screen(10, 2));
    terminal.write("n\x1b[1;3;31;48;2;1;2;3mb\x1b[0;4:3;58;5;4;7;9mu\x1b[0m\x1b[44m\x1b[K");
    const Frame frame = terminal.frame();
    const Colors colors;
    QCOMPARE(frame.foreground, colors.foreground);
    QCOMPARE(frame.background, colors.background);

    const QList<Cell>& cells = frame.rows.at(0)->cells;
    QCOMPARE(cells.at(0), (Cell{.character = U'n'}));
    QCOMPARE(cells.at(1), (Cell{.character = U'b', .foreground = colors.palette[1], .background = 0xff010203,
                                .attributes = Cell::Bold | Cell::Italic}));
    QCOMPARE(cells.at(2), (Cell{.character = U'u', .underlineColor = colors.palette[4],
                                .attributes = Cell::Inverse | Cell::StrikeOut, .underline = Underline::Curly}));
    // Erasing with a background leaves cells without text but with a colour.
    QCOMPARE(cells.at(9), (Cell{.background = colors.palette[4]}));
}

void TerminalTest::appliesPaletteToPrintedText()
{
    Terminal terminal(screen(10, 2));
    terminal.write("\x1b[31mred");
    (void)terminal.frame();
    Colors colors;
    colors.palette[1] = 0xffabcdef;
    colors.background = 0xffffffff;
    terminal.setColors(colors);
    const Frame frame = terminal.frame();
    QCOMPARE(frame.rows.at(0)->cells.at(0).foreground, 0xffabcdef);
    QCOMPARE(frame.background, 0xffffffff);
}

void TerminalTest::joinsCombiningCharactersAndWideCells()
{
    Terminal terminal(screen(10, 2));
    terminal.write("e\u0301\u4e2d\U0001f600x"_ba);
    const Frame frame = terminal.frame();
    const Row& row = *frame.rows.at(0);
    QCOMPARE(row.clusters.value(0), u"e\u0301"_s);
    QCOMPARE(row.cells.at(1).character, U'\u4e2d');
    QCOMPARE(row.cells.at(1).columns, 2);
    QCOMPARE(row.cells.at(2).columns, 0);
    QCOMPARE(row.cells.at(3).character, U'\U0001f600');
    QCOMPARE(row.cells.at(5).character, U'x');
}

void TerminalTest::keepsUnchangedRowObjects()
{
    Terminal terminal(screen(10, 3));
    terminal.write("a\r\nb\r\nc");
    const Frame first = terminal.frame();
    terminal.write("!");
    const Frame second = terminal.frame();
    QCOMPARE(second.rows.at(0), first.rows.at(0));
    QCOMPARE(second.rows.at(1), first.rows.at(1));
    QVERIFY(second.rows.at(2) != first.rows.at(2));

    terminal.write("\r\nd");
    const Frame scrolled = terminal.frame();
    QCOMPARE(scrolled.rows.at(0), second.rows.at(1));
    QCOMPARE(scrolled.rows.at(1), second.rows.at(2));
    QCOMPARE(rowText(scrolled, 2), u"d"_s);
    QCOMPARE(rowText(first, 0), u"a"_s);
}

void TerminalTest::reportsCursor()
{
    Terminal terminal(screen(10, 3));
    terminal.write("ab\r\n\u4e2d\x1b[2;2H\x1b[5 q");
    Cursor cursor = terminal.frame().cursor;
    QCOMPARE(cursor, (Cursor{.column = 0, .row = 1, .shape = CursorShape::Bar, .visible = true, .blinking = true,
                             .wide = true}));
    terminal.write("\x1b[?25l");
    QVERIFY(!terminal.frame().cursor.visible);
}

void TerminalTest::dropsHistoryAtItsLimit()
{
    Options options = screen(80, 24);
    options.historyLines = 1000;
    Terminal terminal(options);
    const QByteArray lines = QByteArray(60, 'x').append("\r\n").repeated(1000);
    for (int i = 0; i < 5; ++i)
        terminal.write(lines);
    const qint64 rows = terminal.frame().totalRows;
    const qsizetype memory = terminal.memoryBytes();
    QVERIFY2(rows > 500 && rows < 1500, qPrintable(QString::number(rows)));
    for (int i = 0; i < 20; ++i)
        terminal.write(lines);
    QVERIFY(terminal.frame().totalRows < 1500);
    QVERIFY(terminal.memoryBytes() <= memory * 2);

    options.historyLines = 0;
    Terminal none(options);
    none.write(lines);
    QCOMPARE(none.frame().totalRows, 24);
}

void TerminalTest::changesHistoryLimitAtRuntime()
{
    Options options = screen(80, 24);
    options.historyLines = 10'000;
    options.historyBytes = 64 * 1024 * 1024;
    Terminal terminal(options);
    const QByteArray batch = QByteArray(60, 'x').append("\r\n").repeated(1000);
    for (int i = 0; i < 6; ++i)
        terminal.write(batch);
    const qint64 before = terminal.bufferSize().historyRows;
    QVERIFY2(before >= 5000, qPrintable(QString::number(before)));

    // Lowering the limit prunes older complete pages immediately.
    terminal.setHistoryLimit(1000, 64 * 1024 * 1024);
    const qint64 lowered = terminal.bufferSize().historyRows;
    QVERIFY2(lowered < before && lowered < 2000, qPrintable(QString::number(lowered)));

    // Zero lines disables scrollback and erases existing history right away.
    terminal.setHistoryLimit(0, 0);
    QCOMPARE(terminal.bufferSize().historyRows, 0);
    terminal.write(batch);
    QCOMPARE(terminal.bufferSize().historyRows, 0);

    // Raising the limit again allows history to grow up to the new cap.
    terminal.setHistoryLimit(4000, 64 * 1024 * 1024);
    for (int i = 0; i < 6; ++i)
        terminal.write(batch);
    const qint64 raised = terminal.bufferSize().historyRows;
    QVERIFY2(raised >= 3000 && raised <= 5500, qPrintable(QString::number(raised)));

    // Calling setHistoryLimit with unchanged limits is a no-op and preserves active search state.
    terminal.write("needle-one\r\n");
    for (int i = 0; i < 40; ++i)
        terminal.write("filler\r\n");
    terminal.write("needle-two\r\n");
    terminal.search({u"needle"_s});
    while (terminal.searchOn()) {}
    QCOMPARE(terminal.searchProgress(), (SearchProgress{2, -1, true}));
    QVERIFY(terminal.selectMatch());
    const SearchProgress beforeNoop = terminal.searchProgress();
    terminal.setHistoryLimit(4000, 64 * 1024 * 1024);
    QCOMPARE(terminal.searchProgress(), beforeNoop);
}

void TerminalTest::scrollsThroughHistory()
{
    Terminal terminal(screen(10, 2));
    terminal.write("1\r\n2\r\n3\r\n4\r\n5");
    QCOMPARE(screenText(terminal), (QStringList{u"4"_s, u"5"_s}));
    QCOMPARE(terminal.frame().firstRow, 3);
    terminal.scroll(-2);
    QCOMPARE(screenText(terminal), (QStringList{u"2"_s, u"3"_s}));
    QVERIFY(!terminal.frame().cursor.visible);
    // New output does not move what the user is reading.
    terminal.write("\r\n6");
    QCOMPARE(screenText(terminal), (QStringList{u"2"_s, u"3"_s}));
    QCOMPARE(terminal.frame().totalRows, 6);
    terminal.scrollToRow(0);
    QCOMPARE(screenText(terminal), (QStringList{u"1"_s, u"2"_s}));
    terminal.scrollToBottom();
    QCOMPARE(screenText(terminal), (QStringList{u"5"_s, u"6"_s}));
}

void TerminalTest::rewrapsLinesOnResize()
{
    Terminal terminal(screen(10, 3));
    terminal.write("0123456789ab");
    terminal.resize({6, 3, 10, 20});
    QCOMPARE(screenText(terminal), (QStringList{u"012345"_s, u"6789ab"_s, {}}));
    terminal.resize({12, 3, 10, 20});
    QCOMPARE(screenText(terminal), (QStringList{u"0123456789ab"_s, {}, {}}));
}

void TerminalTest::showsImages()
{
    Terminal terminal(withImages(20, 5));
    // Two pixels, twice as wide as they are high, over four cells; then one
    // with alpha, under the text.
    terminal.write("\x1b[2;3H" + graphics("a=T,i=1,f=24,s=2,v=1,c=4,r=1,X=5", "rgbRGB"));
    terminal.write("\x1b[1;1H" + graphics("a=T,i=2,f=32,s=1,v=1,z=-1", "rgba"));
    const Frame frame = terminal.frame();
    QCOMPARE(frame.images.size(), 2);
    const PlacedImage& below = frame.images.at(0);
    QCOMPARE(below.layer, ImageLayer::BelowText);
    QVERIFY(below.image->alpha);
    QCOMPARE(below.image->pixels, "rgba"_ba);
    QCOMPARE(below.target, QRectF(0, 0, 1, 1));
    const PlacedImage& above = frame.images.at(1);
    QCOMPARE(above.layer, ImageLayer::AboveText);
    QCOMPARE(above.image->size, QSize(2, 1));
    QCOMPARE(above.image->pixels, "rgbRGB"_ba);
    QCOMPARE(above.source, QRect(0, 0, 2, 1));
    QCOMPARE(above.target.topLeft(), QPointF(25, 20));
    terminal.resize({20, 5, 12, 24}); // Another font.
    QCOMPARE(terminal.frame().images.at(1).target.top(), 24.);
    terminal.resize({20, 5, 10, 20});

    terminal.write(graphics("a=d,d=I,i=1"));
    QCOMPARE(terminal.frame().images.size(), 1);
    QCOMPARE(frame.images.at(1).image->pixels, "rgbRGB"_ba); // An earlier frame keeps its own.
}

void TerminalTest::showsSixelAndItermImages_data()
{
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<QSize>("size");
    QTest::addColumn<QByteArray>("pixels");
    QTest::addColumn<QStringList>("text");

    const QByteArray red("\xff\x00\x00\xff", 4);
    const QByteArray green("\x00\xff\x00\xff", 4);
    const QByteArray blue("\x00\x00\xff\xff", 4);
    const QByteArray paper("\x0c\x0c\x0c\xff", 4);
    const QByteArray clear("\x00\x00\x00\x00", 4);

    QTest::newRow("sixel with opaque background")
        << "hi\r\n\x1bP0;0;0q\"1;1;2;2#1;2;100;0;0@\x1b\\ok"_ba
        << QSize(2, 2) << (red + paper + paper + paper)
        << QStringList{u"hi"_s, u"ok"_s, {}, {}};
    QTest::newRow("sixel with transparent background")
        << "hi\r\n\x1bP0;1;0q\"1;1;2;2#1;2;100;0;0@\x1b\\ok"_ba
        << QSize(2, 2) << (red + clear + clear + clear)
        << QStringList{u"hi"_s, u"ok"_s, {}, {}};
    QTest::newRow("sixel across bands")
        << "\x1bPq#1;2;0;100;0!3~-#2;2;0;0;100!2@\x1b\\"_ba
        << QSize(3, 7) << (green.repeated(18) + blue + blue + paper)
        << QStringList{{}, {}, {}, {}};

    const QByteArray translucent("\x11\x22\x33\x40", 4);
    QTest::newRow("iterm inline image with alpha")
        << ("hi\r\n\x1b]1337;File=inline=1:" + sampleFile(2, 2, translucent).toBase64() + "\x07ok")
        << QSize(2, 2) << translucent.repeated(4)
        << QStringList{u"hi"_s, u" ok"_s, {}, {}};

    const QByteArray solid("\x44\x55\x66\xff", 4);
    const QByteArray b64 = sampleFile(2, 2, solid).toBase64();
    QTest::newRow("iterm multipart image")
        << ("hi\r\n\x1b]1337;MultipartFile=inline=1;size=21\x07\x1b]1337;FilePart=" + b64.first(8)
            + "\x07\x1b]1337;FilePart=" + b64.sliced(8) + "\x1b\\\x1b]1337;FileEnd\x1b\\ok")
        << QSize(2, 2) << solid.repeated(4)
        << QStringList{u"hi"_s, u" ok"_s, {}, {}};
}

void TerminalTest::showsSixelAndItermImages()
{
    QFETCH(QByteArray, output);
    QFETCH(QSize, size);
    QFETCH(QByteArray, pixels);
    QFETCH(QStringList, text);
    const auto restore = qScopeGuard([] { setImageDecoder(nullptr); });
    setImageDecoder(decodeSample);

    const auto verify = [&](Terminal& terminal) {
        const Frame frame = terminal.frame();
        QCOMPARE(screenText(terminal), text);
        QCOMPARE(frame.images.size(), 1);
        QCOMPARE(frame.images.first().image->size, size);
        QCOMPARE(frame.images.first().image->pixels, pixels);
    };

    Terminal whole(withImages(10, 4));
    QByteArray logged;
    whole.setListener({[&](QByteArrayView bytes) { logged.append(bytes); }, {}});
    whole.write(output);
    verify(whole);
    QCOMPARE(logged, output);

    Terminal bytewise(withImages(10, 4));
    for (const char byte : output)
        bytewise.write({&byte, 1});
    verify(bytewise);
    QCOMPARE(cursorOf(bytewise), cursorOf(whole));
    QCOMPARE(bytewise.frame().images.first().target, whole.frame().images.first().target);

    for (qsizetype cut = 1; cut < output.size(); ++cut) {
        Terminal split(withImages(10, 4));
        split.write(output.first(cut));
        split.write(output.sliced(cut));
        verify(split);
    }
}

void TerminalTest::placesCursorAfterImages_data()
{
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<int>("cursorRow");
    QTest::addColumn<int>("cursorColumn");
    QTest::addColumn<qint64>("firstRow");
    QTest::addColumn<QPointF>("imageOrigin");
    QTest::addColumn<QStringList>("text");

    const QByteArray iterm = sampleFile(4, 4).toBase64();
    QTest::newRow("sixel stays at start column of last band")
        << "\x1b[1;3H\x1bPq\"1;1;15;25#1;2;100;0;0@\x1b\\x"_ba
        << 1 << 3 << qint64(0) << QPointF(20, 0) << QStringList{{}, u"  x"_s, {}};
    QTest::newRow("sixel at bottom row scrolls screen up")
        << "0\r\n1\r\n  \x1bPq\"1;1;15;40#1;2;100;0;0@\x1b\\"_ba
        << 2 << 2 << qint64(1) << QPointF(20, 20) << QStringList{u"1"_s, {}, {}};
    QTest::newRow("sixel mode 8452 moves cursor to right of image")
        << "\x1b[?8452h\x1b[1;3H\x1bPq\"1;1;15;25#1;2;100;0;0@\x1b\\x"_ba
        << 1 << 5 << qint64(0) << QPointF(20, 0) << QStringList{{}, u"    x"_s, {}};
    QTest::newRow("sixel display mode draws at origin without scrolling")
        << "0\r\n1\r\n  \x1b[?80h\x1bPq\"1;1;15;45#1;2;100;0;0@\x1b\\x"_ba
        << 2 << 3 << qint64(0) << QPointF(0, 0) << QStringList{u"0"_s, u"1"_s, u"  x"_s};
    QTest::newRow("iterm at bottom row scrolls and moves right")
        << ("0\r\n1\r\n  \x1b]1337;File=inline=1;width=2;height=2;preserveAspectRatio=0:" + iterm + "\x07x")
        << 2 << 5 << qint64(1) << QPointF(20, 20) << QStringList{u"1"_s, {}, u"    x"_s};
    QTest::newRow("iterm doNotMoveCursor leaves cursor in place")
        << ("\x1b[2;4H\x1b]1337;File=inline=1;width=2;height=2;doNotMoveCursor=1:" + iterm + "\x07x")
        << 1 << 4 << qint64(0) << QPointF(30, 20) << QStringList{{}, u"   x"_s, {}};
    QTest::newRow("unfinished kitty stream does not swallow sixel")
        << "\x1b_Ga=T,f=32,s=1,v=1,m=1;AAAA\x1b\\\x1bPq\"1;1;10;20#1;2;100;0;0@\x1b\\"_ba
        << 0 << 0 << qint64(0) << QPointF(0, 0) << QStringList{{}, {}, {}};
}

void TerminalTest::placesCursorAfterImages()
{
    QFETCH(QByteArray, output);
    QFETCH(int, cursorRow);
    QFETCH(int, cursorColumn);
    QFETCH(qint64, firstRow);
    QFETCH(QPointF, imageOrigin);
    QFETCH(QStringList, text);
    const auto restore = qScopeGuard([] { setImageDecoder(nullptr); });
    setImageDecoder(decodeSample);

    Terminal terminal(withImages(10, 3));
    terminal.write(output);
    const Frame frame = terminal.frame();
    QCOMPARE(cursorOf(terminal), std::pair(cursorRow, cursorColumn));
    QCOMPARE(frame.firstRow, firstRow);
    QCOMPARE(frame.images.size(), 1);
    QCOMPARE(frame.images.first().target.topLeft(), imageOrigin);
    QCOMPARE(screenText(terminal), text);
}

void TerminalTest::sizesItermImages_data()
{
    QTest::addColumn<QByteArray>("arguments");
    QTest::addColumn<QSizeF>("expected");

    // 10x4 cells of 10x20 pixels (100x80 viewport), source image 4x2 (2:1).
    QTest::newRow("auto") << "inline=1"_ba << QSizeF(4, 2);
    QTest::newRow("width in cells") << "inline=1;width=4"_ba << QSizeF(40, 20);
    QTest::newRow("height in cells") << "inline=1;height=2"_ba << QSizeF(80, 40);
    QTest::newRow("pixels stretched") << "inline=1;width=30px;height=20px;preserveAspectRatio=0"_ba << QSizeF(30, 20);
    QTest::newRow("pixels preserving aspect ratio") << "inline=1;width=30px;height=30px"_ba << QSizeF(30, 15);
    QTest::newRow("percent stretched") << "inline=1;width=50%;height=50%;preserveAspectRatio=0"_ba << QSizeF(50, 40);
    QTest::newRow("percent preserving aspect ratio") << "inline=1;width=50%;height=50%"_ba << QSizeF(50, 25);
    QTest::newRow("missing inline=1 ignored") << "width=4;height=2"_ba << QSizeF();
    QTest::newRow("inline=0 ignored") << "inline=0;width=4;height=2"_ba << QSizeF();
}

void TerminalTest::sizesItermImages()
{
    QFETCH(QByteArray, arguments);
    QFETCH(QSizeF, expected);
    const auto restore = qScopeGuard([] { setImageDecoder(nullptr); });
    setImageDecoder(decodeSample);

    Terminal terminal(withImages(10, 4));
    terminal.write("\x1b]1337;File=" + arguments + ":" + sampleFile(4, 2).toBase64() + "\x07");
    const Frame frame = terminal.frame();
    if (expected.isEmpty()) {
        QVERIFY(frame.images.isEmpty());
        QCOMPARE(cursorOf(terminal), std::pair(0, 0));
    } else {
        QCOMPARE(frame.images.size(), 1);
        QCOMPARE(frame.images.first().target.size(), expected);
    }
}

void TerminalTest::refusesImagesOverLimit_data()
{
    QTest::addColumn<qsizetype>("limitBytes");
    QTest::addColumn<QByteArray>("output");

    QTest::newRow("images disabled ignores sixel")
        << qsizetype(0) << "\x1bPq\"1;1;2;2#1;2;100;0;0@\x1b\\ok"_ba;
    QTest::newRow("images disabled ignores iterm")
        << qsizetype(0) << ("\x1b]1337;File=inline=1:" + sampleFile(2, 2).toBase64() + "\x07ok");
    QTest::newRow("sixel raster attributes over limit")
        << qsizetype(256) << "\x1bPq\"1;1;10;10#1;2;100;0;0@\x1b\\ok"_ba;
    QTest::newRow("sixel streamed bands over limit")
        << qsizetype(256) << "\x1bPq#1;2;100;0;0!12~-!12~\x1b\\ok"_ba;
    QTest::newRow("iterm file over limit")
        << qsizetype(256) << ("\x1b]1337;File=inline=1:" + sampleFile(10, 10).toBase64() + "\x07ok");
    QTest::newRow("iterm multipart over limit")
        << qsizetype(64)
        << ("\x1b]1337;MultipartFile=inline=1\x07"
            + ("\x1b]1337;FilePart=" + QByteArray(1024, 'A') + "\x07").repeated(70)
            + "\x1b]1337;FileEnd\x07ok");
}

void TerminalTest::refusesImagesOverLimit()
{
    QFETCH(qsizetype, limitBytes);
    QFETCH(QByteArray, output);
    const auto restore = qScopeGuard([] { setImageDecoder(nullptr); });
    setImageDecoder(decodeSample);

    Options options = screen(10, 3);
    options.imageBytes = limitBytes;
    Terminal terminal(options);
    terminal.write(output);
    QVERIFY(terminal.frame().images.isEmpty());
    QCOMPARE(screenText(terminal), (QStringList{u"ok"_s, {}, {}}));
}

void TerminalTest::dropsCancelledImages_data()
{
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<QString>("text");

    const QByteArray part = sampleFile(2, 2).toBase64().first(12);
    QTest::newRow("sixel cancelled by CAN") << "a\x1bPq\"1;1;10;20#1;2;100;0;0~\x18""b"_ba << u"ab"_s;
    QTest::newRow("sixel cancelled by SUB") << "a\x1bPq\"1;1;10;20#1;2;100;0;0~\x1a""b"_ba << u"ab"_s;
    QTest::newRow("sixel interrupted by escape without backslash") << "a\x1bPq#1;2;100;0;0~\x1b[31mb"_ba << u"ab"_s;
    QTest::newRow("iterm cancelled by CAN") << ("a\x1b]1337;File=inline=1:" + part + "\x18""b") << u"ab"_s;
    QTest::newRow("iterm multipart cancelled mid-part")
        << ("a\x1b]1337;MultipartFile=inline=1\x07\x1b]1337;FilePart=" + part + "\x18""b\x1b]1337;FileEnd\x07""c")
        << u"abc"_s;
}

void TerminalTest::dropsCancelledImages()
{
    QFETCH(QByteArray, output);
    QFETCH(QString, text);
    const auto restore = qScopeGuard([] { setImageDecoder(nullptr); });
    setImageDecoder(decodeSample);

    Terminal whole(withImages(10, 3));
    whole.write(output);
    QVERIFY(whole.frame().images.isEmpty());
    QCOMPARE(rowText(whole.frame(), 0), text);

    Terminal bytewise(withImages(10, 3));
    for (const char byte : output)
        bytewise.write({&byte, 1});
    QVERIFY(bytewise.frame().images.isEmpty());
    QCOMPARE(rowText(bytewise.frame(), 0), text);
}

void TerminalTest::movesImagesWithTheText()
{
    Terminal terminal(withImages(20, 3));
    terminal.write(graphics("a=T,i=1,f=24,s=1,v=1,c=2,r=2,C=1", "rgb"));
    const std::shared_ptr<const Image> image = terminal.frame().images.at(0).image;
    terminal.write("\x1b[3;1H\n");
    const Frame scrolled = terminal.frame();
    QCOMPARE(scrolled.images.size(), 1);
    QCOMPARE(scrolled.images.at(0).image, image);
    QCOMPARE(scrolled.images.at(0).target.top(), -20.);
    terminal.write("\n\n");
    QVERIFY(terminal.frame().images.isEmpty());
    terminal.scrollToRow(0);
    QCOMPARE(terminal.frame().images.at(0).target.top(), 0.);

    // Part of an image that belongs to a cell, which is no text to be seen.
    Terminal other(withImages(20, 3));
    other.write(graphics("a=T,U=1,i=1,f=24,s=1,v=1,c=1,r=1", "rgb") + "\x1b[38;5;1m"
                   + u"\U0010eeee\u0305\u0305x"_s.toUtf8());
    const Frame placed = other.frame();
    QCOMPARE(rowText(placed, 0), u" x"_s);
    QCOMPARE(placed.images.size(), 1);
    QCOMPARE(placed.images.at(0).layer, ImageLayer::BelowText);
}

void TerminalTest::playsAnimatedImages()
{
    Terminal terminal(withImages(20, 5));
    terminal.write(graphics("a=T,i=1,f=24,s=1,v=1", "rgb"));
    QCOMPARE(terminal.frame().nextImageMs, -1);
    terminal.write(graphics("a=f,i=1,f=24,s=1,v=1,z=10", "RGB") + graphics("a=a,i=1,r=1,z=10") + graphics("a=a,i=1,s=3,v=1"));
    QVERIFY(terminal.frame().nextImageMs >= 0);
    QTRY_VERIFY(terminal.frame().images.at(0).image->pixels.startsWith("RGB"));
    QTRY_VERIFY(terminal.frame().images.at(0).image->pixels.startsWith("rgb"));
    // A program that draws the next picture keeps this one as it is.
    terminal.write("\x1b[?2026h");
    QCOMPARE(terminal.frame().nextImageMs, -1);
}

void TerminalTest::takesOnlyImagesThatAreSent()
{
    QTemporaryFile file(QDir::tempPath() + u"/tty-graphics-protocol-XXXXXX"_s);
    QVERIFY(file.open());
    file.write("rgb");
    file.flush();
    QByteArray sent;
    Events events;
    events.reported = [&](QByteArrayView bytes) { sent += bytes; };
    Terminal terminal(withImages(20, 5), events);
    terminal.write(graphics("a=q,i=1,f=24,s=1,v=1", "rgb"));
    QVERIFY(sent.contains("OK"));
    // The names of files would be those of this computer, whoever sends them.
    for (const char* medium : {"f", "t"}) {
        sent.clear();
        terminal.write(graphics("a=T,i=2,f=24,s=1,v=1,t="_ba + medium, file.fileName().toUtf8()));
        QVERIFY(!sent.isEmpty() && !sent.contains("OK"));
    }
    QVERIFY(terminal.frame().images.isEmpty());
    QVERIFY(QFile::exists(file.fileName()));
}

void TerminalTest::reportsEvents()
{
    QStringList seen;
    Events events;
    events.titleChanged = [&](const QString& title) { seen.append(u"title "_s + title); };
    events.workingDirectoryChanged = [&](const QString& location) { seen.append(u"directory "_s + location); };
    events.bell = [&] { seen.append(u"bell"_s); };
    events.notification = [&](const QString& title, const QString& body) {
        seen.append(u"notification %1|%2"_s.arg(title, body));
    };
    events.progressChanged = [&](const Progress& progress) {
        seen.append(u"progress %1 %2"_s.arg(int(progress.state)).arg(progress.percent));
    };
    events.programStatus = [&](const ProgramStatus& status) {
        seen.append(u"status %1 %2 %3 %4|%5"_s.arg(int(status.state)).arg(int(status.need)).arg(status.percent).arg(status.id, status.message));
    };
    events.commandMark = [&](const CommandMark& mark) {
        seen.append(u"mark %1 %2"_s.arg(int(mark.kind)).arg(mark.exitCode.value_or(-1)));
    };
    Terminal terminal(screen(20, 3), events);
    terminal.write("\x1b]0;caf\u00e9\x07");
    terminal.write("\x1b]7;file://host/home/u%20x\x1b\\");
    terminal.write("\x1b]9;9;C:\\work\x1b\\");
    terminal.write("\x07\x1b]9;done\x07\x1b]777;notify;build;ok\x07");
    terminal.write("\x1b]9;4;1;40\x07\x1b]9;4;0\x07");
    terminal.write("\x1b]7501;state=blocked:kind=permission:id=a/b:progress=30:msg=QXBwbHk/\x1b\\");
    terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07ls\x1b]133;C\x07\x1b]133;D;3\x07");
    QCOMPARE(seen, (QStringList{u"title caf\u00e9"_s, u"directory file://host/home/u%20x"_s, u"directory C:\\work"_s,
                                u"bell"_s, u"notification |done"_s, u"notification build|ok"_s, u"progress 1 40"_s,
                                u"progress 0 -1"_s, u"status 3 1 30 a/b|Apply?"_s, u"mark 0 -1"_s, u"mark 1 -1"_s, u"mark 2 -1"_s, u"mark 3 3"_s}));
    QCOMPARE(terminal.title(), u"caf\u00e9"_s);
    QCOMPARE(terminal.workingDirectory(), u"C:\\work"_s);
}

void TerminalTest::givesOutFinishedLines_data()
{
    QTest::addColumn<QByteArrayList>("written");
    QTest::addColumn<QStringList>("lines");
    QTest::addColumn<QString>("rest");
    QTest::newRow("as they come") << QByteArrayList{"on", "e\r\ntwo\r\n", "thr"} << QStringList{u"one"_s, u"two"_s} << u"thr"_s;
    QTest::newRow("without colours") << QByteArrayList{"\x1b[31mred\x1b[m  \r\n"} << QStringList{u"red"_s} << QString();
    QTest::newRow("edited before Enter") << QByteArrayList{"$ lx\b\x1b[Ks\r\n"} << QStringList{u"$ ls"_s} << QString();
    QTest::newRow("wrapped at the edge") << QByteArrayList{"0123456789abc\r\nx"} << QStringList{u"0123456789abc"_s} << u"x"_s;
    QTest::newRow("still wrapping") << QByteArrayList{"0123456789abc"} << QStringList() << u"0123456789abc"_s;
    QTest::newRow("more than the history") << QByteArrayList{"1\r\n2\r\n3\r\n4\r\n5\r\n"}
                                           << QStringList{u"1"_s, u"2"_s, u"3"_s, u"4"_s, u"5"_s} << QString();
    QTest::newRow("cleared at once") << QByteArrayList{"a\r\nb\r\n\x1b[H\x1b[2Jc\r\nd\r\n"}
                                     << QStringList{u"a"_s, u"b"_s, u"c"_s, u"d"_s} << QString();
    QTest::newRow("cleared and then home") << QByteArrayList{"a\r\nb\r\n\x1b[", "2J\x1b[Hc\r\nd\r\n"}
                                           << QStringList{u"a"_s, u"b"_s, u"c"_s, u"d"_s} << QString();
    // As zsh does after each prompt.
    QTest::newRow("erased below") << QByteArrayList{"a\r\n\r\n\x1b[J$ \x1b[Kb\r\n"} << QStringList{u"a"_s, u""_s, u"$ b"_s}
                                  << QString();
    // As docker and npm show their progress.
    QTest::newRow("drawn over") << QByteArrayList{"p 1%\r\nq 1%\r\n", "\x1b[2A\x1b[2Kp 9%\r\n\x1b[2Kq 9%\r\n", "end\r\n"}
                                << QStringList{u"p 1%"_s, u"q 1%"_s, u"end"_s} << QString();
    QTest::newRow("full-screen program") << QByteArrayList{"vi\r\n", "\x1b[?1049h~\r\n~\r\n", "\x1b[?1049l", "bye\r\n"}
                                         << QStringList{u"vi"_s, u"bye"_s} << QString();
    QTest::newRow("reset") << QByteArrayList{"a\r\n\x1b" "cb\r\n"} << QStringList{u"a"_s, u"b"_s} << QString();
}

void TerminalTest::givesOutFinishedLines()
{
    QFETCH(QByteArrayList, written);
    QFETCH(QStringList, lines);
    QFETCH(QString, rest);
    Options options = screen(10, 3);
    options.historyLines = 0;
    Terminal terminal(options);
    QByteArray bytes;
    QStringList seen;
    terminal.setListener({[&](QByteArrayView part) { bytes.append(part); }, [&](const QString& line) { seen.append(line); }});
    for (const QByteArray& part : std::as_const(written))
        terminal.write(part);
    QCOMPARE(seen, lines);
    QCOMPARE(terminal.unfinishedLine(), rest);
    QCOMPARE(bytes, written.join());
    terminal.setListener({});
    terminal.write("more\r\n");
    QCOMPARE(seen, lines);
}

void TerminalTest::findsPromptsAndOutput()
{
    Terminal terminal(screen(20, 3));
    QVERIFY(!terminal.selectOutput());
    for (const QByteArray name : {"one", "two"})
        terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07" + name + "\r\n\x1b]133;C\x07" + name + " a\r\n" + name + " b\r\n\x1b]133;D;0\x07");
    terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07");
    QVERIFY(terminal.selectOutput());
    QCOMPARE(terminal.selectedText(), u"two a\ntwo b"_s);
    terminal.scrollToPrompt(-1);
    QCOMPARE(screenText(terminal).first(), u"$ two"_s);
    terminal.scrollToPrompt(-1);
    QCOMPARE(screenText(terminal).first(), u"$ one"_s);
    terminal.scrollToPrompt(1);
    QCOMPARE(screenText(terminal).first(), u"$ two"_s);
}

void TerminalTest::tellsWhereCommandsAre_data()
{
    using enum Command::State;
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<QList<Command>>("commands");

    const QByteArray prompt = "\x1b]133;A\x07$ \x1b]133;B\x07";
    const QByteArray start = "\r\n\x1b]133;C\x07";
    QTest::newRow("only a prompt") << prompt << QList<Command>();
    QTest::newRow("runs") << prompt + "a" + start + "x" << QList<Command>{{0, Running}};
    QTest::newRow("ended well, badly and without saying how")
        << prompt + "a" + start + "\x1b]133;D;0\x07" + prompt + "b" + start + "x\r\n\x1b]133;D;2\x07" + prompt + "c" + start
            + "\x1b]133;D\x07" + prompt
        << QList<Command>{{0, Succeeded}, {1, Failed}, {3, Ended}};
    QTest::newRow("end not told") << prompt + "a" + start + "x\r\n" + prompt << QList<Command>{{0, Ended}};
    QTest::newRow("a line without a command") << prompt + "a" + start + "\x1b]133;D;0\x07" + prompt + "\r\n\x1b]133;D;0\x07" + prompt
                                              << QList<Command>{{0, Succeeded}};
    QTest::newRow("prompt of two rows") << "x\r\n\x1b]133;A\x07~/work\r\n$ \x1b]133;B\x07" "a" + start << QList<Command>{{1, Running}};
    QTest::newRow("a shell that only reports prompts") << prompt + "a\r\nx\r\n" + prompt + "b\r\n" + prompt
                                                       << QList<Command>{{0, Ended}, {2, Ended}};
    QTest::newRow("full-screen program") << prompt + "a" + start + "\x1b[?1049h" << QList<Command>();
}

void TerminalTest::tellsWhereCommandsAre()
{
    QFETCH(const QByteArray, output);
    Terminal terminal(screen(20, 10));
    terminal.write(output);
    QTEST(terminal.commands(), "commands");
}

void TerminalTest::commandsKeepTheirPlace()
{
    Options options = screen(20, 4);
    options.historyLines = 200;
    Terminal terminal(options);
    const auto run = [&](const QByteArray& lines) {
        terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07run\r\n\x1b]133;C\x07" + lines + "\x1b]133;D;0\x07");
    };
    const auto prompts = [&] {
        const qint64 history = terminal.bufferSize().historyRows;
        const QStringList rows = terminal.rowTexts(-history, 3);
        QList<qint64> places;
        for (qint64 row = 0; row < rows.size(); ++row) {
            if (rows.at(row).startsWith(u"$ run"_s))
                places.append(row);
        }
        return places;
    };
    const auto commands = [&] {
        QList<qint64> places;
        for (const Command& command : terminal.commands())
            places.append(command.row);
        return places;
    };
    run("");
    run("fifteen letters\r\n");
    run(QByteArray("more\r\n").repeated(20));
    QCOMPARE(prompts().size(), 3);
    QCOMPARE(commands(), prompts());
    terminal.resize({10, 4, 10, 20});
    QCOMPARE(prompts().size(), 3);
    QCOMPARE(commands(), prompts());
    for (int i = 0; i < 400; ++i)
        run(QByteArray("more\r\n").repeated(10));
    QVERIFY(prompts().size() < 400); // The history has dropped the others.
    QCOMPARE(commands(), prompts());
}

void TerminalTest::findsText()
{
    Terminal terminal(screen(10, 3));
    terminal.write("An apple\r\nno\r\nPineapple\r\n1\r\n2\r\n3");
    terminal.search({u"APPLE"_s});
    while (terminal.searchOn()) {}
    QCOMPARE(terminal.searchProgress(), (SearchProgress{2, -1, true}));
    QVERIFY(terminal.selectMatch());
    QCOMPARE(terminal.searchProgress().current, 0);
    QVERIFY(screenText(terminal).contains(u"Pineapple"_s));
    QVERIFY(terminal.selectMatch());
    QCOMPARE(terminal.searchProgress().current, 1);
    QVERIFY(screenText(terminal).contains(u"An apple"_s));
    QVERIFY(terminal.selectMatch()); // Round at the end.
    QCOMPARE(terminal.searchProgress().current, 0);
    QVERIFY(terminal.selectMatch(true));
    QCOMPARE(terminal.searchProgress().current, 1);
    // What comes later is found too, and the place stays the same.
    terminal.write("\r\napple");
    while (terminal.searchOn()) {}
    QCOMPARE(terminal.searchProgress(), (SearchProgress{3, 2, true}));
    QCOMPARE(terminal.matchRows(), (QList<qint64>{0, 2, 6}));
    QCOMPARE(terminal.matchRows(3), (QList<qint64>{0, 6}));
    terminal.search({u"pear"_s});
    while (terminal.searchOn()) {}
    QVERIFY(!terminal.selectMatch());
    QCOMPARE(terminal.searchProgress(), SearchProgress());
}

void TerminalTest::findsPatterns_data()
{
    QTest::addColumn<SearchPattern>("pattern");
    QTest::addColumn<int>("found");
    QTest::newRow("as it is written") << SearchPattern{u"a.c"_s} << 2;
    QTest::newRow("in this case") << SearchPattern{.text = u"a.C"_s, .caseSensitive = true} << 1;
    QTest::newRow("a pattern") << SearchPattern{.text = u"a.c"_s, .regularExpression = true} << 5;
    QTest::newRow("whole words") << SearchPattern{.text = u"ABC"_s, .wholeWord = true} << 2;
    QTest::newRow("whole words of a pattern") << SearchPattern{.text = u"abcd|b.*"_s, .wholeWord = true, .regularExpression = true} << 1;
    QTest::newRow("whole lines") << SearchPattern{.text = u"^abc$"_s, .regularExpression = true} << 1;
    QTest::newRow("over the edge") << SearchPattern{.text = u"0{6}"_s, .regularExpression = true} << 2;
    QTest::newRow("other letters") << SearchPattern{u"\u00dcBER \u4f60"_s} << 1;
    QTest::newRow("matches nothing") << SearchPattern{.text = u"x*"_s, .regularExpression = true} << 0;
    QTest::newRow("not a pattern") << SearchPattern{.text = u"a("_s, .regularExpression = true} << 0;
}

void TerminalTest::findsPatterns()
{
    QFETCH(SearchPattern, pattern);
    QFETCH(int, found);
    Terminal terminal(screen(10, 3));
    terminal.write(QStringLiteral("a.C a.c\r\nabc abcd\r\nabc\r\n12000000000000\r\n\u00fcber \u4f60\u597d\r\n").toUtf8());
    terminal.search(pattern);
    while (terminal.searchOn()) {}
    QCOMPARE(terminal.searchProgress().found, found);
    QCOMPARE(terminal.selectMatch(), found > 0);
}

void TerminalTest::findsFromRowAndStopsAtLimit()
{
    Terminal terminal(screen(10, 3));
    terminal.write("012345wordend abcdef\r\nline2\r\nline3\r\nline4\r\n");
    const qint64 second = 1 - terminal.bufferSize().historyRows; // "end abcdef"
    // It is read with the line it belongs to, but a match has to begin there.
    QVERIFY(terminal.find({.text = u"^end"_s, .regularExpression = true}, second, 10).isEmpty());
    QVERIFY(terminal.find({.text = u"wordend"_s}, second, 10).isEmpty());
    const QList<FoundText> found = terminal.find({.text = u"abc|line"_s, .regularExpression = true}, second, 3);
    QCOMPARE(found.size(), 3);
    QCOMPARE(found.first().row, second);
    QCOMPARE(found.first().column, 4);
    QCOMPARE(found.last().row, second + 2);
    QVERIFY(terminal.find({.text = u"line"_s}, std::numeric_limits<qint64>::max(), 5).isEmpty());
}

// Whatever has happened to it, a search goes on with what there is.
void TerminalTest::keepsSearching()
{
    Options options = screen(20, 5);
    options.historyLines = 1000;
    Terminal terminal(options);
    int next = 0;
    const auto write = [&](int lines) {
        for (int i = 0; i < lines; ++i, ++next)
            terminal.write((next % 10 == 0 ? "ten " : "line ") + QByteArray::number(next) + (next % 7 == 0 ? " and more of it" : "") + "\r\n");
    };
    terminal.search({u"ten"_s});
    const auto check = [&] {
        while (terminal.searchOn()) {}
        qsizetype expected = 0;
        for (const QString& line : terminal.allText().split(u'\n'))
            expected += line.startsWith(u"ten"_s);
        QCOMPARE(terminal.searchProgress().found, expected);
    };
    write(300);
    check();
    for (int i = 0; i < 3; ++i)
        QVERIFY(terminal.selectMatch());
    QVERIFY(screenText(terminal).contains(u"ten 270"_s));
    for (const int lines : {3, 700, 50, 3000, 1}) {
        write(lines);
        check();
    }
    QCOMPARE(terminal.searchProgress().current, -1); // Its line is gone.
    for (int i = 0; i < 5; ++i) { // Faster than it looks.
        write(600);
        terminal.searchOn();
        terminal.searchOn();
    }
    check();
    Size size = options.size;
    size.columns = 12; // Some lines wrap now.
    terminal.resize(size);
    check();
    write(20);
    check();
    terminal.write("\x1b[3J");
    check();
    write(20);
    check();
    terminal.write("\x1b[?1049hten");
    while (terminal.searchOn()) {}
    QCOMPARE(terminal.searchProgress().found, 1);
    terminal.write("\x1b[?1049l");
    check();
    terminal.reset();
    check();
}

void TerminalTest::marksWhatWasFound()
{
    Terminal terminal(screen(10, 3));
    terminal.write("ab ab\r\n1234567ab\r\nx");
    const auto marks = [&] {
        QList<QList<Match>> result;
        for (const auto& row : terminal.frame().rows)
            result << row->matches;
        return result;
    };
    terminal.search({u"ab"_s});
    using Marks = QList<QList<Match>>;
    QCOMPARE(marks(), (Marks{{{0, 1}, {3, 4}}, {{7, 8}}, {}}));
    QVERIFY(terminal.selectMatch());
    QCOMPARE(marks(), (Marks{{{0, 1}, {3, 4}}, {{7, 8, true}}, {}}));
    const Frame before = terminal.frame();
    QCOMPARE(terminal.frame().rows, before.rows); // The same objects.
    // One that goes on in the next row, and then begins above the screen.
    terminal.write("\x1b[2J\x1b[H123456789ab");
    terminal.search({u"ab"_s});
    QCOMPARE(marks(), (Marks{{{9, 9}}, {{0, 0}}, {}}));
    terminal.write("\r\n\r\n");
    QCOMPARE(marks(), (Marks{{{0, 0}}, {}, {}}));
    // While a program holds its output back, too.
    terminal.write("\x1b[?2026h\x1b[2J");
    QCOMPARE(marks(), (Marks{{{0, 0}}, {}, {}}));
    terminal.write("\x1b[?2026l");
    terminal.search({});
    QCOMPARE(marks(), (Marks{{}, {}, {}}));
}

void TerminalTest::highlightsWhatMatches()
{
    Terminal terminal(screen(10, 4));
    terminal.setHighlights({{QRegularExpression(u"err\\w*"_s), 0xff112233, 0}, {QRegularExpression(u"r2"_s), 0, 0xff445566}});
    terminal.write("an err1\r\nlong error2\r\n\x1b[7merr");
    const auto colors = [&](int row, int column) {
        const Cell cell = terminal.frame().rows.at(row)->cells.at(column);
        return std::pair(cell.foreground, cell.background);
    };
    using Colors = std::pair<Rgb, Rgb>;
    QCOMPARE(colors(0, 1), (Colors{0, 0}));
    QCOMPARE(colors(0, 3), (Colors{0xff112233, 0}));
    QCOMPARE(colors(1, 9), (Colors{0xff112233, 0xff445566})); // Over the edge.
    QCOMPARE(colors(2, 0), (Colors{0xff112233, 0xff445566}));
    const terminal_core::Colors usual;
    QCOMPARE(colors(3, 0), (Colors{0xff112233, usual.foreground})); // Reversed.
    const Frame before = terminal.frame();
    QCOMPARE(terminal.frame().rows, before.rows); // The same objects.
    // Not in a program that fills the screen, and in the history again.
    terminal.write("\x1b[?1049h\x1b[H\x1b[merr");
    QCOMPARE(colors(0, 0), (Colors{0, 0}));
    terminal.write("\x1b[?1049l\r\n\n\n\n");
    terminal.scrollToRow(0);
    QCOMPARE(colors(0, 3), (Colors{0xff112233, 0}));
    terminal.setHighlights({});
    QCOMPARE(colors(0, 3), (Colors{0, 0}));
}

void TerminalTest::showsTheUsualCursor()
{
    Terminal terminal(screen(10, 3));
    QCOMPARE(terminal.frame().cursor.shape, CursorShape::Block);
    terminal.setUsualCursor(CursorShape::Bar, true);
    QCOMPARE(terminal.frame().cursor.shape, CursorShape::Bar);
    QVERIFY(terminal.frame().cursor.blinking);
    terminal.write("\x1b[4 q"); // The program chooses one.
    terminal.setUsualCursor(CursorShape::Block, false);
    QCOMPARE(terminal.frame().cursor.shape, CursorShape::Underline);
    terminal.write("\x1b[0 q");
    QCOMPARE(terminal.frame().cursor.shape, CursorShape::Block);
}

void TerminalTest::showsBoldTextBright()
{
    Options options = screen(10, 2);
    options.colors.palette[1] = 0xff800000;
    options.colors.palette[9] = 0xffff0000;
    Terminal terminal(options);
    // Bold red, red, and bold in a colour that is not of the palette.
    terminal.write("\x1b[1;31ma\x1b[22mb\x1b[1;38;2;1;2;3mc");
    const auto color = [&](int column) { return terminal.frame().rows.first()->cells.at(column).foreground; };
    QCOMPARE(color(0), 0xff800000);
    terminal.setBoldIsBright(true);
    QCOMPARE(color(0), 0xffff0000);
    QCOMPARE(color(1), 0xff800000);
    QCOMPARE(color(2), 0xff010203);
    terminal.setBoldIsBright(false);
    QCOMPARE(color(0), 0xff800000);
}

void TerminalTest::asksBeforeReplacingClipboard()
{
    QStringList requested;
    QByteArray sent;
    Events events;
    events.reported = [&](QByteArrayView bytes) { sent.append(bytes); };
    events.clipboardWrite = [&](const QString& text) {
        requested.append(text);
        return false;
    };
    Terminal terminal(screen(20, 3), events);
    terminal.write("\x1b]52;c;aGVsbG8=\x07");
    QCOMPARE(requested, QStringList{u"hello"_s});
    // A program that asks for the clipboard's content gets no part of it.
    sent.clear();
    terminal.write("\x1b]52;c;?\x07");
    QCOMPARE(requested.size(), 1);
    QCOMPARE(sent, QByteArray());
}

void TerminalTest::answersQueries()
{
    QByteArray sent;
    Events events;
    events.reported = [&](QByteArrayView bytes) { sent.append(bytes); };
    Terminal terminal(screen(20, 3), events);
    const auto answer = [&](QByteArrayView query) {
        sent.clear();
        terminal.write(query);
        return sent;
    };
    QCOMPARE(answer("ab\x1b[6n"), "\x1b[1;3R"_ba);
    QCOMPARE(answer("\x1b[18t"), "\x1b[8;3;20t"_ba);
    QCOMPARE(answer("\x1b[14t"), "\x1b[4;60;200t"_ba);
    QCOMPARE(answer("\x1b[?996n"), "\x1b[?997;1n"_ba);
    // A title a program sets must not come back as if it had been typed.
    QCOMPARE(answer("\x1b]0;rm -rf\x07\x1b[21t"), QByteArray());
    // Images are not allowed, so asking for them must not be answered with yes.
    QVERIFY(!answer("\x1b_Gi=1,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\").contains("OK"));
    QCOMPARE(answer("\x1b[c"), "\x1b[?62;22c"_ba);
    QCOMPARE(answer("\x1b[?1;1;0S"), QByteArray());
    QCOMPARE(answer("\x1b]1337;ReportCellSize\x07"), QByteArray());

    terminal.write("\x1b[?2031h");
    sent.clear();
    Colors light;
    light.background = 0xffffffff;
    terminal.setColors(light);
    QCOMPARE(sent, "\x1b[?997;2n"_ba);

    Terminal graphical(withImages(20, 3), events);
    const auto graphicalAnswer = [&](QByteArrayView query) {
        sent.clear();
        for (const char byte : query)
            graphical.write({&byte, 1});
        return sent;
    };
    QCOMPARE(graphicalAnswer("\x1b[c"), "\x1b[?62;4;22c"_ba);
    QCOMPARE(graphicalAnswer("\x1b[>c"), "\x1b[>1;0;0c"_ba);
    QCOMPARE(graphicalAnswer("\x1b[?1;1;0S"), "\x1b[?1;0;4096S"_ba);
    QCOMPARE(graphicalAnswer("\x1b[?2;1;0S"), "\x1b[?2;0;200;60S"_ba);
    QCOMPARE(graphicalAnswer("\x1b]1337;ReportCellSize\x07"), "\x1b]1337;ReportCellSize=20.0;10.0;1.0\x1b\\"_ba);
}

void TerminalTest::encodesKeys_data()
{
    QTest::addColumn<QByteArray>("modes");
    QTest::addColumn<KeyInput>("input");
    QTest::addColumn<QByteArray>("expected");
    const auto ctrl = Qt::ControlModifier;
    const auto shift = Qt::ShiftModifier;
    const auto alt = Qt::AltModifier;
    const QByteArray none;
    QTest::newRow("letter") << none << press(Qt::Key_A, {}, u"a"_s, 0x1e) << "a"_ba;
    QTest::newRow("shifted-letter") << none << press(Qt::Key_A, shift, u"A"_s, 0x1e) << "A"_ba;
    QTest::newRow("non-latin-letter") << none << press(Qt::Key(0x0424), {}, u"\u0444"_s, 0x1e) << "\u0444"_ba;
    QTest::newRow("shifted-digit") << none << press(Qt::Key_Exclam, shift, u"!"_s, 0x02) << "!"_ba;
    QTest::newRow("ctrl-c") << none << press(Qt::Key_C, ctrl, u"\x03"_s, 0x2e) << "\x03"_ba;
    QTest::newRow("ctrl-c-without-text") << none << press(Qt::Key_C, ctrl) << "\x03"_ba;
    QTest::newRow("ctrl-c-on-russian-layout") << none << press(Qt::Key(0x0421), ctrl, {}, 0x2e) << "\x03"_ba;
    // The letter counts, not the place it has on a US keyboard.
    QTest::newRow("ctrl-c-on-dvorak-layout") << none << press(Qt::Key_C, ctrl, u"\x03"_s, 0x17) << "\x03"_ba;
    QTest::newRow("ctrl-space") << none << press(Qt::Key_Space, ctrl, u" "_s, 0x39) << QByteArray(1, '\0');
    QTest::newRow("ctrl-bracket") << none << press(Qt::Key_BracketLeft, ctrl, u"\x1b"_s, 0x1a) << "\x1b"_ba;
    // Combinations the classic encoding has no own code for.
    QTest::newRow("ctrl-i") << none << press(Qt::Key_I, ctrl, u"\t"_s, 0x17) << "\t"_ba;
    QTest::newRow("ctrl-i-on-russian-layout") << none << press(Qt::Key(0x0428), ctrl, {}, 0x17) << "\t"_ba;
    QTest::newRow("ctrl-shift-c") << none << press(Qt::Key_C, ctrl | shift, u"\x03"_s, 0x2e) << "\x03"_ba;
    QTest::newRow("ctrl-semicolon") << none << press(Qt::Key_Semicolon, ctrl, {}, 0x27) << ";"_ba;
    QTest::newRow("ctrl-shift-minus") << none << press(Qt::Key_Underscore, ctrl | shift, {}, 0x0c) << "\x1f"_ba;
    QTest::newRow("ctrl-alt-bracket") << none << press(Qt::Key_BracketLeft, ctrl | alt, {}, 0x1a) << "\x1b\x1b"_ba;
    QTest::newRow("alt-letter") << none << press(Qt::Key_B, alt, u"b"_s, 0x30) << "\x1b\x62"_ba;
    QTest::newRow("altgr-symbol") << none << press(Qt::Key_At, ctrl | alt, u"@"_s, 0x10) << "@"_ba;
    QTest::newRow("enter") << none << press(Qt::Key_Return, {}, u"\r"_s, 0x1c) << "\r"_ba;
    QTest::newRow("tab") << none << press(Qt::Key_Tab, {}, u"\t"_s, 0x0f) << "\t"_ba;
    QTest::newRow("back-tab") << none << press(Qt::Key_Backtab, shift, {}, 0x0f) << "\x1b[Z"_ba;
    QTest::newRow("escape") << none << press(Qt::Key_Escape, {}, u"\x1b"_s, 0x01) << "\x1b"_ba;
    QTest::newRow("backspace") << none << press(Qt::Key_Backspace, {}, u"\b"_s, 0x0e) << "\x7f"_ba;
    QTest::newRow("up") << none << press(Qt::Key_Up, {}, {}, 0x148) << "\x1b[A"_ba;
    QTest::newRow("up-in-application-mode") << "\x1b[?1h"_ba << press(Qt::Key_Up, {}, {}, 0x148) << "\x1bOA"_ba;
    QTest::newRow("ctrl-right") << none << press(Qt::Key_Right, ctrl, {}, 0x14d) << "\x1b[1;5C"_ba;
    QTest::newRow("delete") << none << press(Qt::Key_Delete, {}, u"\x7f"_s, 0x153) << "\x1b[3~"_ba;
    QTest::newRow("f5") << none << press(Qt::Key_F5, {}, {}, 0x3f) << "\x1b[15~"_ba;
    QTest::newRow("keypad-digit") << none << press(Qt::Key_7, Qt::KeypadModifier, u"7"_s, 0x47) << "7"_ba;
    QTest::newRow("keypad-home") << none << press(Qt::Key_Home, Qt::KeypadModifier, {}, 0x47) << "\x1b[H"_ba;
    QTest::newRow("shift-alone") << none << press(Qt::Key_Shift, shift, {}, 0x2a) << none;
    QTest::newRow("kitty-ctrl-shift-c")
        << "\x1b[>1u"_ba << press(Qt::Key_C, ctrl | shift, u"\x03"_s, 0x2e) << "\x1b[99;6u"_ba;
    QTest::newRow("release") << none << KeyInput{KeyInput::Action::Release, Qt::Key_A, {}, u"a"_s, 0x1e, 0} << none;
}

void TerminalTest::encodesKeys()
{
    QFETCH(QByteArray, modes);
    QFETCH(KeyInput, input);
    QFETCH(QByteArray, expected);
    QByteArray sent;
    Events events;
    events.typed = [&](QByteArrayView bytes) { sent.append(bytes); };
    Terminal terminal(screen(20, 3), events);
    terminal.write(modes);
    terminal.sendKey(input);
    QCOMPARE(sent, expected);
}

void TerminalTest::recordsKeysForWindowsConsoles()
{
    QByteArray sent;
    Events events;
    events.typed = [&](QByteArrayView bytes) { sent.append(bytes); };
    Terminal terminal(screen(20, 3), events);
    terminal.write("\x1b[?9001h");
    KeyInput key = press(Qt::Key_C, Qt::ControlModifier, u"\x03"_s, 0x2e, 0x43);
    terminal.sendKey(key);
    QCOMPARE(sent, "\x1b[67;46;3;1;8;1_"_ba);
    sent.clear();
    key.action = KeyInput::Action::Release;
    terminal.sendKey(key);
    QCOMPARE(sent, "\x1b[67;46;3;0;8;1_"_ba);
}

void TerminalTest::typesTheSameInATerminalThatWantsOtherBytes()
{
    QList<TypedInput> typed;
    Events events;
    events.typed = [](QByteArrayView) {};
    events.input = [&](const TypedInput& input) { typed << input; };
    Terminal windows(screen(20, 3), events);
    windows.write("\x1b[?9001h\x1b[?2004h");
    for (KeyInput key : {press(Qt::Key_Shift, Qt::ShiftModifier, {}, 0x2a, 0x10), press(Qt::Key_L, Qt::ShiftModifier, u"L"_s, 0x26, 0x4c),
                         press(Qt::Key_Up, {}, {}, 0x148, 0x26), press(Qt::Key_Return, {}, u"\r"_s, 0x1c, 0x0d)}) {
        windows.sendKey(key);
        key.action = KeyInput::Action::Release;
        windows.sendKey(key);
    }
    windows.paste(u"a b"_s);
    windows.sendText(u"\u4f60"_s);

    QByteArray sent;
    events.typed = [&](QByteArrayView bytes) { sent.append(bytes); };
    events.input = {};
    Terminal plain(screen(20, 3), events);
    for (const TypedInput& input : std::as_const(typed))
        plain.type(input);
    QCOMPARE(sent, "L\x1b[A\ra b\u4f60"_ba);
}

void TerminalTest::sendsPastes()
{
    QByteArray sent;
    Events events;
    events.typed = [&](QByteArrayView bytes) { sent.append(bytes); };
    Terminal terminal(screen(20, 3), events);
    QVERIFY(terminal.isSafeToPaste(u"caf\u00e9"_s));
    terminal.paste(u"caf\u00e9"_s);
    QCOMPARE(sent, "caf\u00e9"_ba);
    sent.clear();
    QVERIFY(!terminal.isSafeToPaste(u"a\nb"_s));
    QCOMPARE(sent, QByteArray());
    terminal.paste(u"a\nb"_s);
    QCOMPARE(sent, "a\rb"_ba);
    sent.clear();
    terminal.write("\x1b[?2004h");
    QVERIFY(terminal.isSafeToPaste(u"a\nb"_s));
    QVERIFY(!terminal.isSafeToPaste(u"a\x1b[201~b"_s));
    terminal.paste(u"a\nb"_s);
    QCOMPARE(sent, "\x1b[200~a\nb\x1b[201~"_ba);
}

void TerminalTest::sendsMouseOnlyWhenWanted()
{
    QByteArray sent;
    Events events;
    events.reported = [&](QByteArrayView bytes) { sent.append(bytes); };
    Terminal terminal(screen(20, 5), events);
    const MouseInput click{MouseInput::Action::Press, MouseInput::Button::Left, {}, {25, 45}};
    QVERIFY(!terminal.sendMouse(click));
    terminal.write("\x1b[?1002h\x1b[?1006h");
    QVERIFY(terminal.wantsMouse());
    QVERIFY(terminal.sendMouse(click));
    QCOMPARE(sent, "\x1b[<0;3;3M"_ba);
    sent.clear();
    QVERIFY(terminal.sendMouse({MouseInput::Action::Move, MouseInput::Button::Left, {}, {35, 45}}));
    QCOMPARE(sent, "\x1b[<32;4;3M"_ba);
    sent.clear();
    QVERIFY(terminal.sendMouse({MouseInput::Action::Release, MouseInput::Button::Left, {}, {35, 45}}));
    QCOMPARE(sent, "\x1b[<0;4;3m"_ba);
    sent.clear();
    QVERIFY(terminal.sendMouse({MouseInput::Action::Press, MouseInput::Button::WheelDown, Qt::ControlModifier, {5, 5}}));
    QCOMPARE(sent, "\x1b[<81;1;1M"_ba);
}

void TerminalTest::turnsWheelIntoArrowsOnAlternateScreen()
{
    QByteArray sent;
    Events events;
    events.typed = [&](QByteArrayView bytes) { sent.append(bytes); };
    Terminal terminal(screen(20, 5), events);
    const MouseInput wheel{MouseInput::Action::Press, MouseInput::Button::WheelUp, {}, {5, 5}};
    QVERIFY(!terminal.sendMouse(wheel));
    terminal.write("\x1b[?1049h");
    QVERIFY(terminal.alternateScreen());
    QVERIFY(terminal.sendMouse(wheel));
    QCOMPARE(sent, "\x1b[A"_ba);
}

void TerminalTest::sendsFocusOnlyWhenWanted()
{
    QByteArray sent;
    Events events;
    events.reported = [&](QByteArrayView bytes) { sent.append(bytes); };
    Terminal terminal(screen(20, 5), events);
    terminal.sendFocus(true);
    QCOMPARE(sent, QByteArray());
    terminal.write("\x1b[?1004h");
    sent.clear();
    terminal.sendFocus(true);
    terminal.sendFocus(false);
    QCOMPARE(sent, "\x1b[I\x1b[O"_ba);
}

void TerminalTest::holdsUnfinishedScreens()
{
    Terminal terminal(screen(10, 2));
    terminal.write("old\x1b[?2026h\x1b[2J\x1b[Hhalf");
    QVERIFY(terminal.holdsFrame());
    QCOMPARE(rowText(terminal.frame(), 0), u"old"_s);
    terminal.write(" done\x1b[?2026l");
    QVERIFY(!terminal.holdsFrame());
    QCOMPARE(rowText(terminal.frame(), 0), u"half done"_s);

    // A program that never finishes must not freeze the picture for good.
    terminal.write("\x1b[?2026h\x1b[2J\x1b[Hstuck");
    QCOMPARE(rowText(terminal.frame(), 0), u"half done"_s);
    QTRY_COMPARE(rowText(terminal.frame(), 0), u"stuck"_s);
    QVERIFY(!terminal.holdsFrame());
}

void TerminalTest::findsHyperlinks()
{
    Terminal terminal(screen(20, 2));
    terminal.write("a\x1b]8;;https://example.com/\xc3\xa9\x1b\\link\x1b]8;;\x1b\\");
    const Frame frame = terminal.frame();
    QVERIFY(!frame.rows.at(0)->cells.at(0).hyperlink);
    QVERIFY(frame.rows.at(0)->cells.at(1).hyperlink);
    QCOMPARE(terminal.hyperlinkAt(1, 0), u"https://example.com/\u00e9"_s);
    QCOMPARE(terminal.hyperlinkAt(0, 0), QString());
    // What is on the screen counts, not what the program is drawing.
    terminal.write("\x1b[?2026h\r\x1b]8;;https://example.org/\x1b\\other");
    QCOMPARE(terminal.hyperlinkAt(1, 0), u"https://example.com/\u00e9"_s);
    QCOMPARE(terminal.hyperlinkAt(0, 0), QString());
    terminal.write("\x1b[?2026l");
    QCOMPARE(terminal.hyperlinkAt(1, 0), u"https://example.org/"_s);
}

void TerminalTest::tellsWhichRowsWrap()
{
    Terminal terminal(screen(4, 3));
    terminal.write("abcdef\r\ngh");
    const Frame frame = terminal.frame();
    QVERIFY(frame.rows.at(0)->wraps);
    QVERIFY(!frame.rows.at(1)->wraps);
    QVERIFY(!frame.rows.at(2)->wraps);
}

void TerminalTest::tellsWhichRowsBlink()
{
    Terminal terminal(screen(6, 2));
    terminal.write("ab\x1b[5mc\x1b[m\r\nde");
    QVERIFY(terminal.frame().rows.at(0)->blinks);
    QVERIFY(!terminal.frame().rows.at(1)->blinks);
    terminal.write("\x1b[H\x1b[2K");
    QVERIFY(!terminal.frame().rows.at(0)->blinks);
}

void TerminalTest::selectsWithPointer()
{
    constexpr qint64 interval = 500'000'000;
    Terminal terminal(screen(10, 3));
    terminal.write("one two\r\n0123456789ab");
    QVERIFY(!terminal.hasSelection());

    // From the left half of "n" to the right half of the "0" below.
    terminal.pressSelection({11, 5}, 0, interval);
    QVERIFY(!terminal.hasSelection());
    terminal.dragSelection({8, 25});
    terminal.releaseSelection();
    QCOMPARE(terminal.selectedText(), u"ne two\n0"_s);
    const Frame frame = terminal.frame();
    QCOMPARE(frame.rows.at(0)->selectionStart, 1);
    QCOMPARE(frame.rows.at(1)->selectionEnd, 0);
    QCOMPARE(frame.rows.at(2)->selectionStart, -1);

    // Two more clicks in one place: the word, then the line it wraps over.
    const qint64 later = 10 * interval;
    terminal.pressSelection({45, 5}, later, interval);
    terminal.releaseSelection();
    QVERIFY(!terminal.hasSelection());
    terminal.pressSelection({45, 5}, later + interval / 2, interval);
    terminal.releaseSelection();
    QCOMPARE(terminal.selectedText(), u"two"_s);
    terminal.pressSelection({5, 25}, 2 * later, interval);
    terminal.pressSelection({5, 25}, 2 * later + 1, interval);
    terminal.pressSelection({5, 25}, 2 * later + 2, interval);
    QCOMPARE(terminal.selectedText(), u"0123456789ab"_s);

    terminal.pressSelection({1, 5}, 4 * later, interval);
    terminal.dragSelection({19, 25}, true);
    QCOMPARE(terminal.selectedText(), u"on\n01"_s);
    terminal.selectAll();
    QCOMPARE(terminal.selectedText(), u"one two\n0123456789ab"_s);
    terminal.clearSelection();
    QCOMPARE(terminal.selectedText(), QString());
    QCOMPARE(terminal.frame().rows.at(0)->selectionStart, -1);
}

void TerminalTest::givesTheSelectionWithItsLooks()
{
    Terminal terminal(screen(40, 2));
    Colors colors;
    colors.foreground = 0xff112233;
    colors.background = 0xff445566;
    colors.palette[1] = 0xffaa1122;
    terminal.setColors(colors);
    colors.palette[9] = 0xffff3344;
    terminal.setColors(colors);
    const auto shown = [&](const Cell& cell) { // As a view would reverse them.
        const Rgb text = cell.foreground ? cell.foreground : colors.foreground;
        return cell.attributes & Cell::Inverse ? std::pair(colors.background, text) : std::pair(text, cell.background);
    };
    terminal.write("\x1b[1;31m<ok>\x1b[m \"var(--vt-palette-1)\"\r\n\x1b[7;38;2;1;2;3mnext");
    QCOMPARE(terminal.selectedHtml({}, shown), QString());

    terminal.selectAll();
    QString html = terminal.selectedHtml(u"font-size: 9pt;"_s, shown);
    for (const QString& expected : {u"color: #112233; background-color: #445566;"_s, u"font-size: 9pt"_s, u"color: #aa1122;"_s,
                                    u"font-weight: bold"_s, u"&lt;ok&gt;"_s, u"</span> &quot;var(--vt-palette-1)&quot;\n"_s,
                                    u"color: #445566; background-color: #010203;\">next</span></pre>"_s})
        QVERIFY2(html.contains(expected), qPrintable(html));
    QVERIFY2(html.startsWith(u"<pre "_s) && !html.contains(u"div"_s), qPrintable(html));
    terminal.setBoldIsBright(true);
    html = terminal.selectedHtml({}, shown);
    QVERIFY2(html.contains(u"color: #ff3344;"_s) && !html.contains(u"#aa1122"_s), qPrintable(html));
}

void TerminalTest::movesMark_data()
{
    using enum MarkMotion;
    QTest::addColumn<QByteArray>("text");
    QTest::addColumn<QList<MarkMotion>>("motions"); // From the first cell.
    QTest::addColumn<int>("row");
    QTest::addColumn<int>("column");
    const QByteArray lines = "ab cd:ef\r\n\r\n  g \u4e2d\u6587 h";
    QTest::newRow("next word") << lines << QList{WordStart} << 0 << 3;
    QTest::newRow("a separator is a word") << lines << QList{WordStart, WordStart} << 0 << 5;
    QTest::newRow("next word in another line") << lines << QList{WordStart, WordStart, WordStart, WordStart} << 2 << 2;
    QTest::newRow("no further word") << lines << QList{Bottom, LineEnd, WordStart} << 2 << 9;
    QTest::newRow("big words have separators") << lines << QList{BigWordStart, BigWordStart} << 2 << 2;
    QTest::newRow("end of the word") << lines << QList{WordEnd} << 0 << 1;
    QTest::newRow("end of the next word") << lines << QList{WordEnd, WordEnd} << 0 << 4;
    QTest::newRow("end of a word of wide characters") << lines << QList{Bottom, WordEnd} << 2 << 6;
    QTest::newRow("end of a big word") << lines << QList{BigWordEnd, BigWordEnd} << 0 << 7;
    QTest::newRow("back to the start of the word") << lines << QList{WordEnd, WordBack} << 0 << 0;
    QTest::newRow("back to a word in another line") << lines << QList{Bottom, WordBack} << 0 << 6;
    QTest::newRow("back to a big word") << lines << QList{Bottom, BigWordBack} << 0 << 3;
    QTest::newRow("right over a wide character") << lines << QList{Bottom, WordStart, Right} << 2 << 6;
    QTest::newRow("left over a wide character") << lines << QList{Bottom, LineEnd, Left, Left, Left} << 2 << 4;
    QTest::newRow("not left into another line") << lines << QList{Down, Left} << 1 << 0;
    QTest::newRow("down over a short line") << lines << QList{LineEnd, Down, Down, Up, Up} << 0 << 7;
    QTest::newRow("down to a wide character") << lines << QList{LineEnd, Down, Down} << 2 << 6;
    QTest::newRow("not below the text") << lines << QList{Down, Down, Down, Down} << 2 << 0;
    QTest::newRow("first text of the line") << lines << QList{Bottom, LineStart, LineText} << 2 << 2;
    QTest::newRow("start of the line") << lines << QList{Bottom, LineStart} << 2 << 0;
    QTest::newRow("middle of the screen") << lines << QList{ShownMiddle} << 2 << 2;
    const QByteArray nested = "a (b[)\r\n]c)\r\n(";
    QTest::newRow("to the bracket that closes") << nested << QList{Bracket} << 0 << 5;
    QTest::newRow("back to the bracket that opens") << nested << QList{Bracket, Bracket} << 0 << 2;
    QTest::newRow("over the end of the line") << nested << QList{WordStart, WordStart, WordStart, Bracket} << 1 << 0;
    QTest::newRow("no bracket belongs to it") << nested << QList{Down, Right, Bracket} << 1 << 1;
    const QByteArray paragraphs = "a\r\nb\r\n\r\n\r\nc\r\nd";
    QTest::newRow("to the end of the paragraph") << paragraphs << QList{ParagraphOn} << 2 << 0;
    QTest::newRow("to the end of the last paragraph") << paragraphs << QList{ParagraphOn, ParagraphOn} << 5 << 0;
    QTest::newRow("to the start of the paragraph") << paragraphs << QList{Bottom, ParagraphBack} << 3 << 0;
    QTest::newRow("to the start of the first paragraph") << paragraphs << QList{Bottom, ParagraphBack, ParagraphBack} << 0 << 0;
    const QByteArray prompts = "\x1b]133;A\x07$ a\r\n\x1b]133;C\x07x\r\n\x1b]133;A\x07$ b\r\n\x1b]133;C\x07y";
    QTest::newRow("to the next prompt") << prompts << QList{PromptOn, PromptOn} << 2 << 0;
    QTest::newRow("to the prompt before") << prompts << QList{Bottom, PromptBack, PromptBack} << 0 << 0;
    const QByteArray wrapped = "  0123456789abc\r\nd"; // Over two rows of ten.
    QTest::newRow("end of a wrapped line") << wrapped << QList{LineEnd} << 1 << 4;
    QTest::newRow("start of a wrapped line") << wrapped << QList{Down, LineStart} << 0 << 0;
    QTest::newRow("first text of a wrapped line") << wrapped << QList{Down, LineText} << 0 << 2;
    QTest::newRow("a word over the edge") << wrapped << QList{WordStart, WordEnd} << 1 << 4;
    QTest::newRow("right over the edge") << wrapped << QList{Down, Left, Right} << 1 << 0;
    QTest::newRow("left over the edge") << wrapped << QList{Down, Left} << 0 << 9;
}

void TerminalTest::movesMark()
{
    QFETCH(QByteArray, text);
    QFETCH(QList<MarkMotion>, motions);
    QFETCH(int, row);
    QFETCH(int, column);
    Terminal terminal(screen(10, 6));
    terminal.write(text);
    terminal.startMarking();
    terminal.moveMark(MarkMotion::Top);
    terminal.moveMark(MarkMotion::LineStart);
    for (const MarkMotion motion : motions)
        terminal.moveMark(motion);
    QCOMPARE(cursorOf(terminal), std::pair(row, column));
}

void TerminalTest::selectsFromMark_data()
{
    using enum MarkMotion;
    QTest::addColumn<MarkSelection>("selection");
    QTest::addColumn<QList<MarkMotion>>("motions"); // From the "3" on.
    QTest::addColumn<QString>("selected");
    QTest::newRow("one character") << MarkSelection::Characters << QList<MarkMotion>{} << u"3"_s;
    QTest::newRow("characters over the edge") << MarkSelection::Characters << QList{LineEnd} << u"3456789ab"_s;
    QTest::newRow("characters backwards") << MarkSelection::Characters << QList{LineStart} << u"0123"_s;
    QTest::newRow("over a wide character") << MarkSelection::Characters << QList{Bottom, Right} << u"3456789ab\n\u4e2d\u6587"_s;
    QTest::newRow("whole lines") << MarkSelection::Lines << QList<MarkMotion>{} << u"0123456789ab"_s;
    QTest::newRow("whole lines, backwards") << MarkSelection::Lines << QList{Bottom, Up} << u"0123456789ab"_s;
    QTest::newRow("a block") << MarkSelection::Block << QList{Left, Left, Down} << u"123\nb"_s;
    QTest::newRow("a block with a wide character") << MarkSelection::Block << QList{Bottom} << u"0123\nab\n\u4e2d\u6587"_s;
}

void TerminalTest::selectsFromMark()
{
    QFETCH(MarkSelection, selection);
    QFETCH(QList<MarkMotion>, motions);
    QFETCH(QString, selected);
    Terminal terminal(screen(10, 6));
    terminal.write("0123456789ab\r\n\u4e2d\u6587c");
    terminal.startMarking();
    terminal.moveMark(MarkMotion::Top);
    terminal.moveMark(MarkMotion::Right, 3);
    terminal.selectFromMark(selection);
    for (const MarkMotion motion : motions)
        terminal.moveMark(motion);
    QCOMPARE(terminal.selectedText(), selected);
    // The other end moves when the ends are swapped, and nothing stays when
    // the selection ends.
    const auto end = cursorOf(terminal);
    terminal.swapMark();
    QCOMPARE(cursorOf(terminal), std::pair(0, 3));
    terminal.swapMark();
    QCOMPARE(cursorOf(terminal), end);
    terminal.selectFromMark(MarkSelection::None);
    QVERIFY(!terminal.hasSelection());
}

void TerminalTest::movesMarkToCharacters_data()
{
    QTest::addColumn<QList<MarkCharacter>>("characters"); // All but the first one again.
    QTest::addColumn<int>("count");
    QTest::addColumn<int>("column"); // From the 6th on, in "a.b.c.d.e".
    const MarkCharacter on{U'.'}, back{U'.', false}, before{U'.', true, true}, behind{U'.', false, true};
    QTest::newRow("on") << QList{on} << 1 << 7;
    QTest::newRow("on again") << QList{on, on} << 1 << 7; // There is only one.
    QTest::newRow("back") << QList{back} << 1 << 3;
    QTest::newRow("back, by count") << QList{back} << 2 << 1;
    QTest::newRow("next to it") << QList{before} << 1 << 6;
    QTest::newRow("back next to it") << QList{behind} << 1 << 4;
    QTest::newRow("back next to it again") << QList{behind, behind} << 1 << 2;
    QTest::newRow("none") << QList{MarkCharacter{U'x'}} << 1 << 5;
    QTest::newRow("not that many") << QList{on} << 2 << 5;
}

void TerminalTest::movesMarkToCharacters()
{
    QFETCH(QList<MarkCharacter>, characters);
    QFETCH(int, count);
    QFETCH(int, column);
    Terminal terminal(screen(10, 3));
    terminal.write("a.b.c.d.e\r\n...");
    terminal.startMarking();
    terminal.moveMark(MarkMotion::Top);
    terminal.moveMark(MarkMotion::Right, 5);
    for (qsizetype i = 0; i < characters.size(); ++i)
        terminal.moveMark(characters[i], count, i > 0);
    QCOMPARE(cursorOf(terminal), std::pair(0, column));
}

void TerminalTest::selectsWordAtMark()
{
    Terminal terminal(screen(10, 3));
    terminal.write("a: /usr/local/bin;x");
    terminal.startMarking();
    terminal.moveMark(MarkMotion::Top);
    terminal.moveMark(MarkMotion::Right, 2);
    QVERIFY(!terminal.selectWordAtMark()); // A blank.
    terminal.moveMark(MarkMotion::Right, 4);
    QVERIFY(terminal.selectWordAtMark());
    QCOMPARE(terminal.selectedText(), u"/usr/local/bin"_s);
    QVERIFY(terminal.selectWordAtMark(true));
    QCOMPARE(terminal.selectedText(), u"/usr/local/bin;x"_s);
    terminal.selectFromMark(MarkSelection::None);
    terminal.moveMark(MarkMotion::Top);
    terminal.moveMark(MarkMotion::Right, 6);
    QCOMPARE(terminal.goToWordAtMark(), u"/usr/local/bin"_s);
    QCOMPARE(cursorOf(terminal), std::pair(0, 3));
}

void TerminalTest::selectsOverMotions_data()
{
    using enum MarkMotion;
    QTest::addColumn<QByteArray>("text");
    QTest::addColumn<int>("column"); // In the first line.
    QTest::addColumn<MarkMotion>("motion");
    QTest::addColumn<int>("count");
    QTest::addColumn<QString>("selected"); // Nothing when there is none.
    const QByteArray lines = "one two  \r\n  three f(x)\r\nlast";
    QTest::newRow("to the next word") << lines << 0 << WordStart << 1 << u"one"_s;
    QTest::newRow("not into the next line") << lines << 4 << WordStart << 1 << u"two"_s;
    QTest::newRow("words over a line") << lines << 4 << WordStart << 2 << u"two\n  three"_s;
    QTest::newRow("the last word") << QByteArray("one two") << 4 << WordStart << 1 << u"two"_s;
    QTest::newRow("the last word of one character") << QByteArray("one t") << 4 << WordStart << 1 << u"t"_s;
    QTest::newRow("a last word of one character, by count") << QByteArray("one t") << 0 << WordStart << 2 << u"one t"_s;
    QTest::newRow("with the end of the word") << lines << 0 << WordEnd << 1 << u"one"_s;
    QTest::newRow("back, without the character at the place") << lines << 6 << WordBack << 1 << u"tw"_s;
    QTest::newRow("to the end of the line") << lines << 1 << LineEnd << 1 << u"ne two"_s;
    QTest::newRow("nothing before the line") << lines << 0 << LineStart << 1 << QString();
    QTest::newRow("whole lines") << lines << 1 << Down << 1 << u"one two\n  three f(x)"_s;
    QTest::newRow("with the other bracket") << QByteArray("f(x) y") << 1 << Bracket << 1 << u"(x)"_s;
    QTest::newRow("to a bracket that is not there") << QByteArray("f(x y") << 1 << Bracket << 1 << QString();
    QTest::newRow("a word before a wide one that did not fit") << QByteArray("0123456789012345678\u4e2d") << 0 << LineEnd << 1 << u"0123456789012345678\u4e2d"_s;
}

void TerminalTest::selectsOverMotions()
{
    QFETCH(QByteArray, text);
    QFETCH(int, column);
    QFETCH(MarkMotion, motion);
    QFETCH(int, count);
    QFETCH(QString, selected);
    Terminal terminal(screen(20, 5));
    terminal.write(text);
    terminal.startMarking();
    terminal.moveMark(MarkMotion::Top);
    if (column > 0)
        terminal.moveMark(MarkMotion::Right, column);
    QCOMPARE(terminal.selectOver(motion, count), !selected.isEmpty());
    QCOMPARE(terminal.selectedText(), selected);
}

void TerminalTest::scrollsWithMark()
{
    Terminal terminal(screen(10, 4));
    for (int i = 0; i < 20; ++i)
        terminal.write(QByteArray::number(i) + "\r\n");
    terminal.write("end");
    terminal.startMarking();
    terminal.moveMark(MarkMotion::PageUp);
    QCOMPARE(screenText(terminal), (QStringList{u"13"_s, u"14"_s, u"15"_s, u"16"_s}));
    QCOMPARE(cursorOf(terminal).value().first, 3);
    terminal.moveMark(MarkMotion::HalfPageUp, 2);
    QCOMPARE(screenText(terminal).first(), u"9"_s);
    terminal.moveMark(MarkMotion::Top);
    QCOMPARE(screenText(terminal).first(), u"0"_s);
    terminal.moveMark(MarkMotion::Down, 5);
    QCOMPARE(screenText(terminal).last(), u"5"_s);
    // Only what is shown moves, until the place would be out of sight.
    terminal.moveMark(MarkMotion::RowDown);
    QCOMPARE(screenText(terminal).last(), u"6"_s);
    QCOMPARE(cursorOf(terminal).value().first, 2);
    terminal.moveMark(MarkMotion::RowDown, 4);
    QCOMPARE(screenText(terminal).first(), u"7"_s);
    QCOMPARE(cursorOf(terminal).value().first, 0);
    terminal.moveMark(MarkMotion::ToBottom);
    QCOMPARE(screenText(terminal).last(), u"7"_s);
    terminal.moveMark(MarkMotion::ToMiddle);
    QCOMPARE(screenText(terminal).at(1), u"7"_s);
    terminal.moveMark(MarkMotion::ToTop);
    QCOMPARE(screenText(terminal).first(), u"7"_s);
    // To see where one was before is no reason to go elsewhere.
    terminal.stopMarking();
    QCOMPARE(screenText(terminal).last(), u"end"_s);
    terminal.scrollToRow(5);
    terminal.startMarking();
    QCOMPARE(cursorOf(terminal), std::pair(0, 0));
    QCOMPARE(screenText(terminal).first(), u"5"_s);
}

void TerminalTest::markStaysOnItsText()
{
    Terminal terminal(screen(10, 3));
    terminal.write("one\r\ntwo\r\nthree");
    terminal.startMarking();
    terminal.moveMark(MarkMotion::Up);
    terminal.moveMark(MarkMotion::LineStart);
    terminal.selectFromMark(MarkSelection::Characters);
    terminal.moveMark(MarkMotion::LineEnd);
    const QStringList shown = screenText(terminal);
    terminal.write("\r\nfour\r\nfive\r\nsix");
    QCOMPARE(screenText(terminal), shown);
    QCOMPARE(cursorOf(terminal), std::pair(1, 2));
    terminal.resize({5, 3, 10, 20});
    QCOMPARE(terminal.selectedText(), u"two"_s);
    terminal.moveMark(MarkMotion::Down);
    QCOMPARE(terminal.selectedText(), u"two\nthr"_s);
}

void TerminalTest::markGoesOnInANarrowerTerminal()
{
    Terminal terminal(screen(10, 4));
    terminal.write("abcd\u4e2d\r\n12345678");
    terminal.startMarking();
    terminal.moveMark(MarkMotion::Bottom);
    terminal.moveMark(MarkMotion::LineEnd);
    terminal.resize({5, 4, 10, 20});
    QVERIFY(terminal.selectOver(MarkMotion::Up, 1));
    // The wide character has no room at the end of the first row.
    terminal.selectFromMark(MarkSelection::None);
    terminal.moveMark(MarkMotion::Top);
    terminal.moveMark(MarkMotion::Right, 3);
    terminal.selectFromMark(MarkSelection::Characters);
    QCOMPARE(terminal.selectedText(), u"d"_s);
}

void TerminalTest::markKeepsToWhatWasWritten()
{
    Terminal terminal(screen(10, 6));
    terminal.write("one\r\ntwo");
    terminal.startMarking();
    terminal.pressSelection({5, 110}, 0, 0); // Far below.
    terminal.releaseSelection();
    terminal.moveMark(MarkMotion::ParagraphOn);
    QCOMPARE(cursorOf(terminal).value().first, 1);
}

void TerminalTest::keepsWhatIsShownAfterAProgram()
{
    Terminal terminal(screen(10, 3));
    for (int i = 0; i < 20; ++i)
        terminal.write(QByteArray::number(i) + "\r\n");
    terminal.write("end\x1b[?1049h");
    terminal.startMarking();
    terminal.write("\x1b[?1049l");
    QCOMPARE(screenText(terminal).last(), u"end"_s);
}

void TerminalTest::copiesNothingInPlaceOfWhatWasCleared()
{
    Terminal terminal(screen(10, 3));
    terminal.write("one\r\ntwo\r\n");
    terminal.startMarking();
    terminal.moveMark(MarkMotion::Top);
    terminal.selectFromMark(MarkSelection::Lines);
    terminal.write("more"); // Which leaves it as it was.
    QCOMPARE(terminal.selectedText(), u"one"_s);
    terminal.write("\x1b[H\x1b[2Jnew");
    QCOMPARE(terminal.marking(), MarkSelection::None);
    QCOMPARE(terminal.selectedText(), QString());
}

void TerminalTest::markLosesWhatIsGone_data()
{
    QTest::addColumn<QByteArray>("output");
    QByteArray lines;
    for (int i = 0; i < 5000; ++i)
        lines += "\r\nline";
    QTest::newRow("dropped from the history") << lines;
    QTest::newRow("another screen") << QByteArray("\x1b[?1049h");
    QTest::newRow("the terminal starts anew") << QByteArray("\x1b""c");
}

void TerminalTest::markLosesWhatIsGone()
{
    QFETCH(QByteArray, output);
    Options options = screen(10, 3);
    options.historyLines = 100;
    Terminal terminal(options);
    terminal.write("one\r\ntwo");
    terminal.startMarking();
    terminal.selectFromMark(MarkSelection::Lines);
    QVERIFY(terminal.hasSelection());
    terminal.write(output);
    QCOMPARE(terminal.marking(), MarkSelection::None);
    QVERIFY(!terminal.hasSelection());
    terminal.moveMark(MarkMotion::Top); // It goes on with what there is.
    QCOMPARE(cursorOf(terminal), std::pair(0, 0));
}

void TerminalTest::searchesFromMark()
{
    Terminal terminal(screen(10, 6));
    terminal.write("ab\r\nab ab\r\nend\r\nab");
    terminal.startMarking();
    terminal.moveMark(MarkMotion::Top);
    terminal.moveMark(MarkMotion::Down, 2);
    terminal.rememberMark();
    terminal.search({u"ab"_s});
    while (terminal.searchOn()) {}
    QVERIFY(terminal.selectMatch(false));
    QCOMPARE(cursorOf(terminal), std::pair(1, 3));
    QVERIFY(terminal.selectMatch(false));
    QCOMPARE(cursorOf(terminal), std::pair(1, 0));
    terminal.returnMark();
    QCOMPARE(cursorOf(terminal), std::pair(2, 0));
    terminal.selectFromMark(MarkSelection::Characters);
    QVERIFY(terminal.selectMatch(true));
    QCOMPARE(terminal.selectedText(), u"end\na"_s);
    QVERIFY(terminal.selectMatch(true)); // Round at the end.
    QCOMPARE(cursorOf(terminal), std::pair(0, 0));
}

void TerminalTest::pointerMovesMark()
{
    Terminal terminal(screen(10, 3));
    terminal.write("one two\r\nthree");
    terminal.startMarking();
    terminal.selectFromMark(MarkSelection::Lines);
    terminal.pressSelection({45, 5}, 0, 0);
    terminal.releaseSelection();
    QCOMPARE(terminal.marking(), MarkSelection::None);
    QCOMPARE(cursorOf(terminal), std::pair(0, 4));
    terminal.pressSelection({1, 5}, 1'000, 0);
    terminal.dragSelection({19, 5});
    terminal.releaseSelection();
    QCOMPARE(terminal.marking(), MarkSelection::Characters);
    terminal.moveMark(MarkMotion::WordEnd);
    QCOMPARE(terminal.selectedText(), u"one"_s);
}

void TerminalTest::scrollsWhileSelecting()
{
    Terminal terminal(screen(10, 2));
    terminal.write("1\r\n2\r\n3\r\n4");
    terminal.pressSelection({9, 25}, 0, 1);
    terminal.dragSelection({1, 15});
    QCOMPARE(terminal.selectionScroll(), 0);
    terminal.dragSelection({1, -5});
    QCOMPARE(terminal.selectionScroll(), -1);
    terminal.scrollSelection({1, -5});
    terminal.scrollSelection({1, -5});
    QCOMPARE(terminal.frame().firstRow, 0);
    QCOMPARE(terminal.selectedText(), u"1\n2\n3\n4"_s);
    terminal.releaseSelection();
    QCOMPARE(terminal.selectionScroll(), 0);
}

void TerminalTest::identifiesCommandLine_data()
{
    QTest::addColumn<int>("columns");
    QTest::addColumn<int>("rows");
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<std::optional<CommandLine>>("expected");

    using Opt = std::optional<CommandLine>;
    QTest::newRow("without shell integration")
        << 20 << 4 << "$ git status"_ba << Opt{};
    QTest::newRow("prompt started before input start")
        << 20 << 4 << "\x1b]133;A\x07$ "_ba << Opt{};
    QTest::newRow("empty prompt")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07"_ba << Opt{CommandLine{u""_s, {2, 0}}};
    QTest::newRow("plain input")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07git status"_ba << Opt{CommandLine{u"git status"_s, {2, 0}}};
    QTest::newRow("cursor in middle")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07git status\x1b[6D"_ba << Opt{CommandLine{u"git "_s, {2, 0}}};
    QTest::newRow("trailing space before cursor")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07git "_ba << Opt{CommandLine{u"git "_s, {2, 0}}};
    QTest::newRow("erased spaces after cursor")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07git hi\b\b  \b\b"_ba << Opt{CommandLine{u"git "_s, {2, 0}}};
    QTest::newRow("wide characters and combining clusters")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07" "e\xcc\x81\xe4\xb8\xad\xf0\x9f\x9a\x80x\x1b[3D"_ba
        << Opt{CommandLine{u"e\u0301\u4e2d"_s, {2, 0}}};
    QTest::newRow("multi-line prompt")
        << 20 << 4 << "\x1b]133;A\x07user@host ~/work\r\n> \x1b]133;B\x07make -j8"_ba
        << Opt{CommandLine{u"make -j8"_s, {2, 1}}};
    QTest::newRow("multi-line prompt with empty input line")
        << 20 << 4 << "\x1b]133;A\x07user@host ~/work\r\n\x1b]133;B\x07ls"_ba
        << Opt{CommandLine{u"ls"_s, {0, 1}}};
    QTest::newRow("prompt ending at right edge")
        << 10 << 4 << "\x1b]133;A\x07" "0123456789\x1b]133;B\x07ls"_ba
        << Opt{CommandLine{u"ls"_s, {0, 1}}};
    QTest::newRow("wrapped command")
        << 10 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07" "0123456789abc"_ba
        << Opt{CommandLine{u"0123456789abc"_s, {2, 0}}};
    QTest::newRow("wrapped command with cursor on first row")
        << 10 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07" "0123456789abc\x1b[1;5H"_ba
        << Opt{CommandLine{u"01"_s, {2, 0}}};
    QTest::newRow("wrapped command at pending-wrap edge")
        << 10 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07" "01234567"_ba
        << Opt{CommandLine{u"01234567"_s, {2, 0}}};
    QTest::newRow("wide character wrapped across edge")
        << 10 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07" "abcdefg\xe4\xb8\xadx"_ba
        << Opt{CommandLine{u"abcdefg\u4e2dx"_s, {2, 0}}};
    QTest::newRow("multi-line command with continuation prompt")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07" "echo \\\r\n\x1b]133;P;k=c\x07> \x1b]133;B\x07hello"_ba
        << Opt{CommandLine{u"echo \\\nhello"_s, {2, 0}}};
    QTest::newRow("marked right prompt")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07\x1b]133;P;k=r\x07\x1b[15G[main]\x1b[3G\x1b]133;B\x07git "_ba
        << Opt{CommandLine{u"git "_s, {2, 0}}};
    QTest::newRow("unmarked right prompt")
        << 20 << 4 << "\x1b]133;A\x07% \x1b]133;B\x07\x1b[12C[main]\r\x1b[2Cgit "_ba
        << Opt{CommandLine{u"git "_s, {2, 0}}};
    QTest::newRow("shell completion menu below cursor excluded")
        << 20 << 4 << "\x1b]133;A\x07% \x1b]133;B\x07git ch\r\ncheckout  cherry\x1b[1;9H"_ba
        << Opt{CommandLine{u"git ch"_s, {2, 0}}};
    QTest::newRow("zsh PS1-only 133;B redraw")
        << 20 << 4 << "\x1b]133;A\x07% \x1b]133;B\x07git st\r\x1b[K(new) % \x1b]133;B\x07git status"_ba
        << Opt{CommandLine{u"git status"_s, {8, 0}}};
    QTest::newRow("full 133;A and 133;B redraw")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07ls\r\x1b[K\x1b]133;A\x07[main]$ \x1b]133;B\x07ls -la"_ba
        << Opt{CommandLine{u"ls -la"_s, {8, 0}}};
    QTest::newRow("command running after 133;C")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07make\r\n\x1b]133;C\x07" "building"_ba << Opt{};
    QTest::newRow("command ended after 133;D before next prompt")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07make\r\n\x1b]133;C\x07ok\r\n\x1b]133;D;0\x07"_ba << Opt{};
    QTest::newRow("alternate screen")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07vim\x1b[?1049h\x1b]133;A\x07$ \x1b]133;B\x07inside"_ba << Opt{};
    QTest::newRow("leaves alternate screen while command still running")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07vim\r\n\x1b]133;C\x07\x1b[?1049h~\x1b[?1049l"_ba << Opt{};
    QTest::newRow("full reset clears prompt state")
        << 20 << 4 << "\x1b]133;A\x07$ \x1b]133;B\x07ls\x1b" "c$ ls"_ba << Opt{};
    QTest::newRow("start scrolled above viewport")
        << 20 << 2
        << "\x1b]133;A\x07$ \x1b]133;B\x07" "echo one\\\r\n\x1b]133;P;k=c\x07> \x1b]133;B\x07two\\\r\n\x1b]133;P;k=c\x07> \x1b]133;B\x07three"_ba
        << Opt{CommandLine{u"echo one\\\ntwo\\\nthree"_s, {2, -1}}};
}

void TerminalTest::identifiesCommandLine()
{
    QFETCH(int, columns);
    QFETCH(int, rows);
    QFETCH(QByteArray, output);
    QFETCH(std::optional<CommandLine>, expected);

    Terminal whole(screen(columns, rows));
    whole.write(output);
    QCOMPARE(whole.commandLine(), expected);

    Terminal bytewise(screen(columns, rows));
    for (const char byte : output)
        bytewise.write({&byte, 1});
    QCOMPARE(bytewise.commandLine(), expected);
}

void TerminalTest::identifiesManualCommandLine_data()
{
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<std::optional<CommandLine>>("expected");

    using Opt = std::optional<CommandLine>;
    QTest::newRow("plain row left of cursor")
        << "$ git status\x1b[4D"_ba << Opt{CommandLine{u"$ git st"_s, {0, 0}, false}};
    QTest::newRow("wide characters on second row")
        << "welcome\r\n> \xe4\xb8\xad\xe6\x96\x87x\b"_ba << Opt{CommandLine{u"> \u4e2d\u6587"_s, {0, 1}, false}};
    QTest::newRow("empty start of row")
        << "first\r\n"_ba << Opt{CommandLine{u""_s, {0, 1}, false}};
    QTest::newRow("integrated prompt stays integrated")
        << "\x1b]133;A\x07$ \x1b]133;B\x07git st"_ba << Opt{CommandLine{u"git st"_s, {2, 0}, true}};
    QTest::newRow("integrated command running refuses manual fallback")
        << "\x1b]133;A\x07$ \x1b]133;B\x07sudo -s\r\n\x1b]133;C\x07Password: "_ba << Opt{};
    QTest::newRow("integrated prompt before 133;B refuses manual fallback")
        << "\x1b]133;A\x07$ "_ba << Opt{};
    QTest::newRow("alternate screen refuses manual fallback")
        << "\x1b[?1049hvim"_ba << Opt{};
    QTest::newRow("alternate screen 133;B does not leak after leaving it")
        << "\x1b]133;A\x07$ \x1b]133;B\x07vim\r\n\x1b]133;C\x07\x1b[?1049h\x1b]133;A\x07$ \x1b]133;B\x07inside\x1b[?1049l"_ba << Opt{};
    QTest::newRow("full reset allows manual fallback again")
        << "\x1b]133;A\x07$ \x1b]133;B\x07make\r\n\x1b]133;C\x07\x1b" "c$ ls"_ba
        << Opt{CommandLine{u"$ ls"_s, {0, 0}, false}};
}

void TerminalTest::identifiesManualCommandLine()
{
    QFETCH(QByteArray, output);
    QFETCH(std::optional<CommandLine>, expected);

    Terminal terminal(screen(20, 4));
    terminal.write(output);
    QCOMPARE(terminal.commandLine(true), expected);
}

void TerminalTest::readsCommandLineAfterCursorAndPromptText()
{
    // Integrated prompt with cursor inside a word reads the suffix right of cursor and the prompt text.
    {
        Terminal terminal(screen(20, 4));
        terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07git status\x1b[4D");
        QCOMPARE(terminal.commandLine(false), (CommandLine{u"git st"_s, {2, 0}, true}));
        QCOMPARE(terminal.commandLineAfterCursor(false), u"atus"_s);
        QCOMPARE(terminal.promptText(false), u"$ "_s);
    }

    // Cursor before whitespace preserves leading spaces right of cursor.
    {
        Terminal terminal(screen(20, 4));
        terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07git  foo\x1b[5D");
        QCOMPARE(terminal.commandLineAfterCursor(false), u"  foo"_s);
    }

    // Marked right prompt (RPROMPT) is excluded from text after cursor.
    {
        Terminal terminal(screen(20, 4));
        terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07\x1b]133;P;k=r\x07\x1b[15G[main]\x1b[3G\x1b]133;B\x07git st");
        QCOMPARE(terminal.commandLineAfterCursor(false), QString());
    }

    // Wrapped input keeps reading across wrapped rows right of cursor.
    {
        Terminal terminal(screen(10, 4));
        terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07" "0123456789ab\x1b[1;7H");
        QCOMPARE(terminal.commandLine(false), (CommandLine{u"0123"_s, {2, 0}, true}));
        QCOMPARE(terminal.commandLineAfterCursor(false), u"456789ab"_s);
    }

    // Manual mode reads prompt text and suffix right of cursor on the current row.
    {
        Terminal terminal(screen(40, 4));
        terminal.write("[sudo] password for dev: ");
        QCOMPARE(terminal.promptText(true), u"[sudo] password for dev: "_s);
        QCOMPARE(terminal.commandLineAfterCursor(true), QString());
    }
    {
        Terminal terminal(screen(40, 4));
        terminal.write("$ git status\x1b[4D");
        QCOMPARE(terminal.commandLineAfterCursor(true), u"atus"_s);
    }
}

void TerminalTest::commandLineFollowsResize_data()
{
    QTest::addColumn<int>("initialColumns");
    QTest::addColumn<QByteArray>("beforeResize");
    QTest::addColumn<int>("resizedColumns");
    QTest::addColumn<QByteArray>("afterResize");
    QTest::addColumn<std::optional<CommandLine>>("expected");

    using Opt = std::optional<CommandLine>;
    QTest::newRow("narrowing wraps prompt and input")
        << 20 << "\x1b]133;A\x07user@host:~/proj$ \x1b]133;B\x07git status"_ba
        << 10 << QByteArray() << Opt{CommandLine{u"git status"_s, {8, 1}}};
    QTest::newRow("narrowing empty prompt keeps start aligned")
        << 20 << "\x1b]133;A\x07user@host:~/proj$ \x1b]133;B\x07"_ba
        << 10 << "ls"_ba << Opt{CommandLine{u"ls"_s, {8, 1}}};
    QTest::newRow("widening unwraps wrapped command")
        << 10 << "\x1b]133;A\x07$ \x1b]133;B\x07" "0123456789ab"_ba
        << 20 << QByteArray() << Opt{CommandLine{u"0123456789ab"_s, {2, 0}}};
    QTest::newRow("widening right-edge prompt unwraps onto same row")
        << 10 << "\x1b]133;A\x07" "0123456789\x1b]133;B\x07ls"_ba
        << 20 << QByteArray() << Opt{CommandLine{u"ls"_s, {10, 0}}};
    QTest::newRow("resize followed by SIGWINCH prompt redraw")
        << 20 << "\x1b]133;A\x07user@host$ \x1b]133;B\x07git st"_ba
        << 12 << "\r\x1b[A\x1b[Jshort$ \x1b]133;B\x07git st"_ba
        << Opt{CommandLine{u"git st"_s, {7, 0}}};
}

void TerminalTest::commandLineFollowsResize()
{
    QFETCH(int, initialColumns);
    QFETCH(QByteArray, beforeResize);
    QFETCH(int, resizedColumns);
    QFETCH(QByteArray, afterResize);
    QFETCH(std::optional<CommandLine>, expected);

    Terminal terminal(screen(initialColumns, 4));
    terminal.write(beforeResize);
    terminal.resize({resizedColumns, 4, 10, 20});
    if (!afterResize.isEmpty())
        terminal.write(afterResize);
    QCOMPARE(terminal.commandLine(), expected);
}

void TerminalTest::hidesCommandLineWhileMarkingSelectingOrReset()
{
    Terminal terminal(screen(20, 3));
    terminal.write("old 1\r\nold 2\r\nold 3\r\n\x1b]133;A\x07$ \x1b]133;B\x07git status");
    QCOMPARE(terminal.commandLine(), (CommandLine{u"git status"_s, {2, 2}}));

    terminal.scroll(-1);
    QCOMPARE(terminal.commandLine(), (CommandLine{u"git status"_s, {2, 3}}));
    terminal.scrollToBottom();

    // Pointer press hides the command line until release; an active selection hides it until cleared.
    terminal.pressSelection({5, 5}, 0, 0);
    QCOMPARE(terminal.commandLine(), std::nullopt);
    QCOMPARE(terminal.commandLine(true), std::nullopt);
    terminal.releaseSelection();
    QCOMPARE(terminal.commandLine(), (CommandLine{u"git status"_s, {2, 2}}));

    terminal.pressSelection({1, 5}, 1'000, 0);
    terminal.dragSelection({30, 5});
    terminal.releaseSelection();
    QVERIFY(terminal.hasSelection());
    QCOMPARE(terminal.commandLine(), std::nullopt);
    QCOMPARE(terminal.commandLine(true), std::nullopt);
    terminal.clearSelection();
    QCOMPARE(terminal.commandLine(), (CommandLine{u"git status"_s, {2, 2}}));

    terminal.startMarking();
    QCOMPARE(terminal.commandLine(), std::nullopt);
    terminal.stopMarking();
    QCOMPARE(terminal.commandLine(), (CommandLine{u"git status"_s, {2, 2}}));

    terminal.clearCommandLine();
    QCOMPARE(terminal.commandLine(), std::nullopt);
    QCOMPARE(terminal.commandLine(true), (CommandLine{u"$ git status"_s, {0, 2}, false}));

    terminal.write("\r\n\x1b]133;A\x07$ \x1b]133;B\x07pwd");
    QVERIFY(terminal.commandLine().has_value());
    terminal.leaveProgram();
    QCOMPARE(terminal.commandLine(), std::nullopt);

    terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07pwd");
    QVERIFY(terminal.commandLine().has_value());
    terminal.reset();
    QCOMPARE(terminal.commandLine(), std::nullopt);
}

void TerminalTest::reportsLocalEchoMode()
{
    Terminal terminal(screen(20, 4));
    QVERIFY(!terminal.localEcho());
    terminal.write("\x1b[12l"); // SRM reset: local echo on.
    QVERIFY(terminal.localEcho());
    terminal.write("\x1b[12h"); // SRM set: local echo off.
    QVERIFY(!terminal.localEcho());
    terminal.write("\x1b[12l");
    QVERIFY(terminal.localEcho());
    terminal.reset();
    QVERIFY(!terminal.localEcho());
}

void TerminalTest::readsCursorRowDuringRunningCommandAndHidesInModalStates()
{
    Terminal terminal(screen(40, 4));
    terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07sudo ls\r\n\x1b]133;C\x07[sudo] password for dev: ");
    QCOMPARE(terminal.commandLine(false), std::nullopt);
    QCOMPARE(terminal.cursorRowLine(), (CommandLine{u"[sudo] password for dev: "_s, {0, 1}, false}));
    QCOMPARE(terminal.cursorRowAfterCursor(), QString());

    // Moving cursor left exposes trailing text on the cursor row.
    terminal.write("ab\x1b[2D");
    QCOMPARE(terminal.cursorRowLine(), (CommandLine{u"[sudo] password for dev: "_s, {0, 1}, false}));
    QCOMPARE(terminal.cursorRowAfterCursor(), u"ab"_s);

    // Selection, mark mode and alternate screen all suppress cursorRowLine().
    terminal.pressSelection({1, 5}, 1'000, 0);
    terminal.dragSelection({30, 5});
    terminal.releaseSelection();
    QCOMPARE(terminal.cursorRowLine(), std::nullopt);
    QCOMPARE(terminal.cursorRowAfterCursor(), QString());
    terminal.clearSelection();

    terminal.startMarking();
    QCOMPARE(terminal.cursorRowLine(), std::nullopt);
    QCOMPARE(terminal.cursorRowAfterCursor(), QString());
    terminal.stopMarking();

    terminal.write("\x1b[?1049hPassword: ");
    QCOMPARE(terminal.cursorRowLine(), std::nullopt);
    QCOMPARE(terminal.cursorRowAfterCursor(), QString());
    terminal.write("\x1b[?1049l");
    QVERIFY(terminal.cursorRowLine().has_value());
}

void TerminalTest::capturesExecutedCommandLine_data()
{
    QTest::addColumn<int>("columns");
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<QString>("expected");

    QTest::newRow("single-line command with echoed newline and trailing spaces")
        << 20 << "\x1b]133;A\x07$ \x1b]133;B\x07git status   \r\n\x1b]133;C\x07"_ba
        << u"git status"_s;
    QTest::newRow("wrapped command")
        << 10 << "\x1b]133;A\x07$ \x1b]133;B\x07" "echo hello world\r\n\x1b]133;C\x07"_ba
        << u"echo hello world"_s;
    QTest::newRow("multi-line command with continuation prompt")
        << 20 << "\x1b]133;A\x07$ \x1b]133;B\x07" "for x in a b; do\r\n\x1b]133;P;k=c\x07> \x1b]133;B\x07  echo $x\r\n\x1b]133;P;k=c\x07> \x1b]133;B\x07" "done\r\n\x1b]133;C\x07"_ba
        << u"for x in a b; do\n  echo $x\ndone"_s;
    QTest::newRow("right prompt excluded on execution")
        << 20 << "\x1b]133;A\x07% \x1b]133;B\x07\x1b[12C[main]\r\x1b[2Cls -la\r\n\x1b]133;C\x07"_ba
        << u"ls -la"_s;
    QTest::newRow("explicit cmdline_url overrides screen")
        << 20 << "\x1b]133;A\x07$ \x1b]133;B\x07shown\r\n\x1b]133;C;cmdline_url=git%20diff\x07"_ba
        << u"git diff"_s;
}

void TerminalTest::capturesExecutedCommandLine()
{
    QFETCH(int, columns);
    QFETCH(QByteArray, output);
    QFETCH(QString, expected);

    QString captured;
    Events events;
    events.commandMark = [&](const CommandMark& mark) {
        if (mark.kind == CommandMark::Kind::OutputStart)
            captured = mark.commandLine;
    };
    Terminal terminal(screen(columns, 5), events);
    terminal.write(output);
    QCOMPARE(captured, expected);
}

void TerminalTest::tellsWhereACommandWrote_data()
{
    QTest::addColumn<QByteArray>("start"); // Up to the start of the output.
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<QByteArray>("end");
    QTest::addColumn<QStringList>("lines");

    const QByteArray prompt = "\x1b]133;A\x07$ \x1b]133;B\x07run";
    const QByteArray end = "\x1b]133;D;0\x07\x1b]133;A\x07$ ";
    QTest::newRow("whole lines") << prompt + "\r\n\x1b]133;C\x07" << "one\r\ntwo\r\n"_ba << end << QStringList{u"one"_s, u"two"_s};
    QTest::newRow("nothing") << prompt + "\r\n\x1b]133;C\x07" << ""_ba << end << QStringList();
    QTest::newRow("a line that is not finished") << prompt + "\r\n\x1b]133;C\x07" << "one\r\ntw"_ba << end << QStringList{u"one"_s, u"tw"_s};
    QTest::newRow("started in the row of the command") << prompt + "\x1b]133;C\x07" << "\r\none\r\n"_ba << end << QStringList{u"one"_s};
    QTest::newRow("up to the last column") << prompt + "\r\n\x1b]133;C\x07" << "0123456789"_ba << end << QStringList{u"0123456789"_s};
    QTest::newRow("partly in history") << prompt + "\r\n\x1b]133;C\x07" << "1\r\n2\r\n3\r\n4\r\n5\r\n"_ba << end
                                       << QStringList{u"1"_s, u"2"_s, u"3"_s, u"4"_s, u"5"_s};
    QTest::newRow("end not told") << prompt + "\r\n\x1b]133;C\x07" << "one\r\n"_ba << "\x1b]133;A\x07$ "_ba << QStringList{u"one"_s};
}

void TerminalTest::tellsWhereACommandWrote()
{
    QFETCH(const QByteArray, start);
    QFETCH(const QByteArray, output);
    QFETCH(const QByteArray, end);
    QFETCH(const QStringList, lines);

    QList<CommandMark> marks;
    Events events;
    events.commandMark = [&](const CommandMark& mark) {
        if (mark.output)
            marks.append(mark);
    };
    Terminal terminal(screen(10, 4), events);
    terminal.write(start + output + end);
    QCOMPARE(marks.size(), lines.isEmpty() ? 0 : 1);
    if (!lines.isEmpty()) {
        const auto relative = terminal.rowsNow(*marks.constFirst().output);
        QVERIFY(relative.has_value());
        QCOMPARE(terminal.rowTexts(relative->from, relative->to), lines);
    }
}

void TerminalTest::readsRowsThatKeepTheirNumber()
{
    Terminal terminal(screen(10, 4));
    terminal.write("first\r\none two three\r\n");
    const qint64 first = terminal.numberOfRow(0);
    terminal.write(QByteArray("more\r\n").repeated(20));
    QCOMPARE(terminal.numberOfRow(0), first + 20);
    const auto rows = terminal.rowsNow({first, first + 2});
    QVERIFY(rows.has_value());
    QCOMPARE(terminal.textOfRows(rows->from, rows->to), u"first\none two three"_s); // The edge is no end of a line.
}

void TerminalTest::readsOutputWhileTheCommandRuns()
{
    Terminal terminal(screen(20, 4));
    terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07run");
    QVERIFY(!terminal.outputSoFar());
    terminal.write("\r\n\x1b]133;C\x07one\r\ntw");
    const auto rows = terminal.rowsNow(terminal.outputSoFar().value());
    QVERIFY(rows.has_value());
    QCOMPARE(terminal.textOfRows(rows->from, rows->to), u"one\ntw"_s);
    terminal.write("o\r\n\x1b]133;D;0\x07");
    QVERIFY(!terminal.outputSoFar());
}

void TerminalTest::tracksCommandOutputAcrossScrollingAndEviction()
{
    Options options = screen(20, 4);
    options.historyLines = 200;
    CommandMark::LineRange output;
    Events events;
    events.commandMark = [&](const CommandMark& mark) { output = mark.output.value_or(output); };
    Terminal terminal(options, events);
    const auto run = [&](const QByteArray& lines) {
        terminal.write("\x1b]133;A\x07$ \x1b]133;B\x07run\r\n\x1b]133;C\x07" + lines + "\x1b]133;D;0\x07");
        return output;
    };
    const auto textOf = [&](const CommandMark::LineRange& of) {
        const auto rows = terminal.rowsNow(of);
        return rows ? terminal.rowTexts(rows->from, rows->to) : QStringList();
    };
    const QStringList written{u"one"_s, u"two"_s};

    const auto first = run("one\r\ntwo\r\n");
    (void)terminal.numberOfRow(0); // Reading screen row 0 must not lower the next number after eviction.
    const auto second = run(QByteArray("more\r\n").repeated(30));
    (void)terminal.numberOfRow(0);
    QCOMPARE(textOf(first), written);
    QCOMPARE(textOf(second), QStringList(30, u"more"_s));
    terminal.resize({20, 8, 10, 20});
    QCOMPARE(textOf(first), written);
    terminal.write("\x1b[?1049h");
    QCOMPARE(textOf(first), QStringList());
    terminal.write("\x1b[?1049l");
    QCOMPARE(textOf(first), written);

    terminal.write(QByteArray("more\r\n").repeated(6000)); // The oldest go many at a time.
    QCOMPARE(textOf(first), QStringList());
    const auto third = run("one\r\n");
    QCOMPARE(textOf(third), QStringList{u"one"_s});
    QCOMPARE(textOf(first), QStringList());
    terminal.clear();
    QCOMPARE(textOf(third), QStringList());
    const auto fourth = run("one\r\n");
    terminal.resize({30, 8, 10, 20}); // Lines may take fewer rows.
    QCOMPARE(textOf(fourth), QStringList());
    const auto fifth = run("one\r\n");
    terminal.write("\x1b[3J\x1b[2J");
    QVERIFY(!textOf(fifth).contains(u"$ run"_s));
    const auto sixth = run("one\r\n");
    terminal.reset();
    QCOMPARE(textOf(sixth), QStringList());
}

void TerminalTest::clearsAllButTheRowOfTheCursor()
{
    Terminal terminal(screen(10, 4), {});
    terminal.write("1\r\n2\r\n3\r\n4\r\n5\r\n6\r\n$ ab\r\n7\x1b[3;4H"); // In front of the b.
    QVERIFY(terminal.bufferSize().historyRows > 0);
    terminal.clear();
    QCOMPARE(terminal.bufferSize().historyRows, 0);
    QCOMPARE(screenText(terminal), (QStringList{u"$ ab"_s, {}, {}, {}}));
    QCOMPARE(terminal.cursor().row, 0);
    QCOMPARE(terminal.cursor().column, 3);

    // It belongs to the program.
    terminal.write("\x1b[?1049h\x1b[Hone\r\ntwo");
    terminal.clear();
    QCOMPARE(screenText(terminal), (QStringList{u"one"_s, u"two"_s, {}, {}}));
}

void TerminalTest::readsUpToAMatch()
{
    Events events;
    events.typed = [](QByteArrayView) {};
    Terminal terminal(screen(10, 4), events);
    const auto read = [&](const QString& pattern, bool again = false) {
        const auto matches = terminal.readTo({QRegularExpression(pattern)}, again);
        return matches.isEmpty() ? QString() : matches.first().line;
    };
    terminal.write("ready\r\nready 2\r\n");
    QCOMPARE(read(u"ready"_s), u"ready"_s);
    QCOMPARE(read(u"ready"_s), u"ready 2"_s); // Not the first again.
    QCOMPARE(read(u"ready"_s), QString());

    // Also what the program has not finished, or what goes on in the next row.
    terminal.write("a long line: Name? ");
    QCOMPARE(read(u"^a.*Name\\?$"_s), u"a long line: Name?"_s);
    terminal.write("\r\nAge? ");
    QCOMPARE(read(u"Age\\? $"_s), u"Age?"_s); // As the program wrote it.

    // What came before the input is no answer to it.
    terminal.write("done\r\n");
    terminal.sendText(u"go"_s);
    QCOMPARE(read(u"done"_s, true), QString());
    terminal.write("one\r\ndone\r\ntwo\r\n");
    QCOMPARE(read(u"three"_s), QString());
    QCOMPARE(read(u"done"_s), QString()); // Looked at already.
    QCOMPARE(read(u"done"_s, true), u"done"_s);
}

void TerminalTest::sharesTerminalBetweenThreads()
{
    Options options = screen(20, 5);
    SharedTerminal shared(options);
    int announced = 0;
    connect(&shared, &SharedTerminal::changed, this, [&] { ++announced; });
    QThreadPool pool;
    pool.start([&] {
        for (int i = 0; i < 200; ++i)
            shared.write(QByteArray("line\r\n").repeated(1000));
        shared.write("end");
    });
    QTRY_VERIFY(rowText(shared.takeFrame(), 4) == u"end"_s);
    pool.waitForDone();
    QCoreApplication::processEvents();
    // However much arrives, there is one announcement for each frame taken.
    (void)shared.takeFrame();
    announced = 0;
    shared.write("a");
    shared.write("b");
    QCOMPARE(announced, 1);
    (void)shared.takeFrame();
    shared.write("c");
    QCOMPARE(announced, 2);
}

void TerminalTest::keepsQuietHistorySmall()
{
    SharedTerminal shared(screen(20, 5));
    const auto memory = [&] { return shared.access([](const Terminal& terminal) { return terminal.memoryBytes(); }); };
    for (int i = 0; i < 9000; ++i)
        shared.write("line " + QByteArray::number(i) + "\r\n");
    const qsizetype before = memory();
    QTRY_VERIFY(memory() < before / 2);
    // Nothing is lost by it, and what has been read is made small again.
    shared.access([](Terminal& terminal) { terminal.scrollToRow(0); });
    shared.notifyChanged();
    QCOMPARE(rowText(shared.takeFrame(), 0), u"line 0"_s);
    const qsizetype looking = memory();
    shared.access([](Terminal& terminal) { terminal.scrollToBottom(); });
    shared.notifyChanged();
    QTRY_VERIFY(memory() < looking);
}

void TerminalTest::handlesRowBelowViewport()
{
    Terminal terminal(screen(10, 3));
    terminal.setHighlights({{QRegularExpression(u"match\\d+"_s), 0xff112233, 0xff445566}});
    terminal.write("row0\r\n"
                   "row1\r\n"
                   "1234567mat"
                   "ch3 tail\r\n"
                   "match4 end\r\n"
                   "row5");

    // Highlight crosses the wrap boundary into rowBelow.
    terminal.scrollToRow(0);
    const Frame wrapped = terminal.frame();
    QVERIFY(wrapped.rowBelow);
    QCOMPARE(wrapped.rows.at(2)->cells.at(7).foreground, 0xff112233u);
    QCOMPARE(wrapped.rowBelow->cells.at(0).foreground, 0xff112233u);
    QCOMPARE(wrapped.rowBelow->cells.at(2).background, 0xff445566u);
    QCOMPARE(wrapped.rowBelow->cells.at(4).foreground, 0u);

    // Search match and highlight both apply to rowBelow.
    terminal.scrollToRow(1);
    terminal.search({u"match4"_s});
    while (terminal.searchOn()) {}
    const Frame shown = terminal.frame();
    QVERIFY(shown.rowBelow);
    QCOMPARE(shown.rowBelow->matches, (QList<Match>{{0, 5, false}}));
    QCOMPARE(shown.rowBelow->cells.at(0).background, 0xff445566u);

    // Without a pixel shift, rowBelow is hidden and pointer selection stays on the last viewport row.
    terminal.pressSelection({1, 65}, 0, 1);
    terminal.dragSelection({59, 65});
    terminal.releaseSelection();
    QCOMPARE(terminal.selectedText(), u"ch3 ta"_s);

    // With a pixel shift, rowBelow is exposed and selectable without false downward autoscroll.
    terminal.pressSelection({1, 65}, 1'000'000'000, 1, 10);
    terminal.dragSelection({59, 65}, false, 10);
    QCOMPARE(terminal.selectionScroll(), 0);
    terminal.releaseSelection();
    QCOMPARE(terminal.selectedText(), u"match4"_s);

    // Downward autoscroll with a shift still finishes cleanly when rowBelow disappears at the bottom.
    terminal.pressSelection({1, 25}, 2'000'000'000, 1, 10);
    terminal.dragSelection({59, 75}, false, 10);
    QCOMPARE(terminal.selectionScroll(), 1);
    terminal.scrollSelection({59, 75}, false, 10);
    terminal.scrollSelection({59, 75}, false, 10);
    terminal.releaseSelection();
    QCOMPARE(terminal.frame().firstRow, 3);
    QVERIFY(terminal.selectedText().endsWith(u"row5"_s));

    // Clicking the exposed rowBelow in marking mode places the mark cursor there.
    terminal.scrollToRow(1);
    terminal.startMarking();
    terminal.pressSelection({25, 65}, 3'000'000'000, 0, 10);
    terminal.releaseSelection();
    const Cursor mark = terminal.frame().cursor;
    QVERIFY(mark.visible);
    QCOMPARE(mark.row, 3);
    QCOMPARE(mark.column, 2);
}

void TerminalTest::separatesWordsByChosenCharacters()
{
    constexpr qint64 interval = 500'000'000;
    Terminal terminal(screen(30, 3));
    terminal.write("foo-bar:baz(qux)|end   ");

    const auto doubleClick = [&](int column, qint64 atNs) {
        const QPointF spot(column * 10 + 5, 5);
        terminal.pressSelection(spot, atNs, interval);
        terminal.releaseSelection();
        terminal.pressSelection(spot, atNs + interval / 2, interval);
        terminal.releaseSelection();
        return terminal.selectedText();
    };

    // By default, VS Code's wordSeparators break at '(' and '|' but not '-' or ':'.
    QCOMPARE(doubleClick(5, 0), u"foo-bar:baz"_s);
    QCOMPARE(doubleClick(13, 2 * interval), u"qux"_s);

    // Custom separators replace the punctuation set while blanks always separate words.
    terminal.setWordSeparators(u"-:"_s);
    QCOMPARE(doubleClick(5, 4 * interval), u"bar"_s);
    QCOMPARE(doubleClick(13, 6 * interval), u"baz(qux)|end"_s);
    terminal.setWordSeparators({});
    QCOMPARE(doubleClick(5, 8 * interval), u"foo-bar:baz(qux)|end"_s);

    // selectWordAt selects a word, preserves an existing selection covering the point, and ignores blanks.
    terminal.setWordSeparators(defaultWordSeparators);
    terminal.clearSelection();
    QVERIFY(terminal.selectWordAt({135, 5}));
    QCOMPARE(terminal.selectedText(), u"qux"_s);
    terminal.selectAll();
    QCOMPARE(terminal.selectedText(), u"foo-bar:baz(qux)|end"_s);
    QVERIFY(!terminal.selectWordAt({15, 5}));
    QCOMPARE(terminal.selectedText(), u"foo-bar:baz(qux)|end"_s);
    QVERIFY(!terminal.selectWordAt({255, 5}));
    QVERIFY(!terminal.hasSelection());
}

void TerminalTest::movesCursorToClickedCommandCell_data()
{
    QTest::addColumn<int>("columns");
    QTest::addColumn<QByteArray>("output");
    QTest::addColumn<int>("clickColumn");
    QTest::addColumn<int>("clickRow");
    QTest::addColumn<bool>("expectedMoved");
    QTest::addColumn<QByteArray>("expectedSent");

    QTest::newRow("integrated left of cursor")
        << 20 << "\x1b]133;A\x07$ \x1b]133;B\x07" "abcdef"_ba << 3 << 0 << true << QByteArray("\x1b[D").repeated(5);
    QTest::newRow("integrated right of cursor")
        << 20 << "\x1b]133;A\x07$ \x1b]133;B\x07" "abcdef\x1b[4D"_ba << 9 << 0 << true << QByteArray("\x1b[C").repeated(4);
    QTest::newRow("wide characters count as one arrow each")
        << 20 << "\x1b]133;A\x07$ \x1b]133;B\x07" "a\xe4\xb8\xad\xe6\x96\x87" "b"_ba << 3 << 0 << true
        << QByteArray("\x1b[D").repeated(3);
    QTest::newRow("wrapped command across rows")
        << 10 << "\x1b]133;A\x07$ \x1b]133;B\x07" "0123456789ab"_ba << 4 << 0 << true << QByteArray("\x1b[D").repeated(10);
    QTest::newRow("ignores click inside prompt")
        << 20 << "\x1b]133;A\x07$ \x1b]133;B\x07" "abcdef"_ba << 0 << 0 << false << QByteArray();
    QTest::newRow("ignores click while command is running")
        << 20 << "\x1b]133;A\x07$ \x1b]133;B\x07" "make\r\n\x1b]133;C\x07" "building"_ba << 2 << 1 << false << QByteArray();
    QTest::newRow("ignores alternate screen")
        << 20 << "\x1b[?1049h$ abcdef"_ba << 2 << 0 << false << QByteArray();
    QTest::newRow("application cursor mode")
        << 20 << "\x1b[?1h\x1b]133;A\x07$ \x1b]133;B\x07" "abcd"_ba << 4 << 0 << true << "\x1bOD\x1bOD"_ba;
    QTest::newRow("win32 input mode press and release")
        << 20 << "\x1b[?9001h\x1b]133;A\x07$ \x1b]133;B\x07" "ab"_ba << 2 << 0 << true
        << "\x1b[37;75;0;1;256;1_\x1b[37;75;0;0;256;1_\x1b[37;75;0;1;256;1_\x1b[37;75;0;0;256;1_"_ba;
    QTest::newRow("without shell integration moves on cursor row")
        << 20 << "earlier\r\n$ abcdef"_ba << 4 << 1 << true << QByteArray("\x1b[D").repeated(4);
    QTest::newRow("without shell integration ignores other rows")
        << 20 << "earlier\r\n$ abcdef"_ba << 2 << 0 << false << QByteArray();
}

void TerminalTest::movesCursorToClickedCommandCell()
{
    QFETCH(int, columns);
    QFETCH(QByteArray, output);
    QFETCH(int, clickColumn);
    QFETCH(int, clickRow);
    QFETCH(bool, expectedMoved);
    QFETCH(QByteArray, expectedSent);

    QByteArray sent;
    Events events;
    events.typed = [&](QByteArrayView bytes) { sent.append(bytes); };
    Terminal terminal(screen(columns, 4), events);
    terminal.write(output);
    const QPointF spot(clickColumn * 10 + 5, clickRow * 20 + 5);
    QCOMPARE(terminal.moveCursorTo(spot), expectedMoved);
    QCOMPARE(sent, expectedSent);
}

void TerminalTest::tellsCtrlAltFromAltGr()
{
    QByteArray sent;
    Events events;
    events.typed = [&](QByteArrayView bytes) { sent.append(bytes); };
    const KeyInput altGr = press(Qt::Key_At, Qt::ControlModifier | Qt::AltModifier, u"@"_s, 0x10, 0x51);
    KeyInput ctrlAlt = altGr;
    ctrlAlt.isCtrlAlt = true;

    {
        Terminal terminal(screen(20, 3), events);
        terminal.sendKey(altGr);
        QCOMPARE(sent, "@"_ba);
        sent.clear();
        terminal.sendKey(ctrlAlt);
        QCOMPARE(sent, "\x1b\x11"_ba);
    }

    // The Kitty protocol names the key and the modifiers.
    {
        sent.clear();
        Terminal terminal(screen(20, 3), events);
        terminal.write("\x1b[>1u");
        terminal.sendKey(altGr);
        QCOMPARE(sent, "@"_ba);
        sent.clear();
        terminal.sendKey(ctrlAlt);
        QCOMPARE(sent, "\x1b[113;7u"_ba);
    }

    // The records of the Windows console.
    {
        sent.clear();
        Terminal terminal(screen(20, 3), events);
        terminal.write("\x1b[?9001h");
        terminal.sendKey(altGr);
        QCOMPARE(sent, "\x1b[81;16;64;1;10;1_"_ba);
        sent.clear();
        terminal.sendKey(ctrlAlt);
        QCOMPARE(sent, "\x1b[81;16;0;1;10;1_"_ba);
    }
}

void TerminalTest::scrollsToBottomOnOutputWhenAsked()
{
    Terminal terminal(screen(10, 2));
    terminal.write("1\r\n2\r\n3\r\n4");
    terminal.scroll(-2);
    QCOMPARE(screenText(terminal), (QStringList{u"1"_s, u"2"_s}));

    // Off by default: new output leaves the history view untouched.
    terminal.write("\r\n5");
    QCOMPARE(screenText(terminal), (QStringList{u"1"_s, u"2"_s}));

    // Enabled: new output jumps back to the bottom, except while selecting or marking.
    terminal.setScrollOnOutput(true);
    terminal.write("\r\n6");
    QCOMPARE(screenText(terminal), (QStringList{u"5"_s, u"6"_s}));

    terminal.scroll(-3);
    QCOMPARE(screenText(terminal), (QStringList{u"2"_s, u"3"_s}));
    terminal.pressSelection({5, 5}, 0, 500'000'000);
    terminal.dragSelection({25, 5});
    terminal.write("\r\n7");
    QCOMPARE(screenText(terminal), (QStringList{u"2"_s, u"3"_s}));
    terminal.releaseSelection();
    terminal.clearSelection();
    terminal.write("\r\n8");
    QCOMPARE(screenText(terminal), (QStringList{u"7"_s, u"8"_s}));

    terminal.scroll(-3);
    terminal.startMarking();
    const QStringList whileMarking = screenText(terminal);
    terminal.write("\r\n9");
    QCOMPARE(screenText(terminal), whileMarking);
}

QTEST_GUILESS_MAIN(TerminalTest)
#include "terminal_test.moc"
