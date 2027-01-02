#include <terminal_view/terminal_view.hpp>

#include "cursor_animation.hpp"
#include "link_finder.hpp"
#include "terminal_node.hpp"

#include <QAccessible>
#include <QDeadlineTimer>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QInputMethod>
#include <QMetaType>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QStyleHints>
#include <algorithm>
#include <cmath>
#include <utility>

namespace terminal_view {

using namespace detail;
using terminal_core::Frame;
using terminal_core::KeyInput;
using terminal_core::MouseInput;
using terminal_core::SharedTerminal;
using terminal_core::Size;
using terminal_core::Terminal;

namespace {

constexpr int wheelStep = 120;
// A row every tick, as quick as a drag past the edge should scroll.
constexpr int selectionScrollMs = 15;
constexpr int searchSliceMs = 4;
// A program may keep a screen back; look again when it has to let go.
constexpr int holdRetryMs = 1050;

// How long what blinks is on or off; zero when the system wants it steady.
int blinkPeriod() { return QGuiApplication::styleHints()->cursorFlashTime() / 2; }

MouseInput::Button toInput(Qt::MouseButton button)
{
    switch (button) {
    case Qt::LeftButton: return MouseInput::Button::Left;
    case Qt::MiddleButton: return MouseInput::Button::Middle;
    case Qt::RightButton: return MouseInput::Button::Right;
    default: return MouseInput::Button::None;
    }
}

// The composed text as a row of cells, underlined and covering what is below.
std::shared_ptr<const terminal_core::Row> compositionRow(const QString& text, terminal_core::Rgb background)
{
    auto row = std::make_shared<terminal_core::Row>();
    for (const char32_t character : text.toUcs4()) {
        const int columns = terminal_core::columnsOf(character);
        if (columns == 0) {
            if (row->cells.isEmpty())
                continue;
            qsizetype base = row->cells.size() - 1;
            if (row->cells.at(base).columns == 0)
                --base;
            QString& cluster = row->clusters[int(base)];
            if (cluster.isEmpty())
                cluster = QString::fromUcs4(&row->cells.at(base).character, 1);
            cluster += QString::fromUcs4(&character, 1);
            continue;
        }
        terminal_core::Cell cell;
        cell.character = character;
        cell.background = background;
        cell.columns = quint8(columns);
        cell.underline = terminal_core::Underline::Single;
        row->cells.append(cell);
        if (columns == 2) {
            cell.character = 0;
            cell.columns = 0;
            row->cells.append(cell);
        }
    }
    return row;
}

// What "Accessible" is in QML; Qt has no public C++ type for it.
QObject* accessibleAttached(QQuickItem* item)
{
    const auto type = QMetaType::fromName("QQuickAccessibleAttached*");
    const auto* meta = type.isValid() ? type.metaObject() : nullptr;
    return meta ? qmlAttachedPropertiesObject(item, qmlAttachedPropertiesFunction(item, meta), true) : nullptr;
}

} // namespace

TerminalView::TerminalView(QQuickItem* parent)
    : QQuickItem(parent)
    , chosenFont_(QFontDatabase::systemFont(QFontDatabase::FixedFont))
    , font_(chosenFont_)
{
    setFlag(ItemHasContents);
    setFlag(ItemAcceptsInputMethod);
    setFlag(ItemIsFocusScope, false);
    setActiveFocusOnTab(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setCursor(Qt::IBeamCursor);
    cursorAnimation_ = std::make_unique<CursorAnimation>();
    cursorTicks_.setStartValue(0.0); // Whole numbers would change, and so tell, once a second.
    cursorTicks_.setEndValue(1.0);
    cursorTicks_.setDuration(1000);
    cursorTicks_.setLoopCount(-1);
    connect(&cursorTicks_, &QVariantAnimation::valueChanged, this, &TerminalView::animateCursor);
    updateMetrics();
}

TerminalView::~TerminalView() = default;

void TerminalView::setAccessibleName(const QString& name)
{
    if (QObject* accessible = accessibleAttached(this)) {
        accessible->setProperty("role", int(QAccessible::Terminal));
        accessible->setProperty("name", name);
    }
}

void TerminalView::setTerminal(std::shared_ptr<SharedTerminal> terminal)
{
    if (terminal_ == terminal)
        return;
    if (terminal_)
        disconnect(terminal_.get(), nullptr, this, nullptr);
    terminal_ = std::move(terminal);
    if (terminal_) {
        connect(terminal_.get(), &SharedTerminal::changed, this, &TerminalView::requestFrame);
        terminal_->access([this](Terminal& shown) { shown.resize(grid_); });
        useCursorOptions();
    }
    cursorStays_ = false;
    drag_ = Drag::None;
    dragButton_ = Qt::NoButton;
    programButtons_ = Qt::NoButton;
    clickButtons_ = Qt::NoButton;
    wheelMode_ = WheelMode::None;
    wheelRest_ = {};
    pixelRest_ = {};
    zoomRest_ = 0;
    selectionTimer_.stop();
    frame_ = {};
    requestFrame();
}

void TerminalView::setFont(const QFont& font)
{
    chosenFont_ = font;
    QFont zoomed = font;
    if (zoom_ != 0)
        zoomed.setPointSizeF(std::max(1.0, QFontInfo(font).pointSizeF() + zoom_));
    if (font_ == zoomed)
        return;
    font_ = std::move(zoomed);
    updateMetrics();
}

void TerminalView::setZoom(double points)
{
    const double size = QFontInfo(chosenFont_).pointSizeF();
    zoom_ = std::clamp(size + points, 1.0, 128.0) - size;
    setFont(QFont(chosenFont_));
}

void TerminalView::setGlyphOptions(const GlyphOptions& options)
{
    if (options == glyphOptions_)
        return;
    glyphOptions_ = options;
    updateMetrics();
}

void TerminalView::setInputOptions(const InputOptions& options)
{
    if (options == inputOptions_)
        return;
    inputOptions_ = options;
    showPointer();
}

bool TerminalView::selectWordAt(QPointF position)
{
    if (!terminal_)
        return false;
    const bool selected = terminal_->access([&](Terminal& terminal) {
        return terminal.selectWordAt(toTerminal(position), shift_);
    });
    updateMarking();
    requestFrame();
    return selected;
}

void TerminalView::setCursorOptions(const CursorOptions& options)
{
    if (options == cursorOptions_)
        return;
    cursorOptions_ = options;
    useCursorOptions();
    cursorStays_ = false;
    restartCursor();
    requestFrame();
}

void TerminalView::setMinimumContrast(double contrast)
{
    minimumContrast_ = contrast;
    repaint();
}

void TerminalView::setTextBlinking(bool blinking)
{
    textBlinks_ = blinking;
    updateBlinking();
    repaint();
}

// Also tells programs that ask, and brings it back after one that chose another.
void TerminalView::useCursorOptions()
{
    if (!terminal_)
        return;
    using terminal_core::CursorShape;
    const CursorStyle style = cursorOptions_.style;
    const CursorShape shape = style == CursorStyle::Bar                           ? CursorShape::Bar
        : style == CursorStyle::Underline || style == CursorStyle::DoubleUnderline ? CursorShape::Underline
                                                                                   : CursorShape::Block;
    terminal_->access([&](Terminal& terminal) { terminal.setUsualCursor(shape, cursorOptions_.blinking); });
}

void TerminalView::setSelectionColors(terminal_core::Rgb background, terminal_core::Rgb foreground)
{
    selectionBackground_ = background;
    selectionForeground_ = foreground;
    repaint();
}

void TerminalView::setMatchColors(terminal_core::Rgb background, terminal_core::Rgb current, terminal_core::Rgb foreground)
{
    matchBackground_ = background;
    currentMatchBackground_ = current;
    matchForeground_ = foreground;
    repaint();
}

void TerminalView::search(const terminal_core::SearchPattern& pattern, bool newer)
{
    searching_ = goesToMatch_ = !pattern.text.isEmpty();
    matchBelow_ = newer;
    terminal_->access([&](Terminal& terminal) { terminal.search(pattern); });
    searchProgress_ = {};
    emit searchChanged();
    searchOn();
    requestFrame();
}

void TerminalView::selectMatch(bool newer)
{
    matchBelow_ = newer;
    goesToMatch_ = !terminal_->access([newer](Terminal& terminal) { return terminal.selectMatch(newer); });
    searchOn();
    requestFrame();
}

// Within what a frame leaves free; the rest comes after other events.
QString TerminalView::selectedHtml(const Terminal& terminal) const
{
    const terminal_core::Colors own = terminal.colors();
    const detail::RowColors colors{.foreground = own.foreground, .background = own.background, .minimumContrast = minimumContrast_};
    return terminal.selectedHtml(
        QStringLiteral("font-family: '%1', monospace; font-size: %2pt;").arg(font_.families().join(QStringLiteral("', '")), QString::number(font_.pointSizeF())),
        [&](const terminal_core::Cell& look) {
            const detail::ShownColors shown = detail::shownColors(look, detail::Highlight::None, colors);
            return std::pair(shown.foreground, shown.background);
        });
}

void TerminalView::searchOn()
{
    if (!searching_)
        return searchTimer_.stop();
    const QDeadlineTimer deadline(searchSliceMs);
    bool more = true;
    while (more && !deadline.hasExpired())
        more = terminal_->access([](Terminal& terminal) { return terminal.searchOn(); });
    const auto progress = terminal_->access([this](Terminal& terminal) {
        if (goesToMatch_ && terminal.selectMatch(matchBelow_))
            goesToMatch_ = false;
        return terminal.searchProgress();
    });
    if (!more)
        searchTimer_.stop();
    else if (!searchTimer_.isActive())
        searchTimer_.start(0, this);
    if (progress == searchProgress_)
        return;
    requestFrame();
    searchProgress_ = progress;
    emit searchChanged();
}

void TerminalView::startMarking()
{
    terminal_->access([](Terminal& terminal) { terminal.startMarking(); });
    updateMarking();
    requestFrame();
}

void TerminalView::stopMarking()
{
    terminal_->access([](Terminal& terminal) { terminal.stopMarking(); });
    updateMarking();
    requestFrame();
}

void TerminalView::moveMark(terminal_core::MarkMotion motion, int count)
{
    terminal_->access([&](Terminal& terminal) { terminal.moveMark(motion, count); });
    requestFrame();
}

bool TerminalView::moveMark(const terminal_core::MarkCharacter& wanted, int count, bool again)
{
    requestFrame();
    return terminal_->access([&](Terminal& terminal) { return terminal.moveMark(wanted, count, again); });
}

void TerminalView::selectFromMark(terminal_core::MarkSelection selection)
{
    terminal_->access([&](Terminal& terminal) { terminal.selectFromMark(selection); });
    updateMarking();
    requestFrame();
}

bool TerminalView::selectWordAtMark(bool big)
{
    const bool selected = terminal_->access([&](Terminal& terminal) { return terminal.selectWordAtMark(big); });
    updateMarking();
    requestFrame();
    return selected;
}

bool TerminalView::selectOver(terminal_core::MarkMotion motion, int count)
{
    const bool selected = terminal_->access([&](Terminal& terminal) { return terminal.selectOver(motion, count); });
    updateMarking();
    requestFrame();
    return selected;
}

void TerminalView::swapMark()
{
    terminal_->access([](Terminal& terminal) { terminal.swapMark(); });
    requestFrame();
}

void TerminalView::updateMarking()
{
    const auto marking = terminal_ ? terminal_->access([](Terminal& terminal) { return terminal.marking(); }) : std::nullopt;
    if (marking == marking_)
        return;
    const bool input = marking.has_value() != marking_.has_value();
    marking_ = marking;
    if (input)
        updateInputMethod(Qt::ImEnabled); // Keys are no text to compose now.
    emit markingChanged();
}

void TerminalView::setBackgroundPicture(const BackgroundPicture& picture)
{
    if (picture == background_)
        return;
    background_ = picture;
    repaint();
}

void TerminalView::setBackgroundTransparency(qreal transparency)
{
    if (transparency == transparency_)
        return;
    transparency_ = transparency;
    repaint();
}

void TerminalView::setDimming(qreal dimming)
{
    if (dimming == dimming_)
        return;
    dimming_ = dimming;
    repaint();
}

void TerminalView::setBackgroundArea(const QRectF& area)
{
    if (area == backgroundArea_)
        return;
    backgroundArea_ = area;
    repaint();
}

void TerminalView::setPadding(qreal padding)
{
    padding_ = padding;
    updateGrid();
}

qreal TerminalView::pixelRatio() const
{
    return window() ? window()->effectiveDevicePixelRatio() : qGuiApp->devicePixelRatio();
}

// Whole device pixels in the scene, or characters would be blurred.
QPointF TerminalView::origin() const
{
    const qreal ratio = pixelRatio();
    const QPointF scene = mapToScene({padding_, padding_});
    const QPointF whole(std::round(scene.x() * ratio) / ratio, std::round(scene.y() * ratio) / ratio);
    return QPointF(padding_, padding_ - shift_ / ratio) + whole - scene;
}

QPointF TerminalView::toTerminal(QPointF position) const
{
    return (position - origin()) * pixelRatio();
}

QRectF TerminalView::cellRectangle(int column, int row, int columns) const
{
    const qreal ratio = pixelRatio();
    return {origin() + QPointF(column * grid_.cellWidth, row * grid_.cellHeight) / ratio,
            QSizeF(columns * grid_.cellWidth, grid_.cellHeight) / ratio};
}

void TerminalView::updateMetrics()
{
    const CellMetrics metrics = cellMetrics(font_, pixelRatio(), glyphOptions_);
    if (metrics.width != grid_.cellWidth || metrics.height != grid_.cellHeight) {
        // Columns follow; setting them to none makes updateGrid() see a change.
        grid_ = {0, 0, metrics.width, metrics.height};
        shift_ = nextShift_ = 0;
    }
    updateGrid();
    repaint();
}

void TerminalView::updateGrid()
{
    const qreal ratio = pixelRatio();
    // A view that is not laid out yet keeps the size it has.
    const bool laidOut = width() > 2 * padding_ && height() > 2 * padding_;
    if (!laidOut && grid_.columns > 0)
        return;
    Size size = grid_;
    size.columns = laidOut ? std::max(1, int((width() - 2 * padding_) * ratio / size.cellWidth)) : Size().columns;
    size.rows = laidOut ? std::max(1, int((height() - 2 * padding_) * ratio / size.cellHeight)) : Size().rows;
    if (size == grid_)
        return;
    grid_ = size;
    cursorStays_ = false;
    if (terminal_) {
        terminal_->access([&](Terminal& terminal) { terminal.resize(size); });
        requestFrame();
    }
    emit gridSizeChanged(size);
}

void TerminalView::requestFrame()
{
    frameWanted_ = true;
    // A hidden terminal keeps the announcement open: until its frame is taken
    // the writing thread has nothing more to say.
    if (isVisible())
        polish();
}

void TerminalView::scrollTo(qreal position)
{
    if (!terminal_)
        return;
    nextShift_ = 0;
    terminal_->access([&](Terminal& terminal) { terminal.scrollToRow(qRound64(position * qreal(frame_.totalRows))); });
    requestFrame();
}

void TerminalView::scrollBy(int pixels)
{
    if (!terminal_)
        return;
    const int to = nextShift_ + pixels;
    const int rows = int(std::floor(double(to) / rowPixels()));
    nextShift_ = to - rows * rowPixels();
    if (rows != 0)
        terminal_->access([&](Terminal& terminal) { terminal.scroll(rows); });
    requestFrame();
}

void TerminalView::updatePolish()
{
    if (!terminal_ || !frameWanted_)
        return;
    frameWanted_ = false;
    const terminal_core::Cursor previous = frame_.cursor;
    const bool couldScroll = scrollable();
    const bool wasAtEnd = atEnd();
    const auto range = [this] { return std::tuple(pixelsAbove(), frame_.rows.size(), frame_.totalRows); };
    const auto previousRange = range();
    frame_ = terminal_->takeFrame();
    shift_ = nextShift_ = frame_.rowBelow ? nextShift_ : 0; // Nothing comes after the end.
    if (shift_ == 0)
        frame_.rowBelow.reset(); // Nothing of it shows.
    const bool hadMarked = marking_.value_or(terminal_core::MarkSelection::None) != terminal_core::MarkSelection::None;
    updateMarking();
    if (hadMarked && marking_ == terminal_core::MarkSelection::None)
        emit markedTextGone();
    if (couldScroll != scrollable())
        emit scrollableChanged();
    if (previousRange != range())
        emit scrolled();
    if (std::get<0>(previousRange) != pixelsAbove() && !(wasAtEnd && atEnd()))
        emit browsed();
    if (searching_)
        searchOn(); // There may be output to look through.
    updateLink();
    updateBlinking();
    if (terminal_->access([](Terminal& terminal) { return terminal.holdsFrame(); }))
        holdTimer_.start(holdRetryMs, this);
    else
        holdTimer_.stop();
    if (frame_.nextImageMs >= 0)
        imageTimer_.start(frame_.nextImageMs, Qt::PreciseTimer, this);
    else
        imageTimer_.stop();
    moveCursor(cursorStays_ && previous.visible && wasAtEnd && atEnd());
    if (!(previous == frame_.cursor)) {
        restartCursor();
        if (hasActiveFocus())
            updateInputMethod(Qt::ImCursorRectangle);
        emit cursorMoved();
    }
    repaint();
}

QSGNode* TerminalView::updatePaintNode(QSGNode* node, UpdatePaintNodeData*)
{
    auto* terminal = static_cast<TerminalNode*>(node);
    // Only the cursor looks different.
    if (terminal && !std::exchange(repaints_, false)) {
        terminal->animateCursor(cursorLook());
        return terminal;
    }
    // Hidden terminals keep no graphics memory.
    if (!terminal_ || frame_.rows.isEmpty() || !isVisible()) {
        delete terminal;
        return nullptr;
    }
    if (!terminal)
        terminal = new TerminalNode(window(), GlyphAtlas::forWindow(window()));

    Picture picture;
    picture.frame = frame_;
    picture.font = font_;
    picture.devicePixelRatio = pixelRatio();
    picture.glyphOptions = glyphOptions_;
    if (transparency_ > 0 && glyphOptions_.antialiasing == Antialiasing::ClearType)
        picture.glyphOptions.antialiasing = Antialiasing::Grayscale;
    picture.background = background_;
    picture.transparency = transparency_;
    picture.dimming = dimming_;
    picture.area = backgroundArea_.isEmpty() ? boundingRect() : backgroundArea_;
    picture.origin = origin();
    if (shift_ != 0)
        picture.cells = QRectF(picture.area.x(), picture.origin.y() + shift_ / picture.devicePixelRatio, picture.area.width(),
                               frame_.rows.size() * rowPixels() / picture.devicePixelRatio);
    picture.colors = {frame_.foreground, frame_.background, selectionBackground_, selectionForeground_,
                      matchBackground_, currentMatchBackground_, matchForeground_, minimumContrast_};
    picture.cursorColor = frame_.cursorColor;
    if (link_)
        picture.link = link_->cells;
    picture.cursorStyle = cursorStyle();
    picture.cursorThickness = cursorThickness();
    picture.cursorArea = cursorArea(picture.cursorStyle, {(frame_.cursor.wide ? 2 : 1) * grid_.cellWidth, grid_.cellHeight},
                                    picture.cursorThickness, cursorOptions_.lowBlockPercent);
    picture.blinkOn = blinkOn_;
    if (!composition_.isEmpty()) {
        picture.composition = compositionRow(composition_, frame_.background);
        picture.compositionColumn =
            std::max(0, std::min(frame_.cursor.column, frame_.columns - int(picture.composition->cells.size())));
    }
    terminal->update(picture);
    if (terminal->atlas()->full()) {
        delete terminal;
        terminal = new TerminalNode(window(), GlyphAtlas::forWindow(window()));
        terminal->update(picture);
    }
    terminal->animateCursor(cursorLook());
    return terminal;
}

void TerminalView::repaint()
{
    repaints_ = true;
    update();
}

void TerminalView::updateLink()
{
    std::unique_ptr<Link> link;
    if (terminal_ && hovered_ && control_ && (drag_ == Drag::None || drag_ == Drag::Link)) {
        const QPointF at = toTerminal(*hovered_);
        Link found = terminal_->access([&](Terminal& terminal) {
            return linkAt(frame_, qFloor(at.x() / grid_.cellWidth), qFloor(at.y() / grid_.cellHeight),
                          [&terminal](int column, int row) { return terminal.hyperlinkAt(column, row); });
        });
        if (!found.address.isEmpty())
            link = std::make_unique<Link>(std::move(found));
    }
    if (link ? link_ && *link == *link_ : !link_)
        return;
    link_ = std::move(link);
    updatePointer();
    repaint();
}

void TerminalView::updatePointer(Qt::KeyboardModifiers modifiers)
{
    if (pointerHidden_) {
        setCursor(Qt::BlankCursor);
        return;
    }
    const bool programWants = terminal_ && !(modifiers & Qt::ShiftModifier)
        && terminal_->access([](Terminal& terminal) { return terminal.wantsMouse(); });
    setCursor(link_ ? Qt::PointingHandCursor : programWants ? Qt::ArrowCursor : Qt::IBeamCursor);
}

void TerminalView::updatePointer()
{
    updatePointer(QGuiApplication::keyboardModifiers());
}

void TerminalView::hidePointer()
{
    if (inputOptions_.hidePointerWhileTyping && !std::exchange(pointerHidden_, true))
        updatePointer();
}

void TerminalView::showPointer()
{
    if (std::exchange(pointerHidden_, false))
        updatePointer();
}

bool TerminalView::mayFocusUnderPointer() const
{
    if (!inputOptions_.focusFollowsMouse || !window()->isActive() || QGuiApplication::mouseButtons() != Qt::NoButton)
        return false;
    // Nobody wants to lose what they are typing into a field by touching the mouse.
    const QQuickItem* focused = window()->activeFocusItem();
    if (focused == this || (focused && focused->flags() & ItemAcceptsInputMethod && !qobject_cast<const TerminalView*>(focused)))
        return false;
    return std::ranges::none_of(QGuiApplication::topLevelWindows(),
                                [](const QWindow* window) { return window->isVisible() && window->type() == Qt::Popup; });
}

void TerminalView::updateBlinking()
{
    const int period = blinkPeriod();
    const auto blinks = [](const auto& row) { return row && row->blinks; };
    if (!textBlinks_ || period <= 0 || !(std::ranges::any_of(frame_.rows, blinks) || blinks(frame_.rowBelow))) {
        blinkOn_ = true;
        blinkTimer_.stop();
    } else if (!blinkTimer_.isActive()) {
        blinkTimer_.start(period, this);
    }
}

CursorStyle TerminalView::cursorStyle() const
{
    if (!frame_.cursor.visible || !composition_.isEmpty())
        return CursorStyle::None;
    if (!hasActiveFocus() && cursorOptions_.withoutFocus)
        return *cursorOptions_.withoutFocus;
    const CursorStyle own = cursorOptions_.style;
    if (!cursorOptions_.programsChoose)
        return own;
    using terminal_core::CursorShape;
    switch (frame_.cursor.shape) {
    case CursorShape::Block: return own == CursorStyle::Outline || own == CursorStyle::LowBlock ? own : CursorStyle::Block;
    case CursorShape::Bar: return CursorStyle::Bar;
    case CursorShape::Underline: return own == CursorStyle::DoubleUnderline ? own : CursorStyle::Underline;
    }
    Q_UNREACHABLE_RETURN(own);
}

int TerminalView::cursorThickness() const
{
    // Two of them with something between, however small the cells are.
    const int most = std::max(1, (std::min(grid_.cellWidth, grid_.cellHeight) - 1) / 2);
    return std::clamp(qRound(cursorOptions_.thickness * pixelRatio()), 1, most);
}

CursorLook TerminalView::cursorLook() const
{
    CursorLook look = cursorAnimation_->look();
    if (!cursorOn_)
        look.opacity = 0;
    return look;
}

// `moves`: it went from where the last frame had it, and is not just elsewhere
// because something else is seen.
void TerminalView::moveCursor(bool moves)
{
    cursorStays_ = true;
    const terminal_core::Cursor& cursor = frame_.cursor;
    const qreal ratio = pixelRatio();
    const QRect part = cursorArea(cursorStyle(), {(cursor.wide ? 2 : 1) * grid_.cellWidth, grid_.cellHeight}, cursorThickness(),
                                  cursorOptions_.lowBlockPercent);
    const QRectF cell = cellRectangle(cursor.column, cursor.row);
    const QRectF area(cell.topLeft() + QPointF(part.topLeft()) / ratio, QSizeF(part.size()) / ratio);
    moves = moves && cursor.visible && hasActiveFocus();
    cursorAnimation_->moveTo(area, cell.size(), moves ? cursorOptions_.motion : CursorMotion::Jump);
    runCursorAnimation();
}

void TerminalView::restartCursor()
{
    cursorOn_ = true;
    const double period = blinkPeriod();
    const bool blinking = cursorOptions_.programsChoose ? frame_.cursor.blinking : cursorOptions_.blinking;
    const bool blinks = hasActiveFocus() && blinking && period > 0;
    if (blinks && cursorOptions_.blink == CursorBlink::Blink)
        cursorTimer_.start(int(period), this);
    else
        cursorTimer_.stop();
    if (blinks && cursorOptions_.blink != CursorBlink::Blink)
        cursorAnimation_->blink(cursorOptions_.blink, period / 1000);
    else
        cursorAnimation_->stopBlinking();
    runCursorAnimation();
    update();
}

void TerminalView::runCursorAnimation()
{
    const bool runs = cursorAnimation_->active() && isVisible();
    if (runs == (cursorTicks_.state() == QAbstractAnimation::Running))
        return;
    if (!runs)
        return cursorTicks_.stop();
    cursorTime_.start();
    cursorTicks_.start();
}

void TerminalView::animateCursor()
{
    cursorAnimation_->advance(double(cursorTime_.nsecsElapsed()) / 1e9);
    cursorTime_.start();
    runCursorAnimation();
    update();
}

void TerminalView::timerEvent(QTimerEvent* event)
{
    if (event->timerId() == cursorTimer_.timerId()) {
        const bool on = !cursorOn_;
        restartCursor(); // The system's pace may be another one by now.
        cursorOn_ = on || !cursorTimer_.isActive();
        update();
    } else if (event->timerId() == blinkTimer_.timerId()) {
        blinkOn_ = !blinkOn_;
        blinkTimer_.stop();
        if (isVisible()) // Else when it has a frame to show again.
            updateBlinking();
        repaint();
    } else if (event->timerId() == searchTimer_.timerId()) {
        searchOn();
    } else if (event->timerId() == holdTimer_.timerId()) {
        holdTimer_.stop();
        requestFrame();
    } else if (event->timerId() == imageTimer_.timerId()) {
        imageTimer_.stop();
        requestFrame();
    } else if (event->timerId() == selectionTimer_.timerId()) {
        const bool more = terminal_ && terminal_->access([this](Terminal& terminal) {
            if (terminal.selectionScroll() == 0)
                return false;
            terminal.scrollSelection(toTerminal(pointer_), rectangle_, shift_);
            return true;
        });
        if (more)
            requestFrame();
        else
            selectionTimer_.stop();
    } else {
        QQuickItem::timerEvent(event);
    }
}

bool TerminalView::event(QEvent* event)
{
    if (event->type() == QEvent::ApplicationFontChange || event->type() == QEvent::DevicePixelRatioChange)
        updateMetrics();
    // Qt asks for a menu after a click of the right button, whoever got that.
    if (event->type() == QEvent::ContextMenu && programTookClick_
        && static_cast<QContextMenuEvent*>(event)->reason() == QContextMenuEvent::Mouse) {
        event->accept();
        return true;
    }
    return QQuickItem::event(event);
}

void TerminalView::sendKey(const QKeyEvent& event, KeyInput::Action action)
{
    KeyInput input{action,       Qt::Key(event.key()),     event.modifiers(),
                   event.text(), event.nativeScanCode(), event.nativeVirtualKey()};
    // Only Windows reports AltGr as these two, and there this is the right Alt.
    constexpr quint32 altGr = 0x40;
    constexpr auto ctrlAlt = Qt::ControlModifier | Qt::AltModifier;
    input.isCtrlAlt = !inputOptions_.ctrlAltIsAltGr && (event.modifiers() & ctrlAlt) == ctrlAlt
        && !(event.nativeModifiers() & altGr);
    const bool modifierOnly = event.key() == Qt::Key_Shift || event.key() == Qt::Key_Control
        || event.key() == Qt::Key_Alt || event.key() == Qt::Key_Meta || event.key() == Qt::Key_AltGr;
    const bool typed = action != KeyInput::Action::Release && !modifierOnly;
    if (typed)
        hidePointer();
    terminal_->access([&](Terminal& terminal) {
        terminal.sendKey(input);
        if (typed) {
            if (inputOptions_.scrollOnInput)
                terminal.scrollToBottom();
            terminal.clearSelection();
        }
    });
    for (const auto& companion : std::as_const(companions_)) {
        if (const auto terminal = companion.lock())
            terminal->access([&](Terminal& other) { other.sendKey(input); });
    }
    if (typed) {
        restartCursor();
        requestFrame();
    }
}

void TerminalView::keyPressEvent(QKeyEvent* event)
{
    if (!terminal_)
        return QQuickItem::keyPressEvent(event);
    if (event->key() == Qt::Key_Control) {
        control_ = true;
        updateLink();
    }
    event->accept();
    // One that was pressed for a command, or elsewhere, and is still down now
    // that the command is done is no input.
    if (marking_ || (event->isAutoRepeat() && !sentKeys_.contains(event->nativeScanCode())))
        return;
    sentKeys_ << event->nativeScanCode();
    sendKey(*event, event->isAutoRepeat() ? KeyInput::Action::Repeat : KeyInput::Action::Press);
}

void TerminalView::keyReleaseEvent(QKeyEvent* event)
{
    if (!terminal_)
        return QQuickItem::keyReleaseEvent(event);
    if (event->key() == Qt::Key_Control && !event->isAutoRepeat()) {
        control_ = false;
        updateLink();
    }
    // Qt reports a release before every repeat; the key is still down. One
    // that was pressed for a command is none of the program's business.
    if (!event->isAutoRepeat() && sentKeys_.remove(event->nativeScanCode()))
        sendKey(*event, KeyInput::Action::Release);
    event->accept();
}

void TerminalView::inputMethodEvent(QInputMethodEvent* event)
{
    composition_ = event->preeditString();
    if (!marking_ && !(composition_.isEmpty() && event->commitString().isEmpty()))
        hidePointer();
    if (terminal_ && !marking_ && !event->commitString().isEmpty()) {
        terminal_->access([&](Terminal& terminal) {
            terminal.sendText(event->commitString());
            if (inputOptions_.scrollOnInput)
                terminal.scrollToBottom();
        });
        for (const auto& companion : std::as_const(companions_)) {
            if (const auto terminal = companion.lock())
                terminal->access([&](Terminal& other) { other.sendText(event->commitString()); });
        }
        requestFrame();
    }
    restartCursor();
    repaint();
    event->accept();
}

QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImEnabled: return terminal_ != nullptr && !marking_;
    case Qt::ImCursorRectangle: return cursorRectangle();
    case Qt::ImFont: return font_;
    case Qt::ImHints: return int(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase | Qt::ImhMultiLine);
    default: return QQuickItem::inputMethodQuery(query);
    }
}

