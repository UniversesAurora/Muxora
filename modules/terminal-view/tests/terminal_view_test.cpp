#include "terminal_node.hpp"

#include <terminal_view/image.hpp>
#include <terminal_view/terminal_view.hpp>

#include <QInputMethodEvent>
#include <QQuickWindow>
#include <QtTest>
#include <cmath>
#include <private/qquickitem_p.h>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace Qt::StringLiterals;
using namespace terminal_core;
using namespace terminal_view;

namespace {

constexpr QRgb paper = 0xff102030;
constexpr QRgb ink = 0xffe0d0c0;

} // namespace

class TerminalViewTest : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void fitsGridToItem();
    void drawsColors();
    void drawsText();
    void drawsWideAndColoredText();
    void drawsAccentsOnSpaces();
    void drawsAtAnyFontSize_data();
    void drawsAtAnyFontSize();
    void joinsLinesAndBlocks();
    void takesLinesFromTheFont();
    void drawsLigatures();
    void smoothsEdges_data();
    void smoothsEdges();
    void keepsRowsWhenScrolling();
    void outlivesAFullAtlas();
    void drawsCursor();
    void showsTheCursorAsTheUserWants();
    void keepsThickCursorWithinSmallCell_data();
    void keepsThickCursorWithinSmallCell();
    void bringsTheCursorToItsPlace_data();
    void bringsTheCursorToItsPlace();
    void keepsTextReadable();
    void spacesText();
    void blinksText();
    void drawsImages();
    void drawsAPictureBehindTheText_data();
    void drawsAPictureBehindTheText();
    void letsTheDesktopThroughTheBackground();
    void backgroundGoesFurtherThanTheText();
    void drawsSelection();
    void goesToWhatIsSearchedFor();
    void sendsKeys();
    void keepsInputWhileMarking();
    void selectsWithMouse();
    void unrelatedButtonReleaseDoesNotEndSelectionOrLinkOrProgramMouse();
    void ignoredOrUngrabbedMousePressDoesNotEmitClicked();
    void leavesMouseToProgram();
    void opensLinks();
    void scrollsWithWheel();
    void purePixelTouchpadScrollsAndPreservesFractions();
    void touchpadHorizontalRemainderDoesNotLeakAcrossModes();
    void standsBetweenTwoRows();
    void interactsWithHalfShownRowBelow();
    void showsComposedText();
    void dropsNodesWhenHidden();
    void showsOutputFromAnotherThread();
    void scalesWheelAndZoomsFont();
    void movesCursorOnAltClickAndKeepsAltDragBlockSelection();
    void hidesPointerWhileTypingAndFollowsMouseFocus();
    void typesWithAltGrWhenCtrlAltIsACombination();

private:
    void write(QByteArrayView bytes) { terminal_->write(bytes); }
    QImage picture();
    // Pixels of cells in the window's picture.
    QImage cells(const QImage& image, int column, int row, int columns = 1) const;
    static int count(const QImage& image, QRgb color);
    QPoint cellCenter(int column, int row) const;
    const terminal_view::detail::TerminalNode* node() const;

    QByteArray sent_;
    std::shared_ptr<SharedTerminal> terminal_;
    std::unique_ptr<QQuickWindow> window_;
    TerminalView* view_ = nullptr;
};

void TerminalViewTest::init()
{
    sent_.clear();
    Options options;
    options.colors.background = paper;
    options.colors.foreground = ink;
    options.imageBytes = 1024 * 1024;
    setImageDecoder(terminal_view::decodeImage);
    Events events;
    events.typed = events.reported = [this](QByteArrayView bytes) { sent_ += bytes; };
    terminal_ = std::make_shared<SharedTerminal>(options, events);
    window_ = std::make_unique<QQuickWindow>();
    window_->setColor(Qt::black);
    window_->resize(400, 200);
    view_ = new TerminalView(window_->contentItem());
    view_->setSize(QSizeF(400, 200));
    view_->setTerminal(terminal_);
    connect(view_, &TerminalView::wheelTurned, view_, [this](int rows) { view_->scrollBy(rows * view_->rowPixels()); });
    // The font for fixed widths is the user's to change, and these tests look at
    // what letters cover. This one is part of Windows, and at this size its stems
    // are wide enough to fill a whole pixel wherever they lie.
    QFont font(u"Consolas"_s);
    font.setPixelSize(24);
    view_->setFont(font);
    window_->show();
    QVERIFY(QTest::qWaitForWindowExposed(window_.get()));
}

void TerminalViewTest::cleanup()
{
    window_.reset();
    terminal_.reset();
}

QImage TerminalViewTest::picture()
{
    QCoreApplication::processEvents();
    return window_->grabWindow().convertToFormat(QImage::Format_RGB32);
}

QImage TerminalViewTest::cells(const QImage& image, int column, int row, int columns) const
{
    const QRectF area = view_->cellRectangle(column, row, columns);
    const qreal ratio = window_->effectiveDevicePixelRatio();
    return image.copy(qRound(area.x() * ratio), qRound(area.y() * ratio), qRound(area.width() * ratio),
                      qRound(area.height() * ratio));
}

int TerminalViewTest::count(const QImage& image, QRgb color)
{
    int found = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x)
            found += image.pixel(x, y) == color;
    }
    return found;
}

QPoint TerminalViewTest::cellCenter(int column, int row) const
{
    return view_->cellRectangle(column, row).center().toPoint();
}

const terminal_view::detail::TerminalNode* TerminalViewTest::node() const
{
    return static_cast<terminal_view::detail::TerminalNode*>(QQuickItemPrivate::get(view_)->paintNode);
}

void TerminalViewTest::fitsGridToItem()
{
    const qreal ratio = window_->effectiveDevicePixelRatio();
    const Size size = view_->gridSize();
    QCOMPARE(size.columns, int(400 * ratio / size.cellWidth));
    QCOMPARE(size.rows, int(200 * ratio / size.cellHeight));
    QCOMPARE(terminal_->takeFrame().columns, size.columns);

    QSignalSpy changes(view_, &TerminalView::gridSizeChanged);
    view_->setSize(QSizeF(200, 200));
    QCOMPARE(changes.count(), 1);
    QCOMPARE(view_->gridSize().columns, int(200 * ratio / size.cellWidth));
    // Less than a cell more changes nothing.
    view_->setSize(QSizeF(200, 200 + 0.4 / ratio));
    QCOMPARE(changes.count(), 1);
    QFont larger = view_->font();
    larger.setPixelSize(larger.pixelSize() * 2);
    view_->setFont(larger);
    QCOMPARE(changes.count(), 2);
    QVERIFY(view_->gridSize().cellWidth > size.cellWidth);
}

void TerminalViewTest::drawsColors()
{
    write("\x1b[?25l\x1b[48;2;200;10;20m  \x1b[0m \x1b[7m \x1b[0m\x1b[38;2;0;255;0m\x1b[7m ");
    const QImage image = picture();
    const auto whole = [&](int column, QRgb color) {
        const QImage cell = cells(image, column, 0);
        return count(cell, color) == cell.width() * cell.height();
    };
    QVERIFY(whole(0, 0xffc80a14));
    QVERIFY(whole(1, 0xffc80a14));
    QVERIFY(whole(2, paper));
    QVERIFY(whole(3, ink));
    QVERIFY(whole(4, 0xff00ff00));
    QCOMPARE(image.pixel(image.width() - 1, image.height() - 1), paper);
}

void TerminalViewTest::drawsText()
{
    write("\x1b[?25lH H\x1b[4m \x1b[0m\x1b[31mH\x1b[0m\x1b[8mH\x1b[0m\x1b[9m \x1b[0m\r\nH");
    const QImage image = picture();
    const QImage letter = cells(image, 0, 0);
    // Stems are at least a pixel wide, so some pixels have the full colour,
    // and nothing is smeared by drawing between pixels.
    QVERIFY(count(letter, ink) > letter.height() / 3);
    QCOMPARE(cells(image, 2, 0), letter);
    QCOMPARE(cells(image, 0, 1), letter);
    QVERIFY(count(cells(image, 3, 0), ink) >= letter.width());
    QVERIFY(count(cells(image, 4, 0), 0xffc50f1f) > letter.height() / 3);
    const auto empty = letter.width() * letter.height();
    QCOMPARE(count(cells(image, 1, 0), paper), empty);
    QCOMPARE(count(cells(image, 5, 0), paper), empty);
    QVERIFY(count(cells(image, 6, 0), ink) >= letter.width());
}