bool TerminalView::sendMouse(MouseInput::Action action, Qt::MouseButton button, Qt::KeyboardModifiers modifiers,
                             QPointF position)
{
    const MouseInput input{action, toInput(button), modifiers, toTerminal(position)};
    return terminal_->access([&](Terminal& terminal) { return terminal.sendMouse(input); });
}

void TerminalView::mousePressEvent(QMouseEvent* event)
{
    showPointer();
    forceActiveFocus(Qt::MouseFocusReason);
    if (!terminal_)
        return;
    pointer_ = event->position();
    const Qt::MouseButton button = event->button();
    if (button == Qt::RightButton)
        programTookClick_ = false;
    // Another button must not interrupt an active local selection or link press.
    if (drag_ != Drag::None)
        return;
    // Before the program, or there would be no way to open its links.
    if (programButtons_ == Qt::NoButton && button == Qt::LeftButton && event->modifiers() & Qt::ControlModifier) {
        hovered_ = pointer_;
        control_ = true;
        updateLink();
        if (link_) {
            drag_ = Drag::Link;
            dragButton_ = button;
            pressedLink_ = link_->address;
            return;
        }
    }
    // Shift takes the pointer back from a program that uses it itself.
    if (!(event->modifiers() & Qt::ShiftModifier)
        && sendMouse(MouseInput::Action::Press, button, event->modifiers(), pointer_)) {
        programButtons_ |= button;
        if (button == Qt::RightButton)
            programTookClick_ = true;
        return;
    }
    if (programButtons_ != Qt::NoButton)
        return;
    if (button != Qt::LeftButton) {
        clickButtons_ |= button;
        return;
    }
    drag_ = Drag::Selection;
    dragButton_ = button;
    altClick_ = inputOptions_.altClickMovesCursor && !marking_ && (event->modifiers() & ~Qt::KeypadModifier) == Qt::AltModifier;
    const qint64 interval = QGuiApplication::styleHints()->mouseDoubleClickInterval();
    terminal_->access([&](Terminal& terminal) {
        terminal.pressSelection(toTerminal(pointer_), qint64(event->timestamp()) * 1'000'000, interval * 1'000'000, shift_);
    });
    updateMarking();
    requestFrame();
}