void TerminalViewTest::drawsWideAndColoredText()
{
    write("\x1b[?25l");
    write(u"中\U0001F600e\u0301"_s.toUtf8());
    const QImage image = picture();
    QVERIFY(count(cells(image, 0, 0), paper) < cells(image, 0, 0).sizeInBytes() / 4);
    QVERIFY(count(cells(image, 1, 0), paper) < cells(image, 1, 0).sizeInBytes() / 4);
    // The emoji keeps colours that are neither text nor background.
    const QImage emoji = cells(image, 2, 0, 2);
    int yellow = 0;
    for (int y = 0; y < emoji.height(); ++y) {
        for (int x = 0; x < emoji.width(); ++x) {
            const QColor color = emoji.pixelColor(x, y);
            yellow += color.red() > 200 && color.green() > 150 && color.blue() < 120;
        }
    }
    QVERIFY(yellow > emoji.width());
    write("\r\n\x1b[4Ce");
    QVERIFY(cells(picture(), 4, 1) != cells(image, 4, 0));
}

void TerminalViewTest::drawsAccentsOnSpaces()
{
    write(u"\x1b[?25l \u0301"_s.toUtf8());
    const QImage image = picture();
    const QImage cell = cells(image, 0, 0);
    // An accent may be too thin for a pixel of the full colour.
    QVERIFY(count(cell, paper) < cell.width() * cell.height());
    QCOMPARE(count(cells(image, 1, 0), paper), cell.width() * cell.height());
}

void TerminalViewTest::drawsAtAnyFontSize_data()
{
    QTest::addColumn<int>("pixels");
    QTest::newRow("a pixel") << 1;
    QTest::newRow("a letter larger than the first atlas") << 1500;
    QTest::newRow("a letter larger than any atlas") << 9000;
}

// However unreadable, it must neither hang nor write where it may not.
void TerminalViewTest::drawsAtAnyFontSize()
{
    QFETCH(int, pixels);
    QFont font = view_->font();
    font.setPixelSize(pixels);
    view_->setFont(font);
    write(u"\x1b[?25l\x1b[4:5m\u2588\u2588"_s.toUtf8());
    const QImage image = picture();
    if (pixels < 4000)
        QVERIFY(count(image, ink) > 0);
}

void TerminalViewTest::joinsLinesAndBlocks()
{
    write(u"\x1b[?25l\u2502\u2500\u2500\u2588\u2580\u2584\r\n\u2502 \u2591"_s.toUtf8());
    const QImage image = picture();
    const auto unbroken = [](const QImage& cells, bool vertical) {
        const int length = vertical ? cells.height() : cells.width();
        const int across = vertical ? cells.width() : cells.height();
        int lines = 0;
        for (int i = 0; i < across; ++i) {
            int inked = 0;
            for (int j = 0; j < length; ++j)
                inked += (vertical ? cells.pixel(i, j) : cells.pixel(j, i)) == ink;
            lines += inked == length;
        }
        return lines;
    };
    const QSize cell = cells(image, 0, 0).size();
    QVERIFY(unbroken(image.copy(0, 0, cell.width(), 2 * cell.height()), true) > 0);
    QVERIFY(unbroken(cells(image, 1, 0, 2), false) > 0);
    const int whole = cells(image, 3, 0).width() * cells(image, 3, 0).height();
    QCOMPARE(count(cells(image, 3, 0), ink), whole);
    QCOMPARE(count(cells(image, 4, 0), ink) + count(cells(image, 5, 0), ink), whole);
    // A quarter of the way from the paper to the ink, all over.
    QCOMPARE(count(cells(image, 2, 1), cells(image, 2, 1).pixel(0, 0)), whole);
    QVERIFY(cells(image, 2, 1).pixel(0, 0) != paper);
}

void TerminalViewTest::takesLinesFromTheFont()
{
    write(u"\x1b[?25l\u2591\u256d\u2588\u28ff\ue0b0"_s.toUtf8());
    const QImage own = picture();
    view_->setGlyphOptions({.builtin = false});
    // A font may happen to draw one of these alike, but not all of them.
    QVERIFY(picture() != own);
}

// What the font draws for two characters shows only where both look alike and
// the cursor is on neither.
void TerminalViewTest::drawsLigatures()
{
    QFont font(u"Cascadia Code"_s);
    if (!QFontInfo(font).exactMatch())
        QSKIP("Needs the font Cascadia Code, which comes with Windows 11.");
    font.setPixelSize(24);
    view_->setFont(font);
    // The last two have their background for a colour.
    write("\x1b[?25la->b\r\n->\r\n\x1b[31m-\x1b[32m>\r\n\x1b[0;7;41m-\x1b[42m>");
    const QImage plain = picture();
    view_->setGlyphOptions({.ligatures = true});
    QImage image = picture();
    const QImage arrow = cells(image, 1, 0, 2);
    QVERIFY(arrow != cells(plain, 1, 0, 2));
    QCOMPARE(cells(image, 0, 1, 2), arrow);
    QCOMPARE(cells(image, 0, 0), cells(plain, 0, 0));
    QCOMPARE(cells(image, 3, 0), cells(plain, 3, 0));
    QCOMPARE(cells(image, 0, 2, 2), cells(plain, 0, 2, 2));
    QCOMPARE(cells(image, 0, 3, 2), cells(plain, 0, 3, 2));

    // The cursor on the second character: the first shows as it is.
    write("\x1b[?25h\x1b[1;3H");
    image = picture();
    QCOMPARE(cells(image, 1, 0), cells(plain, 1, 0));
    QCOMPARE(cells(image, 0, 1, 2), arrow);
    write("\x1b[1;1H");
    QCOMPARE(cells(picture(), 1, 0, 2), arrow);
}

// Edges mix paper and ink alike for the whole pixel, for each part of it, or
// not at all.
void TerminalViewTest::smoothsEdges_data()
{
    QTest::addColumn<terminal_view::Antialiasing>("mode");
    QTest::newRow("grayscale") << terminal_view::Antialiasing::Grayscale;
    QTest::newRow("cleartype") << terminal_view::Antialiasing::ClearType;
    QTest::newRow("aliased") << terminal_view::Antialiasing::Aliased;
}

void TerminalViewTest::smoothsEdges()
{
    using terminal_view::Antialiasing;
    QFETCH(Antialiasing, mode);
#ifdef Q_OS_WIN
    BOOL smooths = FALSE;
    SystemParametersInfoW(SPI_GETCLEARTYPE, 0, &smooths, 0);
    if (mode == Antialiasing::ClearType && !smooths)
        QSKIP("ClearType is off in Windows.");
#endif
    view_->setGlyphOptions({.antialiasing = mode});
    write(u"\x1b[?25l\x1b[38;2;255;255;255;48;2;0;0;0mWOv/\U0001F600"_s.toUtf8());
    const QImage image = picture();
    const QImage letters = cells(image, 0, 0, 4);
    int plain = 0, gray = 0, tinted = 0;
    for (int y = 0; y < letters.height(); ++y) {
        for (int x = 0; x < letters.width(); ++x) {
            const QRgb pixel = letters.pixel(x, y);
            if (qRed(pixel) != qGreen(pixel) || qGreen(pixel) != qBlue(pixel))
                ++tinted;
            else
                ++(qRed(pixel) == 0 || qRed(pixel) == 255 ? plain : gray);
        }
    }
    QVERIFY(plain > 0);
    if (mode != Antialiasing::ClearType)
        QCOMPARE(gray > 0, mode == Antialiasing::Grayscale);
    QCOMPARE(tinted > 0, mode == Antialiasing::ClearType);
    // An emoji hides what is below it whatever the mode.
    view_->setGlyphOptions({});
    QCOMPARE(cells(picture(), 4, 0, 2), cells(image, 4, 0, 2));
}

void TerminalViewTest::keepsRowsWhenScrolling()
{
    write("\x1b[?25l");
    const int rows = view_->gridSize().rows;
    for (int i = 0; i < rows; ++i)
        write("line " + QByteArray::number(i) + (i + 1 < rows ? "\r\n" : ""));
    const QImage before = picture();
    write("\r\nnew");
    const QImage after = picture();
    QCOMPARE(cells(after, 0, 0, 10), cells(before, 0, 1, 10));
    QCOMPARE(cells(after, 0, rows - 2, 10), cells(before, 0, rows - 1, 10));
    QVERIFY(cells(after, 0, rows - 1, 10) != cells(before, 0, rows - 1, 10));
}

void TerminalViewTest::outlivesAFullAtlas()
{
    TerminalView other(window_->contentItem());
    Options options;
    options.colors.background = paper;
    options.colors.foreground = ink;
    const auto quiet = std::make_shared<SharedTerminal>(options);
    other.setFont(view_->font());
    other.setTerminal(quiet);
    other.setSize({200, 100});
    other.setPosition({window_->width() - 200.0, window_->height() - 100.0});
    quiet->write("\x1b[?25lquiet");
    write("\x1b[?25lABC");
    const QImage before = picture();
    const auto shown = [&](const QImage& image) {
        const qreal ratio = image.devicePixelRatio();
        return image.copy(QRectF(other.position() * ratio, other.size() * ratio).toRect());
    };
    QVERIFY(count(shown(before), ink) > 0);

    // Fill it between two frames, while the render thread rests.
    const auto atlas = node()->atlas();
    QFont huge = view_->font();
    huge.setPixelSize(150);
    const auto face = atlas->face(huge, 1);
    for (char32_t character = 0x4e00; !atlas->full() && character < 0x9000; ++character)
        (void)atlas->glyph(face, character, 0, 2);
    QVERIFY(atlas->full());
    write("\x1b[2;1Hmore");
    const QImage after = picture();
    QVERIFY(node()->atlas() != atlas);
    QCOMPARE(cells(after, 0, 0, 3), cells(before, 0, 0, 3));
    QVERIFY(count(cells(after, 0, 1, 4), ink) > 0);
    // The other one did not change, and is still right.
    QCOMPARE(shown(after), shown(before));
    quiet->write("!");
    QVERIFY(shown(picture()) != shown(before));
    QCOMPARE(static_cast<terminal_view::detail::TerminalNode*>(QQuickItemPrivate::get(&other)->paintNode)->atlas(),
             node()->atlas());
}

void TerminalViewTest::drawsCursor()
{
    write("\x1b[2 q \r");
    const auto all = [&](const QImage& image) { return image.width() * image.height(); };
    // Without the focus only the outline shows.
    QImage cell = cells(picture(), 0, 0);
    QCOMPARE(cell.pixel(0, 0), ink);
    QCOMPARE(cell.pixel(cell.width() / 2, cell.height() / 2), paper);

    view_->forceActiveFocus();
    window_->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(window_.get()));
    QTRY_VERIFY(view_->hasActiveFocus());
    write("H\r");
    cell = cells(picture(), 0, 0);
    // The letter is cut out of the block.
    QVERIFY(count(cell, ink) > all(cell) / 2);
    QVERIFY(count(cell, paper) > cell.height() / 3);
    write("\x1b[6 q");
    cell = cells(picture(), 0, 0);
    QCOMPARE(cell.pixel(0, cell.height() / 2), ink);
    QCOMPARE(cell.pixel(cell.width() - 1, 0), paper);
    write("\x1b[4 q");
    cell = cells(picture(), 0, 0);
    QCOMPARE(cell.pixel(cell.width() - 1, cell.height() - 1), ink);
    QCOMPARE(cell.pixel(0, 0), paper);
    write("\x1b[?25l");
    cell = cells(picture(), 0, 0);
    QCOMPARE(cell.pixel(cell.width() - 1, cell.height() - 1), paper);
}

void TerminalViewTest::showsTheCursorAsTheUserWants()
{
    view_->forceActiveFocus();
    window_->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(window_.get()));
    const auto covers = [&](double x, double y) {
        const QImage cell = cells(picture(), 0, 0);
        return cell.pixel(int((cell.width() - 1) * x), int((cell.height() - 1) * y)) == ink;
    };
    CursorOptions options{.style = CursorStyle::LowBlock, .lowBlockPercent = 50};
    view_->setCursorOptions(options);
    QVERIFY(covers(0.5, 0.9) && !covers(0.5, 0.2));
    // A program's block is the user's kind of block, its bar is a bar.
    write("\x1b[2 q");
    QVERIFY(covers(0.5, 0.9) && !covers(0.5, 0.2));
    write("\x1b[6 q");
    QVERIFY(covers(0, 0.2) && !covers(0.5, 0.9));
    options.programsChoose = false;
    view_->setCursorOptions(options);
    QVERIFY(covers(0.5, 0.9) && !covers(0, 0.2));

    options.withoutFocus = CursorStyle::None;
    view_->setCursorOptions(options);
    view_->setFocus(false);
    QVERIFY(!covers(0.5, 0.9));
    options.withoutFocus.reset();
    view_->setCursorOptions(options);
    QVERIFY(covers(0.5, 0.9));
}

void TerminalViewTest::keepsThickCursorWithinSmallCell_data()
{
    QTest::addColumn<CursorStyle>("style");
    QTest::newRow("outline") << CursorStyle::Outline;
    QTest::newRow("double underline") << CursorStyle::DoubleUnderline;
}

void TerminalViewTest::keepsThickCursorWithinSmallCell()
{
    QFETCH(CursorStyle, style);
    view_->forceActiveFocus();
    window_->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(window_.get()));

    QFont font = view_->font();
    font.setPixelSize(6);
    view_->setFont(font);
    view_->setCursorOptions({.style = style, .programsChoose = false, .thickness = 10});
    write("\x1b[2;2H");

    const QImage image = picture();
    const QImage cell = cells(image, 1, 1);
    const int whole = cell.width() * cell.height();
    const int inked = count(cell, ink);
    QCOMPARE(count(image, ink), inked);
    QVERIFY(inked > 0 && inked < whole);
}

void TerminalViewTest::bringsTheCursorToItsPlace_data()
{
    QTest::addColumn<CursorMotion>("motion");
    QTest::newRow("slide") << CursorMotion::Slide;
    QTest::newRow("trail") << CursorMotion::Trail;
}

// Not at once, and with nothing left on the way.
void TerminalViewTest::bringsTheCursorToItsPlace()
{
    QFETCH(CursorMotion, motion);
    view_->forceActiveFocus();
    window_->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(window_.get()));
    view_->setCursorOptions({.motion = motion});
    (void)picture();
    write("\x1b[3;12H");

    // Before the animation clock ticks: a sliding cursor is still at its start,
    // and a trailing cursor is at the destination with its trail at the start.
    const QImage first = window_->grabWindow().convertToFormat(QImage::Format_RGB32);
    const int whole = cells(first, 0, 0).width() * cells(first, 0, 0).height();
    QCOMPARE(count(cells(first, 0, 0), ink), whole);
    QCOMPARE(count(cells(first, 11, 2), ink), motion == CursorMotion::Trail ? whole : 0);

    // All of it there, and nothing anywhere else.
    QTRY_VERIFY([&] {
        const QImage image = picture();
        return count(cells(image, 11, 2), ink) == whole && count(image, ink) == whole;
    }());
}

void TerminalViewTest::keepsTextReadable()
{
    const auto shown = [&](int row) {
        const QImage text = cells(picture(), 0, row);
        int different = 0;
        for (int y = 0; y < text.height(); ++y) {
            for (int x = 0; x < text.width(); ++x)
                different += text.pixel(x, y) != text.pixel(0, 0);
        }
        return different > 0;
    };
    // Text, and a half block that goes on from the background of its neighbour,
    // both in the colour that is behind them.
    write("\x1b[?25l\x1b[38;2;9;9;9;48;2;9;9;9mH\r\n\u2584");
    QVERIFY(!shown(0));
    view_->setMinimumContrast(4.5);
    QVERIFY(shown(0));
    QVERIFY(!shown(1));
}

void TerminalViewTest::spacesText()
{
    const Size before = view_->gridSize();
    view_->setGlyphOptions({.lineHeight = 1.5, .letterSpacing = 4});
    QVERIFY(view_->gridSize().rows < before.rows);
    QVERIFY(view_->gridSize().columns < before.columns);
    // Lines still meet.
    write("\x1b[?25l\u2502\r\n\u2502\x1b[2;2H\u2500\u2500");
    const QImage image = picture();
    const QImage down = cells(image, 0, 0);
    QCOMPARE(down.pixel(down.width() / 2, down.height() - 1), cells(image, 0, 1).pixel(down.width() / 2, 0));
    const QImage across = cells(image, 1, 1, 2);
    for (int x = 0; x < across.width(); ++x)
        QCOMPARE(across.pixel(x, across.height() / 2), ink);
}

void TerminalViewTest::blinksText()
{
    QStyleHints* hints = QGuiApplication::styleHints();
    const auto restore = qScopeGuard([hints, before = hints->cursorFlashTime()] { hints->setCursorFlashTime(before); });
    // Much slower than QTRY looks, which would else always see the same half.
    hints->setCursorFlashTime(800);
    write("\x1b[?25l\x1b[5;4;41mH\x1b[m\r\nH");
    const auto shown = [this] { return count(cells(picture(), 0, 0), ink) > 0; };
    QVERIFY(shown());
    QTRY_VERIFY(!shown());
    // Its background stays, and so do the other rows.
    QVERIFY(count(cells(picture(), 0, 0), 0xffc50f1f) > 0);
    QVERIFY(count(cells(picture(), 0, 1), ink) > 0);
    QTRY_VERIFY(shown());

    // Steady when the system says that nothing blinks.
    hints->setCursorFlashTime(0);
    QTest::qWait(450);
    for (int i = 0; i < 6; ++i) {
        QVERIFY(shown());
        QTest::qWait(50);
    }
}