void TerminalView::mouseDoubleClickEvent(QMouseEvent* event)
{
    // Qt sends this in addition to the second press; the terminal counts.
    event->accept();
}

void TerminalView::mouseMoveEvent(QMouseEvent* event)
{
    showPointer();
    pointer_ = event->position();
    if (programButtons_ != Qt::NoButton) {
        const Qt::MouseButtons held = programButtons_ & event->buttons();
        const auto button = held & Qt::LeftButton ? Qt::LeftButton
            : held & Qt::MiddleButton             ? Qt::MiddleButton
            : held & Qt::RightButton              ? Qt::RightButton
                                                  : Qt::NoButton;
        if (button != Qt::NoButton)
            (void)sendMouse(MouseInput::Action::Move, button, event->modifiers(), pointer_);
    } else if (drag_ == Drag::Selection) {
        rectangle_ = event->modifiers() & Qt::AltModifier;
        const bool scrolls = terminal_->access([&](Terminal& terminal) {
            terminal.dragSelection(toTerminal(pointer_), rectangle_, shift_);
            altClick_ = altClick_ && !terminal.hasSelection(); // Also when it is dragged back to nothing.
            return terminal.selectionScroll() != 0;
        });
        updateMarking();
        if (scrolls && !selectionTimer_.isActive())
            selectionTimer_.start(selectionScrollMs, this);
        requestFrame();
    }
}