void TerminalViewTest::drawsImages()
{
    constexpr QRgb red = 0xffc50f1f;
    constexpr QRgb blue = 0xff2040f0;
    const auto place = [&](const QByteArray& control) {
        QImage image(4, 4, QImage::Format_ARGB32);
        image.fill(blue);
        QByteArray file;
        QBuffer buffer(&file);
        QVERIFY(image.save(&buffer, "PNG"));
        write("\x1b_Ga=T,f=100,C=1," + control + ";" + file.toBase64() + "\x1b\\");
    };
    const auto share = [&](const QImage& image, int column, QRgb color) {
        const QImage cell = cells(image, column, 0);
        return double(count(cell, color)) / (cell.width() * cell.height());
    };
    // Full blocks on red, with a picture over the first two of four cells.
    const QByteArray text = "\x1b[?25l\x1b[2J\x1b[H\x1b[41m" + u"\u2588 \u2588 "_s.toUtf8() + "\x1b[H";
    write(text);
    place("i=1,c=2,r=1");
    QImage image = picture();
    QVERIFY(share(image, 0, blue) > 0.9);
    QVERIFY(share(image, 1, blue) > 0.9);
    QCOMPARE(share(image, 2, ink), 1.);
    QCOMPARE(share(image, 3, red), 1.);

    write("\x1b_Ga=d,d=A\x1b\\" + text);
    place("i=1,c=2,r=1,z=-1"); // Between the text and what is behind it.
    image = picture();
    QCOMPARE(share(image, 0, ink), 1.);
    QVERIFY(share(image, 1, blue) > 0.9);
    QCOMPARE(share(image, 3, red), 1.);

    write("\x1b_Ga=d,d=A\x1b\\" + text);
    place("i=1,c=2,r=1,z=-1500000000"); // Behind all of it.
    image = picture();
    QCOMPARE(share(image, 0, ink), 1.);
    QCOMPARE(share(image, 1, red), 1.);

    // What does not fit is cut off, and nothing of it is left once it is gone.
    write("\x1b[m\x1b[2J\x1b[H");
    place("i=1,c=500,r=1");
    image = picture();
    QVERIFY(share(image, 0, blue) > 0.9);
    QCOMPARE(image.pixel(image.width() - 1, image.height() / 4), paper);
    write("\x1b_Ga=d,d=A\x1b\\");
    QCOMPARE(count(picture(), blue), 0);

    // Non-PNG files sent with iTerm2's protocol go through QImageReader too.
    QImage bmpImage(4, 4, QImage::Format_ARGB32);
    bmpImage.fill(blue);
    QByteArray bmp;
    QBuffer bmpBuffer(&bmp);
    QVERIFY(bmpImage.save(&bmpBuffer, "BMP"));
    write("\x1b[H\x1b]1337;File=inline=1;width=2;height=1:" + bmp.toBase64() + "\x07");
    image = picture();
    QVERIFY(share(image, 0, blue) > 0.9);
    QVERIFY(share(image, 1, blue) > 0.9);
}

void TerminalViewTest::drawsAPictureBehindTheText_data()
{
    using enum BackgroundPicture::Fit;
    QTest::addColumn<BackgroundPicture::Fit>("fit");
    QTest::addColumn<Qt::Alignment>("position");
    // What shows on the left, near the middle and on the right, above and below.
    QTest::addColumn<QByteArray>("shown");
    const Qt::Alignment center = Qt::AlignCenter;
    QTest::newRow("fill, top") << Fill << (Qt::AlignTop | Qt::AlignHCenter) << QByteArray("rgb rgb");
    QTest::newRow("fill, bottom") << Fill << (Qt::AlignBottom | Qt::AlignHCenter) << QByteArray("cmy cmy");
    QTest::newRow("whole") << Whole << center << QByteArray("-g- -m-");
    QTest::newRow("whole, left") << Whole << (Qt::AlignLeft | Qt::AlignVCenter) << QByteArray("r-- c--");
    QTest::newRow("stretch") << Stretch << center << QByteArray("rgb cmy");
    QTest::newRow("actual, right") << Actual << (Qt::AlignRight | Qt::AlignVCenter) << QByteArray("--b --y");
    QTest::newRow("tile") << Tile << (Qt::AlignLeft | Qt::AlignTop) << QByteArray("rbb cyy");
}

void TerminalViewTest::drawsAPictureBehindTheText()
{
    QFETCH(BackgroundPicture::Fit, fit);
    QFETCH(Qt::Alignment, position);
    QFETCH(QByteArray, shown);
    const QHash<char, QRgb> colors{{'r', 0xffff0000}, {'g', 0xff00ff00}, {'b', 0xff0000ff}, {'c', 0xff00ffff}, {'m', 0xffff00ff}, {'y', 0xffffff00}, {'-', paper}};
    // A quarter as wide as the terminal, and as high.
    QImage blocks(3, 2, QImage::Format_RGB32);
    for (int i = 0; i < 6; ++i)
        blocks.setPixel(i % 3, i / 3, colors["rgbcmy"[i]]);
    const QSize size = (QSizeF(100, 200) * window_->effectiveDevicePixelRatio()).toSize();
    const BackgroundPicture background{std::make_shared<const QImage>(blocks.scaled(size)), fit, position};
    view_->setBackgroundPicture(background);
    write("\x1b[?25l\r\n" + u"\u2588\x1b[41m "_s.toUtf8()); // In the second row, away from the places below.
    const QImage image = picture();
    QByteArray found;
    for (const qreal y : {0.05, 0.8}) {
        for (const qreal x : {1 / 16., 15 / 32., 15 / 16.})
            found += colors.key(image.pixel(int(x * image.width()), int(y * image.height())), '?');
    }
    QCOMPARE(found, QByteArray(shown).replace(" ", ""));
    // The text and its own background stay as they are.
    const QImage block = cells(image, 0, 1);
    QCOMPARE(count(block, ink), block.width() * block.height());
    const QImage red = cells(image, 1, 1);
    QCOMPARE(count(red, 0xffc50f1f), red.width() * red.height());

    BackgroundPicture faint = background;
    faint.opacity = 0;
    view_->setBackgroundPicture(faint);
    QCOMPARE(QColor(picture().pixel(image.width() / 16, image.height() / 20)), QColor(paper));
    view_->setBackgroundPicture(background);
    view_->setBackgroundPicture({});
    QCOMPARE(QColor(picture().pixel(image.width() / 16, image.height() / 20)), QColor(paper));
}

// What is behind the window shows through the background and its picture, not
// through the text, its own background or a picture that a program shows.
void TerminalViewTest::letsTheDesktopThroughTheBackground()
{
    QImage red(1, 1, QImage::Format_RGB32);
    red.fill(Qt::red);
    write("\x1b[?25l" + u"\u2588\x1b[41m "_s.toUtf8());
    view_->setGlyphOptions({.antialiasing = terminal_view::Antialiasing::ClearType});
    view_->setBackgroundTransparency(0.4);
    const auto pixel = [this](const QImage& image, int column) { return image.pixelColor(cells(image, 0, 0).width() * column + 3, 3); };
    for (const bool pictured : {false, true}) {
        view_->setBackgroundPicture(pictured ? BackgroundPicture{std::make_shared<const QImage>(red)} : BackgroundPicture{});
        const QImage image = window_->grabWindow();
        QVERIFY(image.hasAlphaChannel());
        QCOMPARE(pixel(image, 0), QColor(ink));
        QCOMPARE(pixel(image, 1), QColor(0xffc50f1f));
        QCOMPARE(pixel(image, 2).alpha(), 153);
        // The window has colours multiplied by their opacity, which costs precision.
        QVERIFY(qAbs(pixel(image, 2).red() - (pictured ? 255 : qRed(paper))) <= 2);
    }
    view_->setBackgroundTransparency(0);
    QCOMPARE(pixel(window_->grabWindow(), 2).alpha(), 255);
}