void TerminalView::mouseReleaseEvent(QMouseEvent* event)
{
    showPointer();
    pointer_ = event->position();
    if (!terminal_) {
        drag_ = Drag::None;
        dragButton_ = Qt::NoButton;
        programButtons_ = Qt::NoButton;
        clickButtons_ = Qt::NoButton;
        selectionTimer_.stop();
        return;
    }
    const Qt::MouseButton button = event->button();
    if (programButtons_.testFlag(button)) {
        programButtons_.setFlag(button, false);
        (void)sendMouse(MouseInput::Action::Release, button, event->modifiers(), pointer_);
        return;
    }
    if (drag_ != Drag::None) {
        if (button != dragButton_) {
            clickButtons_.setFlag(button, false);
            return;
        }
        const Drag drag = std::exchange(drag_, Drag::None);
        dragButton_ = Qt::NoButton;
        selectionTimer_.stop();
        if (drag == Drag::Link) {
            hovered_ = pointer_;
            updateLink();
            if (link_ && link_->address == pressedLink_)
                emit linkActivated(pressedLink_);
            return;
        }
        if (drag == Drag::Selection) {
            bool moved = false;
            const bool any = terminal_->access([&](Terminal& terminal) {
                terminal.releaseSelection();
                moved = altClick_ && !terminal.hasSelection() && terminal.moveCursorTo(toTerminal(pointer_), shift_);
                return terminal.hasSelection();
            });
            if (moved)
                return;
            if (any) {
                emit selected();
                return;
            }
        }
        emit clicked(button, pointer_);
        return;
    }
    if (clickButtons_.testFlag(button)) {
        clickButtons_.setFlag(button, false);
        if (programButtons_ == Qt::NoButton)
            emit clicked(button, pointer_);
    }
}