// As below something that floats beside the text.
void TerminalViewTest::backgroundGoesFurtherThanTheText()
{
    const QSizeF whole = view_->size();
    const Size grid = view_->gridSize();
    view_->setX(whole.width() / 2);
    view_->setBackgroundArea({QPointF(-view_->x(), 0), whole});
    QCOMPARE(view_->gridSize().columns, grid.columns);
    const auto image = std::make_shared<QImage>(2, 1, QImage::Format_RGB32);
    image->setPixel(0, 0, 0xffff0000);
    image->setPixel(1, 0, 0xff00ff00);
    view_->setBackgroundPicture({image, BackgroundPicture::Fit::Stretch});
    write("\x1b[?25l");
    const QImage shown = picture();
    QCOMPARE(QColor(shown.pixel(shown.width() / 20, shown.height() / 2)), QColor(0xffff0000));
    QCOMPARE(QColor(shown.pixel(shown.width() * 19 / 20, shown.height() / 2)), QColor(0xff00ff00));
}

void TerminalViewTest::drawsSelection()
{
    write("\x1b[?25l     ");
    view_->setSelectionColors(0xff405060, 0);
    terminal_->access([](Terminal& terminal) { terminal.selectAll(); });
    write("\r\nabc\x1b[A");
    terminal_->access([this](Terminal& terminal) {
        const Size size = view_->gridSize();
        terminal.pressSelection(QPointF(0, size.cellHeight * 1.5), 0, 1);
        terminal.dragSelection(QPointF(size.cellWidth * 1.9, size.cellHeight * 1.5));
    });
    terminal_->notifyChanged();
    const QImage image = picture();
    QVERIFY(count(cells(image, 0, 1), 0xff405060) > 0);
    QCOMPARE(count(cells(image, 0, 1), paper), 0);
    QCOMPARE(count(cells(image, 2, 1), 0xff405060), 0);
}

void TerminalViewTest::goesToWhatIsSearchedFor()
{
    write("\x1b[?25lab\r\n" + QByteArray("\r\n").repeated(view_->gridSize().rows) + "ab");
    view_->setMatchColors(0xff405060, 0xff605040, 0xffffffff);
    QSignalSpy changed(view_, &TerminalView::searchChanged);
    view_->search({u"ab"_s});
    QTRY_VERIFY(view_->searchProgress().complete);
    QVERIFY(!changed.isEmpty());
    QCOMPARE(view_->searchProgress(), (terminal_core::SearchProgress{2, 0, true}));
    const int last = view_->gridSize().rows - 1;
    QVERIFY(count(cells(picture(), 0, last), 0xff605040) > 0);
    view_->selectMatch(false);
    QTRY_COMPARE(view_->searchProgress().current, 1);
    QVERIFY(count(cells(picture(), 0, 0), 0xff605040) > 0);
    // Output is looked through as it comes.
    write("\r\nab");
    QTRY_COMPARE(view_->searchProgress(), (terminal_core::SearchProgress{3, 2, true}));
    view_->search({});
    QCOMPARE(count(cells(picture(), 0, 0), 0xff605040), 0);
}

void TerminalViewTest::sendsKeys()
{
    view_->forceActiveFocus();
    QKeyEvent press(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, u"a"_s);
    QCoreApplication::sendEvent(view_, &press);
    QKeyEvent up(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier);
    QCoreApplication::sendEvent(view_, &up);
    QKeyEvent control(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier, u"\x03"_s);
    QCoreApplication::sendEvent(view_, &control);
    QVERIFY(control.isAccepted());
    QCOMPARE(sent_, "a\x1b[A\x03");
}

void TerminalViewTest::keepsInputWhileMarking()
{
    // The program wants the mouse and to know when keys are let go.
    write("one two\r\nthree\x1b[?1002h\x1b[?1006h\x1b[>2u");
    (void)picture();
    view_->forceActiveFocus();
    sent_.clear();
    view_->startMarking();
    QVERIFY(!view_->inputMethodQuery(Qt::ImEnabled).toBool());
    QTest::keyClick(window_.get(), Qt::Key_X);
    QTest::keyClick(window_.get(), Qt::Key_Return);
    QTest::keyClick(window_.get(), Qt::Key_C, Qt::ControlModifier);
    QInputMethodEvent composed;
    composed.setCommitString(u"\u4e2d"_s);
    QCoreApplication::sendEvent(view_, &composed);
    QTest::mouseClick(window_.get(), Qt::LeftButton, {}, cellCenter(1, 0));
    QTest::wheelEvent(window_.get(), cellCenter(1, 0), {0, 120});
    // The key that ends it is let go afterwards.
    QTest::keyPress(window_.get(), Qt::Key_I);
    view_->stopMarking();
    QTest::keyRelease(window_.get(), Qt::Key_I);
    QCOMPARE(sent_, "");
    QTest::keyClick(window_.get(), Qt::Key_X);
    QVERIFY(!sent_.isEmpty());
}

void TerminalViewTest::selectsWithMouse()
{
    write("one two\r\nthree");
    (void)picture();
    QSignalSpy selections(view_, &TerminalView::selected);
    QSignalSpy clicks(view_, &TerminalView::clicked);
    const auto left = [this](int column, int row) {
        return view_->cellRectangle(column, row).topLeft().toPoint() + QPoint(1, 3);
    };
    QTest::mousePress(window_.get(), Qt::LeftButton, {}, left(4, 0));
    QTest::mouseMove(window_.get(), left(5, 1));
    QTest::mouseRelease(window_.get(), Qt::LeftButton, {}, left(5, 1));
    QCOMPARE(selections.count(), 1);
    QCOMPARE(terminal_->access([](Terminal& terminal) { return terminal.selectedText(); }), u"two\nthree"_s);
    QCOMPARE(clicks.count(), 0);

    QTest::mouseClick(window_.get(), Qt::LeftButton, {}, cellCenter(1, 0));
    QCOMPARE(clicks.count(), 1);
    QVERIFY(!terminal_->access([](Terminal& terminal) { return terminal.hasSelection(); }));
    QTest::mouseDClick(window_.get(), Qt::LeftButton, {}, cellCenter(1, 0));
    QCOMPARE(terminal_->access([](Terminal& terminal) { return terminal.selectedText(); }), u"one"_s);
    QTest::mouseClick(window_.get(), Qt::RightButton, {}, cellCenter(1, 0));
    QCOMPARE(clicks.last().at(0).value<Qt::MouseButton>(), Qt::RightButton);
    QVERIFY(terminal_->access([](Terminal& terminal) { return terminal.hasSelection(); }));
}

void TerminalViewTest::leavesMouseToProgram()
{
    write("\x1b[?1002h\x1b[?1006htext");
    (void)picture();
    QTest::mousePress(window_.get(), Qt::LeftButton, {}, cellCenter(1, 0));
    QTest::mouseMove(window_.get(), cellCenter(3, 1));
    QTest::mouseRelease(window_.get(), Qt::LeftButton, {}, cellCenter(3, 1));
    QCOMPARE(sent_, "\x1b[<0;2;1M\x1b[<32;4;2M\x1b[<0;4;2m");
    sent_.clear();
    QTest::mousePress(window_.get(), Qt::LeftButton, Qt::ShiftModifier, cellCenter(0, 0));
    QTest::mouseMove(window_.get(), cellCenter(3, 0));
    QTest::mouseRelease(window_.get(), Qt::LeftButton, Qt::ShiftModifier, cellCenter(3, 0));
    QCOMPARE(sent_, "");
    QVERIFY(terminal_->access([](Terminal& terminal) { return terminal.hasSelection(); }));
}

void TerminalViewTest::opensLinks()
{
    // The program uses the mouse, and there are two links side by side.
    write("\x1b[?1000h\x1b]8;;calc:one\x1b\\one\x1b]8;;calc:two\x1b\\two\x1b]8;;\x1b\\ text\x1b[?25l");
    view_->forceActiveFocus();
    const QImage before = picture();
    QSignalSpy opened(view_, &TerminalView::linkActivated);
    QTest::mouseMove(window_.get(), cellCenter(0, 1));
    QTest::mouseMove(window_.get(), cellCenter(1, 0));
    QCOMPARE(picture(), before);
    QCOMPARE(view_->cursor().shape(), Qt::ArrowCursor);
    QTest::keyPress(window_.get(), Qt::Key_Control, Qt::ControlModifier);
    const QImage shown = picture();
    QVERIFY(cells(shown, 0, 0, 3) != cells(before, 0, 0, 3));
    QCOMPARE(cells(shown, 3, 0, 8), cells(before, 3, 0, 8));
    QCOMPARE(view_->cursor().shape(), Qt::PointingHandCursor);
    QTest::keyRelease(window_.get(), Qt::Key_Control);
    QCOMPARE(picture(), before);
    QCOMPARE(view_->cursor().shape(), Qt::ArrowCursor);

    sent_.clear();
    QTest::mouseClick(window_.get(), Qt::LeftButton, Qt::ControlModifier, cellCenter(1, 0));
    QCOMPARE(opened.count(), 1);
    QCOMPARE(opened.first().first().toString(), u"calc:one"_s);
    QCOMPARE(sent_, "");
    // Letting go somewhere else opens nothing.
    QTest::mousePress(window_.get(), Qt::LeftButton, Qt::ControlModifier, cellCenter(1, 0));
    QTest::mouseRelease(window_.get(), Qt::LeftButton, Qt::ControlModifier, cellCenter(4, 0));
    QCOMPARE(opened.count(), 1);
    QTest::mouseClick(window_.get(), Qt::LeftButton, Qt::ControlModifier, cellCenter(8, 0));
    QCOMPARE(opened.count(), 1);
    QVERIFY(!sent_.isEmpty());
    // Nor does a link that the program put under the pressed button.
    QTest::mousePress(window_.get(), Qt::LeftButton, Qt::ControlModifier, cellCenter(1, 0));
    write("\r\x1b]8;;calc:other\x1b\\one\x1b]8;;\x1b\\");
    (void)picture();
    QTest::mouseRelease(window_.get(), Qt::LeftButton, Qt::ControlModifier, cellCenter(1, 0));
    QCOMPARE(opened.count(), 1);
}

void TerminalViewTest::scrollsWithWheel()
{
    for (int i = 0; i < 100; ++i)
        write("line\r\n");
    (void)picture();
    const auto turn = [this](int angle, Qt::KeyboardModifiers modifiers = {}) {
        const QPointF position = cellCenter(1, 1);
        // As Qt reports it on Windows and X11.
        const QPoint delta = modifiers & Qt::AltModifier ? QPoint(angle, 0) : QPoint(0, angle);
        QWheelEvent event(position, window_->mapToGlobal(position), {}, delta, Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_, &event);
    };
    const qint64 bottom = terminal_->takeFrame().firstRow;
    const int lines = QGuiApplication::styleHints()->wheelScrollLines();
    turn(120);
    QCOMPARE(terminal_->takeFrame().firstRow, bottom - lines);
    // Finer wheels report parts of a step.
    turn(-60);
    QCOMPARE(terminal_->takeFrame().firstRow, bottom - lines);
    turn(-60);
    QCOMPARE(terminal_->takeFrame().firstRow, bottom);

    turn(120);
    QKeyEvent press(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, u"a"_s);
    QCoreApplication::sendEvent(view_, &press);
    QCOMPARE(terminal_->takeFrame().firstRow, bottom);
    // A full-screen program without the mouse gets arrow keys.
    sent_.clear();
    write("\x1b[?1049h");
    turn(120);
    QCOMPARE(sent_, QByteArray("\x1b[A").repeated(lines));
    // One with the mouse gets nothing while Shift keeps the mouse from it.
    write("\x1b[?1000h");
    sent_.clear();
    turn(120, Qt::ShiftModifier);
    QCOMPARE(sent_, "");
    turn(120);
    QVERIFY(!sent_.isEmpty());
}