void TerminalView::mouseUngrabEvent()
{
    if (terminal_ && drag_ == Drag::Selection)
        terminal_->access([](Terminal& terminal) { terminal.releaseSelection(); });
    drag_ = Drag::None;
    dragButton_ = Qt::NoButton;
    programButtons_ = Qt::NoButton;
    clickButtons_ = Qt::NoButton;
    selectionTimer_.stop();
}

void TerminalView::hoverEnterEvent(QHoverEvent* event)
{
    hoverMoveEvent(event);
}

void TerminalView::hoverMoveEvent(QHoverEvent* event)
{
    // Qt also sends these when something moves under a pointer that rests.
    const bool moved = event->position() != event->oldPosF();
    const bool programWants = terminal_ && !(event->modifiers() & Qt::ShiftModifier)
        && terminal_->access([](Terminal& terminal) { return terminal.wantsMouse(); });
    hovered_ = event->position();
    control_ = event->modifiers() & Qt::ControlModifier;
    if (moved)
        pointerHidden_ = false;
    if (moved && mayFocusUnderPointer())
        forceActiveFocus(Qt::MouseFocusReason);
    updateLink();
    updatePointer(event->modifiers());
    if (programWants && moved)
        (void)sendMouse(MouseInput::Action::Move, Qt::NoButton, event->modifiers(), event->position());
}

void TerminalView::hoverLeaveEvent(QHoverEvent*)
{
    showPointer();
    hovered_.reset();
    updateLink();
}

void TerminalView::wheelEvent(QWheelEvent* event)
{
    showPointer();
    if (!terminal_)
        return QQuickItem::wheelEvent(event);
    const bool programHasMouse = !marking_ && terminal_->access([](Terminal& terminal) { return terminal.wantsMouse(); });
    if (inputOptions_.ctrlWheelZooms && event->modifiers() == Qt::ControlModifier && !programHasMouse) {
        zoomRest_ += event->angleDelta().y();
        const int steps = zoomRest_ / wheelStep;
        zoomRest_ -= steps * wheelStep;
        if (steps != 0)
            setZoom(zoom_ + steps);
        event->accept();
        return;
    }
    const bool alt = event->modifiers() & Qt::AltModifier;
    const double speed = inputOptions_.wheelSpeed * (alt ? inputOptions_.fastWheelSpeed : 1);
    // On Windows and X11 Qt turns the wheel sideways while Alt is held.
    const auto upright = [alt](const QPoint& delta) { return alt && delta.y() == 0 ? delta.transposed() : delta; };
    const auto canScroll = [&](double up) {
        return frameWanted_ || (up > 0 ? pixelsAbove() > 0 : pixelsBelow() > 0 || nextShift_ != 0);
    };
    const QPoint pixelDelta = upright(event->pixelDelta());
    MouseInput input{MouseInput::Action::Press, {}, event->modifiers(), toTerminal(event->position())};

    if (!pixelDelta.isNull()) {
        wheelRest_ = {};
        QPointF delta = QPointF(pixelDelta) * pixelRatio();
        const double cellH = std::max(1, grid_.cellHeight);
        const double cellW = std::max(1, grid_.cellWidth);
        bool scrollback = false;
        bool handled = false;
        bool sent = false;
        terminal_->access([&](Terminal& terminal) {
            const bool program = !marking_ && terminal.wantsMouse() && !(event->modifiers() & Qt::ShiftModifier);
            const bool altScroll = !marking_ && !program && !terminal.wantsMouse() && terminal.alternateScreen();
            const WheelMode mode = program ? WheelMode::Program : altScroll ? WheelMode::AltScroll : WheelMode::Scrollback;
            if (std::exchange(wheelMode_, mode) != mode)
                pixelRest_ = {};
            if (!program)
                delta *= speed;
            if (!program && !altScroll) {
                scrollback = true;
                return;
            }
            pixelRest_.ry() += delta.y();
            const int stepsY = int(std::trunc(pixelRest_.y() / cellH));
            pixelRest_.ry() -= stepsY * cellH;
            int stepsX = 0;
            if (program) {
                pixelRest_.rx() += delta.x();
                stepsX = int(std::trunc(pixelRest_.x() / cellW));
                pixelRest_.rx() -= stepsX * cellW;
            } else {
                pixelRest_.setX(0);
            }
            handled = program;
            if (stepsY != 0) {
                input.button = stepsY > 0 ? MouseInput::Button::WheelUp : MouseInput::Button::WheelDown;
                bool used = true;
                for (int i = 0; used && i < std::abs(stepsY); ++i)
                    used = terminal.sendMouse(input);
                sent = sent || used;
                handled = handled || used;
            } else if (altScroll && delta.y() != 0) {
                handled = true;
            }
            if (stepsX != 0 && program) {
                input.button = stepsX > 0 ? MouseInput::Button::WheelLeft : MouseInput::Button::WheelRight;
                for (int i = 0; i < std::abs(stepsX); ++i)
                    sent = terminal.sendMouse(input) || sent;
            }
        });
        if (scrollback) {
            if (delta.y() == 0 || !canScroll(delta.y())) {
                pixelRest_.setY(0);
                event->ignore();
                return;
            }
            pixelRest_.ry() += delta.y();
            const int up = int(std::trunc(pixelRest_.y()));
            pixelRest_.ry() -= up;
            if (up != 0) {
                int move = -up;
                if (!frameWanted_)
                    move = int(std::clamp<qint64>(move, -pixelsAbove(), pixelsBelow()));
                if (move != 0)
                    scrollBy(move);
            }
            event->accept();
            return;
        }
        if (sent)
            requestFrame();
        event->setAccepted(handled);
        return;
    }

    pixelRest_ = {};
    const QPoint angleDelta = upright(event->angleDelta());
    if (angleDelta.isNull()) {
        event->ignore();
        return;
    }
    const int wanted = QGuiApplication::styleHints()->wheelScrollLines();
    const int lines = wanted < 0 ? grid_.rows : wanted; // Windows can turn whole pages.
    int rows = 0;
    bool handled = false;
    bool sent = false;
    terminal_->access([&](Terminal& terminal) {
        const bool program = !marking_ && terminal.wantsMouse() && !(event->modifiers() & Qt::ShiftModifier);
        const bool altScroll = !marking_ && !program && !terminal.wantsMouse() && terminal.alternateScreen();
        const WheelMode mode = program ? WheelMode::Program : altScroll ? WheelMode::AltScroll : WheelMode::Scrollback;
        if (std::exchange(wheelMode_, mode) != mode)
            wheelRest_ = {};
        if (!program && !altScroll) {
            if (angleDelta.y() == 0 || !canScroll(angleDelta.y())) {
                wheelRest_.setY(0);
                return;
            }
            handled = true;
        } else {
            handled = program || angleDelta.y() != 0;
        }
        wheelRest_.ry() += angleDelta.y() * (program ? 1 : speed);
        if (program)
            wheelRest_.rx() += angleDelta.x();
        else
            wheelRest_.setX(0);
        // Whole steps; dividing the point itself would round.
        const QPoint steps(int(wheelRest_.x() / wheelStep), int(wheelRest_.y() / wheelStep));
        wheelRest_ -= QPointF(steps) * wheelStep;
        if (steps.y() != 0) {
            input.button = steps.y() > 0 ? MouseInput::Button::WheelUp : MouseInput::Button::WheelDown;
            // A program with the mouse decides itself how far a step goes.
            const int count = std::abs(steps.y()) * (program ? 1 : lines);
            // With Shift nothing scrolls in a program that has the mouse.
            bool used = program || !terminal.wantsMouse();
            for (int i = 0; used && i < count; ++i)
                used = terminal.sendMouse(input);
            sent = sent || used;
            if (!used) {
                if (canScroll(steps.y())) {
                    rows = -steps.y() * lines;
                    handled = true;
                } else {
                    handled = false;
                }
            }
        }
        if (steps.x() != 0 && program) {
            input.button = steps.x() > 0 ? MouseInput::Button::WheelLeft : MouseInput::Button::WheelRight;
            for (int i = 0; i < std::abs(steps.x()); ++i)
                sent = terminal.sendMouse(input) || sent;
        }
    });
    if (sent)
        requestFrame();
    event->setAccepted(handled);
    if (rows != 0)
        emit wheelTurned(rows);
}

void TerminalView::focusInEvent(QFocusEvent* event)
{
    QQuickItem::focusInEvent(event);
    if (terminal_)
        terminal_->access([](Terminal& terminal) { terminal.sendFocus(true); });
    restartCursor();
    repaint();
}

void TerminalView::focusOutEvent(QFocusEvent* event)
{
    QQuickItem::focusOutEvent(event);
    if (terminal_)
        terminal_->access([](Terminal& terminal) { terminal.sendFocus(false); });
    showPointer();
    composition_.clear();
    sentKeys_.clear();
    control_ = false;
    updateLink();
    restartCursor();
    repaint();
}

void TerminalView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    updateGrid();
    repaint();
}

void TerminalView::itemChange(ItemChange change, const ItemChangeData& value)
{
    if (change == ItemDevicePixelRatioHasChanged || (change == ItemSceneChange && value.window))
        updateMetrics();
    if (change == ItemVisibleHasChanged) {
        cursorStays_ = false;
        runCursorAnimation();
        if (value.boolValue)
            requestFrame();
        repaint(); // Hidden, it gives up its nodes in updatePaintNode().
    }
    QQuickItem::itemChange(change, value);
}

} // namespace terminal_view