// Prevents releasing a different mouse button from ending an active selection,
// triggering a link, or clearing program mouse tracking.
void TerminalViewTest::unrelatedButtonReleaseDoesNotEndSelectionOrLinkOrProgramMouse()
{
    write("\x1b]8;;https://example.com\x1b\\link\x1b]8;;\x1b\\ hello world");
    (void)picture();

    QSignalSpy selected(view_, &TerminalView::selected);
    QSignalSpy clicked(view_, &TerminalView::clicked);
    QSignalSpy linkOpened(view_, &TerminalView::linkActivated);

    // Dragging a selection: pressing and releasing RightButton mid-drag must not end selection or emit clicked.
    const QPoint from = cellCenter(6, 0);
    const QPoint to = cellCenter(10, 0);
    QTest::mousePress(window_.get(), Qt::LeftButton, {}, from);
    QTest::mouseMove(window_.get(), to);
    QTest::mousePress(window_.get(), Qt::RightButton, {}, to);
    QTest::mouseRelease(window_.get(), Qt::RightButton, {}, to);
    QCOMPARE(selected.count(), 0);
    QCOMPARE(clicked.count(), 0);
    QTest::mouseRelease(window_.get(), Qt::LeftButton, {}, to);
    QCOMPARE(selected.count(), 1);
    QCOMPARE(clicked.count(), 0);

    // Holding Ctrl+Left on a link: pressing and releasing MiddleButton must not activate it.
    const QPoint onLink = cellCenter(1, 0);
    QTest::mousePress(window_.get(), Qt::LeftButton, Qt::ControlModifier, onLink);
    QTest::mousePress(window_.get(), Qt::MiddleButton, Qt::ControlModifier, onLink);
    QTest::mouseRelease(window_.get(), Qt::MiddleButton, Qt::ControlModifier, onLink);
    QCOMPARE(linkOpened.count(), 0);
    QTest::mouseRelease(window_.get(), Qt::LeftButton, Qt::ControlModifier, onLink);
    QCOMPARE(linkOpened.count(), 1);

    // Program mouse tracking: releasing RightButton while LeftButton stays held keeps tracking LeftButton.
    write("\x1b[?1002h\x1b[?1006h");
    (void)picture();
    sent_.clear();
    QTest::mousePress(window_.get(), Qt::LeftButton, {}, cellCenter(1, 0));
    QTest::mousePress(window_.get(), Qt::RightButton, {}, cellCenter(1, 0));
    QTest::mouseRelease(window_.get(), Qt::RightButton, {}, cellCenter(1, 0));
    sent_.clear();
    QMouseEvent moveLeft(QEvent::MouseMove, QPointF(cellCenter(3, 0)), window_->mapToGlobal(QPointF(cellCenter(3, 0))),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(view_, &moveLeft);
    QVERIFY2(!sent_.isEmpty(), "Expected program mouse motion to continue for the still-held left button");
    sent_.clear();
    QTest::mouseRelease(window_.get(), Qt::LeftButton, {}, cellCenter(3, 0));
    QVERIFY2(sent_.endsWith('m'), "Expected program mouse release for left button");
}

// Prevents ignored extra-button presses or ungrabbed presses from emitting a
// spurious clicked() signal when the button is later released.
void TerminalViewTest::ignoredOrUngrabbedMousePressDoesNotEmitClicked()
{
    write("hello world");
    (void)picture();
    QSignalSpy clicks(view_, &TerminalView::clicked);

    // Drag selection with LeftButton; press MiddleButton mid-drag, release Left, then release Middle.
    const QPoint from = cellCenter(0, 0);
    const QPoint to = cellCenter(4, 0);
    QTest::mousePress(window_.get(), Qt::LeftButton, {}, from);
    QTest::mouseMove(window_.get(), to);
    QTest::mousePress(window_.get(), Qt::MiddleButton, {}, to);
    QTest::mouseRelease(window_.get(), Qt::LeftButton, {}, to);
    QTest::mouseRelease(window_.get(), Qt::MiddleButton, {}, to);
    QCOMPARE(clicks.count(), 0);

    // Window deactivation ungrabs the mouse after pressing MiddleButton and cancels its click on release.
    const QPoint spot = cellCenter(2, 0);
    QTest::mousePress(window_.get(), Qt::MiddleButton, {}, spot);
    QEvent deactivate(QEvent::WindowDeactivate);
    QCoreApplication::sendEvent(window_.get(), &deactivate);
    QTest::mouseRelease(window_.get(), Qt::MiddleButton, {}, spot);
    QCOMPARE(clicks.count(), 0);

    // A normal MiddleButton click still emits clicked().
    QTest::mouseClick(window_.get(), Qt::MiddleButton, {}, spot);
    QCOMPARE(clicks.count(), 1);
    QCOMPARE(clicks.first().at(0).value<Qt::MouseButton>(), Qt::MiddleButton);
}

// Prevents pure-pixel touchpad wheel input from being dropped, losing sub-cell remainders,
// or swallowing events at scrollback boundaries.
void TerminalViewTest::purePixelTouchpadScrollsAndPreservesFractions()
{
    for (int i = 0; i < 60; ++i)
        write("line\r\n");
    (void)picture();

    const auto sendPixels = [this](QPoint pixels) {
        const QPointF position = cellCenter(1, 1);
        QWheelEvent event(position, window_->mapToGlobal(position), pixels, {}, Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_, &event);
        return event.isAccepted();
    };

    // At the bottom of scrollback, scrolling further down passes to any outer layer.
    QVERIFY(view_->atEnd());
    QVERIFY(!sendPixels({0, -10}));

    // Pure-pixel scroll up moves immediately and preserves sub-pixel remainders across events.
    const qint64 initialAbove = view_->pixelsAbove();
    const qreal dpr = window_->effectiveDevicePixelRatio();
    const int row = view_->rowPixels();
    QVERIFY(sendPixels({0, 5}));
    QVERIFY(sendPixels({0, 5}));
    (void)picture();
    QCOMPARE(initialAbove - view_->pixelsAbove(), qint64(std::trunc(10.0 * dpr)));
    QVERIFY(sendPixels({0, row}));
    (void)picture();
    QCOMPARE(initialAbove - view_->pixelsAbove(), qint64(std::trunc((10.0 + row) * dpr)));

    // On alternate screen, sub-cell pixel deltas accumulate without dropping remainders.
    sent_.clear();
    write("\x1b[?1049h");
    (void)picture();
    const int cellLogical = std::max(1, qRound(row / window_->effectiveDevicePixelRatio()));
    const int part = std::max(1, cellLogical / 3);
    int sentTotal = 0;
    while (sentTotal + part < cellLogical) {
        QVERIFY(sendPixels({0, part}));
        sentTotal += part;
        QVERIFY(sent_.isEmpty());
    }
    QVERIFY(sendPixels({0, cellLogical - sentTotal}));
    QCOMPARE(sent_, QByteArray("\x1b[A"));
}

// Prevents accumulated sub-cell touchpad deltas (especially horizontal deltas on
// alternate screen) from leaking across wheel mode switches.
void TerminalViewTest::touchpadHorizontalRemainderDoesNotLeakAcrossModes()
{
    const auto sendPixels = [this](QPoint pixels) {
        const QPointF position = cellCenter(1, 1);
        QWheelEvent event(position, window_->mapToGlobal(position), pixels, {}, Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_, &event);
        return event.isAccepted();
    };

    write("\x1b[?1049h");
    (void)picture();
    sent_.clear();
    const int row = view_->rowPixels();
    const int cellLogical = std::max(1, qRound(row / window_->effectiveDevicePixelRatio()));

    // Horizontal swipes in alternate-screen arrow mode do not emit or accumulate.
    QVERIFY(!sendPixels({cellLogical * 3, 0}));
    // Sub-cell vertical delta accumulates in AlternateKeys mode.
    QVERIFY(sendPixels({0, std::max(1, cellLogical - 1)}));
    QVERIFY(sent_.isEmpty());

    // Enabling program mouse reporting switches wheel mode and clears prior remainders.
    write("\x1b[?1000h\x1b[?1006h");
    (void)picture();
    sent_.clear();
    QVERIFY(sendPixels({1, 0}));
    QVERIFY(sendPixels({0, 1}));
    QCOMPARE(sent_, QByteArray());
}

void TerminalViewTest::standsBetweenTwoRows()
{
    for (int i = 0; i < 40; ++i)
        write("\x1b[4" + QByteArray::number(i % 6 + 1) + "m\x1b[K\r\n");
    write("\x1b[m\x1b[?25l");
    (void)picture();
    const int row = view_->rowPixels();
    view_->scrollBy(-5 * row);
    const QImage whole = picture();
    // While it stands on whole rows.
    const int bottom = int(terminal_->takeFrame().rows.size()) - 1;
    const QPoint firstCell = (view_->cellRectangle(0, 0).topLeft() * window_->effectiveDevicePixelRatio()).toPoint();
    const auto color = [&](const QImage& image, int at, int further = 0) {
        return image.pixelColor(QPoint(row / 4, at * row + row / 2 + further) + firstCell);
    };
    view_->scrollBy(row / 3);
    const QImage between = picture();
    QVERIFY(between != whole);
    // The rest of a row, and then the next one.
    QCOMPARE(color(between, 0), color(whole, 0));
    QCOMPARE(color(between, 0, row / 3), color(whole, 1));
    // The row that comes into sight below.
    view_->scrollBy(row - row / 3);
    const QImage next = picture();
    QCOMPARE(color(between, bottom, row / 3), color(next, bottom));
    // Nothing comes after the end.
    view_->scrollBy(100 * row + 7);
    (void)picture();
    QVERIFY(view_->atEnd());
    QCOMPARE(view_->pixelsBelow(), 0);
}

void TerminalViewTest::interactsWithHalfShownRowBelow()
{
    for (int i = 0; i < 40; ++i)
        write("row" + QByteArray::number(i) + " tag\r\n");
    (void)picture();
    constexpr QRgb found = 0xff33aa55;
    view_->setMatchColors(found, found, 0xffffffff);
    view_->search({u"tag"_s});
    QTRY_VERIFY(view_->searchProgress().complete);
    const int rows = view_->gridSize().rows;
    view_->scrollBy(-5 * view_->rowPixels() + view_->rowPixels() / 2);
    const QImage shown = picture();

    const QRectF match = view_->cellRectangle(6, rows, 3);
    const qreal ratio = window_->effectiveDevicePixelRatio();
    QVERIFY(count(shown.copy(QRect((match.topLeft() * ratio).toPoint(), QSize(qRound(match.width() * ratio), view_->rowPixels() / 2))), found) > 0);

    const qint64 below = terminal_->access([](Terminal& terminal) { return terminal.frame().firstRow; }) + rows;
    const qreal y = match.top() + 2;
    QTest::mousePress(window_.get(), Qt::LeftButton, {}, QPointF(view_->cellRectangle(0, rows).left() + 1, y).toPoint());
    QTest::mouseMove(window_.get(), QPointF(view_->cellRectangle(4, rows).right() - 1, y).toPoint());
    QTest::mouseRelease(window_.get(), Qt::LeftButton, {}, QPointF(view_->cellRectangle(4, rows).right() - 1, y).toPoint());
    QCOMPARE(terminal_->access([](Terminal& terminal) { return terminal.selectedText(); }), u"row%1"_s.arg(below));
}

void TerminalViewTest::showsComposedText()
{
    view_->forceActiveFocus();
    write("\x1b[?25lab");
    const QImage before = picture();
    QInputMethodEvent composing(u"中"_s, {});
    QCoreApplication::sendEvent(view_, &composing);
    const QImage during = picture();
    QCOMPARE(cells(during, 0, 0, 2), cells(before, 0, 0, 2));
    QVERIFY(count(cells(during, 2, 0, 2), ink) > 0);
    QCOMPARE(sent_, "");
    QInputMethodEvent committed;
    committed.setCommitString(u"中"_s);
    QCoreApplication::sendEvent(view_, &committed);
    QCOMPARE(sent_, u"中"_s.toUtf8());
    QCOMPARE(picture(), before);
    QCOMPARE(view_->inputMethodQuery(Qt::ImCursorRectangle).toRectF(), view_->cellRectangle(2, 0));
}

void TerminalViewTest::dropsNodesWhenHidden()
{
    write("text");
    (void)picture();
    QVERIFY(node());
    view_->setVisible(false);
    (void)picture();
    QVERIFY(!node());
    write("\r\x1b[?25l\x1b[41m    ");
    QCoreApplication::processEvents();
    view_->setVisible(true);
    QVERIFY(count(cells(picture(), 0, 0), 0xffc50f1f) > 0);
}

void TerminalViewTest::showsOutputFromAnotherThread()
{
    const std::unique_ptr<QThread> writer(QThread::create([this] {
        for (int i = 0; i < 2000; ++i)
            terminal_->write("some output that goes by\r\n");
        terminal_->write("\x1b[?25l\x1b[H\x1b[42m    ");
    }));
    writer->start();
    QTRY_VERIFY(writer->isFinished());
    QVERIFY(count(cells(picture(), 1, 0), 0xff13a10e) > 0);
}

void TerminalViewTest::scalesWheelAndZoomsFont()
{
    for (int i = 0; i < 120; ++i)
        write("line\r\n");
    (void)picture();
    const auto turn = [this](int angle, Qt::KeyboardModifiers modifiers = {}) {
        const QPointF position = cellCenter(1, 1);
        // As Qt reports it on Windows and X11.
        const QPoint delta = modifiers & Qt::AltModifier ? QPoint(angle, 0) : QPoint(0, angle);
        QWheelEvent event(position, window_->mapToGlobal(position), {}, delta, Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_, &event);
    };
    const int lines = QGuiApplication::styleHints()->wheelScrollLines();
    const qint64 bottom = terminal_->takeFrame().firstRow;

    view_->setInputOptions({.wheelSpeed = 2.0, .fastWheelSpeed = 3.0});
    turn(120);
    QCOMPARE(terminal_->takeFrame().firstRow, bottom - 2 * lines);
    turn(120, Qt::AltModifier);
    QCOMPARE(terminal_->takeFrame().firstRow, bottom - 8 * lines);

    // Pure-pixel touchpad delta scales by wheelSpeed and Alt fastWheelSpeed as well.
    view_->scrollTo(1.0);
    (void)picture();
    const qint64 aboveAtBottom = view_->pixelsAbove();
    const qreal dpr = window_->effectiveDevicePixelRatio();
    const QPointF position = cellCenter(1, 1);
    QWheelEvent pixelUp(position, window_->mapToGlobal(position), {0, 5}, {}, Qt::NoButton, Qt::AltModifier,
                        Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view_, &pixelUp);
    (void)picture();
    QCOMPARE(aboveAtBottom - view_->pixelsAbove(), qint64(std::trunc(5.0 * dpr * 6.0)));

    // Ctrl+Wheel zooms the view's own font size without altering scrollback, and back.
    const int baseCellHeight = view_->gridSize().cellHeight;
    turn(120, Qt::ControlModifier);
    turn(120, Qt::ControlModifier);
    QVERIFY(view_->gridSize().cellHeight > baseCellHeight);

    view_->setInputOptions({.ctrlWheelZooms = false});
    const int zoomedHeight = view_->gridSize().cellHeight;
    turn(120, Qt::ControlModifier);
    QCOMPARE(view_->gridSize().cellHeight, zoomedHeight);

    view_->setInputOptions({.ctrlWheelZooms = true});
    write("\x1b[?1000h\x1b[?1006h");
    (void)picture();
    sent_.clear();
    turn(120, Qt::ControlModifier);
    QCOMPARE(view_->gridSize().cellHeight, zoomedHeight);
    QVERIFY(!sent_.isEmpty());

    view_->setZoom(0);
    QCOMPARE(view_->gridSize().cellHeight, baseCellHeight);
}

void TerminalViewTest::movesCursorOnAltClickAndKeepsAltDragBlockSelection()
{
    write("\x1b]133;A\x07$ \x1b]133;B\x07hello\r\n");
    write("\x1b]133;A\x07$ \x1b]133;B\x07world");
    (void)picture();
    QSignalSpy clicks(view_, &TerminalView::clicked);
    sent_.clear();

    // Alt+LeftClick inside the active command moves the cursor and suppresses clicked().
    QTest::mouseClick(window_.get(), Qt::LeftButton, Qt::AltModifier, cellCenter(3, 1));
    QCOMPARE(sent_, QByteArray("\x1b[D").repeated(4));
    QVERIFY(!terminal_->access([](Terminal& terminal) { return terminal.hasSelection(); }));
    QCOMPARE(clicks.count(), 0);

    // Disabled: Alt+LeftClick does not move the cursor.
    sent_.clear();
    view_->setInputOptions({.altClickMovesCursor = false});
    QTest::mouseClick(window_.get(), Qt::LeftButton, Qt::AltModifier, cellCenter(3, 1));
    QCOMPARE(sent_, QByteArray());

    // Alt+drag still performs rectangular block selection when altClickMovesCursor is on.
    view_->setInputOptions({.altClickMovesCursor = true});
    sent_.clear();
    const QPoint from = view_->cellRectangle(2, 0).topLeft().toPoint() + QPoint(2, 2);
    const QPoint to = view_->cellRectangle(4, 1).bottomRight().toPoint() - QPoint(2, 2);
    QTest::mousePress(window_.get(), Qt::LeftButton, Qt::AltModifier, from);
    QMouseEvent dragAlt(QEvent::MouseMove, QPointF(to), window_->mapToGlobal(QPointF(to)), Qt::NoButton, Qt::LeftButton,
                        Qt::AltModifier);
    QCoreApplication::sendEvent(window_.get(), &dragAlt);
    QTest::mouseRelease(window_.get(), Qt::LeftButton, Qt::AltModifier, to);
    QCOMPARE(sent_, QByteArray());
    QCOMPARE(terminal_->access([](Terminal& terminal) { return terminal.selectedText(); }), u"hel\nwor"_s);
}

void TerminalViewTest::hidesPointerWhileTypingAndFollowsMouseFocus()
{
    window_->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(window_.get()));
    view_->setSize({200, 200});
    view_->forceActiveFocus();
    QTRY_VERIFY(view_->hasActiveFocus());

    for (int i = 0; i < 40; ++i)
        write("line\r\n");
    (void)picture();
    view_->setInputOptions({.hidePointerWhileTyping = true, .focusFollowsMouse = true, .scrollOnInput = false});

    // Modifier keys alone leave the pointer visible; typing hides it; moving restores it.
    QTest::mouseMove(window_.get(), cellCenter(1, 1));
    QCOMPARE(view_->cursor().shape(), Qt::IBeamCursor);
    QKeyEvent shiftPress(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier);
    QCoreApplication::sendEvent(view_, &shiftPress);
    QCOMPARE(view_->cursor().shape(), Qt::IBeamCursor);

    // Scrolled into history with scrollOnInput = false: typing and IME commit stay in history.
    view_->scrollBy(-3 * view_->rowPixels());
    (void)picture();
    const qint64 scrolledBelow = view_->pixelsBelow();
    QVERIFY(scrolledBelow > 0);
    QKeyEvent letterPress(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, u"a"_s);
    QCoreApplication::sendEvent(view_, &letterPress);
    QCOMPARE(view_->cursor().shape(), Qt::BlankCursor);
    (void)picture();
    QCOMPARE(view_->pixelsBelow(), scrolledBelow);

    QInputMethodEvent committed;
    committed.setCommitString(u"b"_s);
    QCoreApplication::sendEvent(view_, &committed);
    (void)picture();
    QCOMPARE(view_->pixelsBelow(), scrolledBelow);

    QTest::mouseMove(window_.get(), cellCenter(2, 1));
    QCOMPARE(view_->cursor().shape(), Qt::IBeamCursor);

    // Moving into a sibling view transfers focus unless a mouse button is held or a popup menu is open.
    TerminalView other(window_->contentItem());
    const auto otherTerminal = std::make_shared<SharedTerminal>(Options{});
    other.setFont(view_->font());
    other.setTerminal(otherTerminal);
    other.setPosition({200, 0});
    other.setSize({200, 200});
    other.setInputOptions({.focusFollowsMouse = true});
    (void)picture();

    const QPoint inFirst = cellCenter(1, 1);
    const QPoint inSecond(250, 50);
    QTest::mousePress(window_.get(), Qt::LeftButton, {}, inFirst);
    QTest::mouseMove(window_.get(), inSecond);
    QVERIFY(view_->hasActiveFocus());
    QTest::mouseRelease(window_.get(), Qt::LeftButton, {}, inSecond);

    QTest::mouseMove(window_.get(), QPoint(260, 60));
    QTRY_VERIFY(other.hasActiveFocus());

    QWindow popup;
    popup.setFlags(Qt::Popup);
    popup.resize(40, 40);
    popup.show();
    QVERIFY(QTest::qWaitForWindowExposed(&popup));
    QTest::mouseMove(window_.get(), inFirst);
    QVERIFY(!view_->hasActiveFocus());
    popup.hide();

    window_->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(window_.get()));
    other.forceActiveFocus();
    QTRY_VERIFY(other.hasActiveFocus());
    QTest::mouseMove(window_.get(), cellCenter(3, 1));
    QTRY_VERIFY(view_->hasActiveFocus());

    // A field keeps it.
    QQuickItem field(window_->contentItem());
    field.setFlag(QQuickItem::ItemAcceptsInputMethod);
    field.forceActiveFocus();
    QTest::mouseMove(window_.get(), cellCenter(4, 1));
    QVERIFY(field.hasActiveFocus());
}

void TerminalViewTest::typesWithAltGrWhenCtrlAltIsACombination()
{
    view_->setInputOptions({.ctrlAltIsAltGr = false});
    const auto type = [this](quint32 nativeModifiers) {
        sent_.clear();
        QKeyEvent event(QEvent::KeyPress, Qt::Key_At, Qt::ControlModifier | Qt::AltModifier, 0x10, 0x51, nativeModifiers, u"@"_s);
        QCoreApplication::sendEvent(view_, &event);
        return sent_;
    };
    constexpr quint32 leftControl = 0x02;
    constexpr quint32 leftAlt = 0x04;
    constexpr quint32 rightAlt = 0x40;
    QCOMPARE(type(leftControl | rightAlt), "@"); // AltGr.
    QCOMPARE(type(leftControl | leftAlt), "\x1b\x11");
}

QTEST_MAIN(TerminalViewTest)
#include "terminal_view_test.moc"
