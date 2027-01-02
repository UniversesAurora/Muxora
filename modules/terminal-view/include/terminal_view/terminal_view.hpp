#pragma once

#include <terminal_core/shared_terminal.hpp>
#include <terminal_view/background_picture.hpp>
#include <terminal_view/cursor_options.hpp>
#include <terminal_view/glyph_options.hpp>
#include <terminal_view/input_options.hpp>

#include <QBasicTimer>
#include <QElapsedTimer>
#include <QFont>
#include <QQuickItem>
#include <QVariantAnimation>
#include <memory>
#include <optional>

namespace terminal_view {

namespace detail {
class CursorAnimation;
struct CursorLook;
struct Link;
}

// Shows a terminal and sends it what the user types, points at and scrolls.
// Where output comes from, menus and the clipboard are up to its owner.
class TerminalView : public QQuickItem {
    Q_OBJECT
    // For a scroll bar: whether there is history, whether its end is shown, and
    // which part of history and screen is, from 0 to 1.
    Q_PROPERTY(bool scrollable READ scrollable NOTIFY scrollableChanged)
    Q_PROPERTY(qreal scrollPosition READ scrollPosition NOTIFY scrolled)
    Q_PROPERTY(qreal scrollSize READ scrollSize NOTIFY scrolled)
    // For what lies over the text and should not cover this.
    Q_PROPERTY(QRectF cursorRectangle READ cursorRectangle NOTIFY cursorMoved)

public:
    explicit TerminalView(QQuickItem* parent = nullptr);
    ~TerminalView() override;

    void setTerminal(std::shared_ptr<terminal_core::SharedTerminal> terminal);
    [[nodiscard]] const std::shared_ptr<terminal_core::SharedTerminal>& terminal() const { return terminal_; }
    void setAccessibleName(const QString& name);

    // Others that get what is typed here too, each in the way its program
    // wants it.
    void setCompanions(QList<std::weak_ptr<terminal_core::SharedTerminal>> terminals) { companions_ = std::move(terminals); }

    void setFont(const QFont& font);
    [[nodiscard]] const QFont& font() const { return font_; }
    // For this view alone, in points on top of the font's size.
    void setZoom(double points);
    void setGlyphOptions(const GlyphOptions& options);
    void setInputOptions(const InputOptions& options);
    // See Terminal::selectWordAt().
    bool selectWordAt(QPointF position);
    // A zero foreground keeps the text's own colours.
    void setSelectionColors(terminal_core::Rgb background, terminal_core::Rgb foreground);
    void setMatchColors(terminal_core::Rgb background, terminal_core::Rgb current, terminal_core::Rgb foreground);
    [[nodiscard]] const BackgroundPicture& backgroundPicture() const { return background_; }
    void setBackgroundPicture(const BackgroundPicture& picture);
    // How much the background, with its picture, lets through of what is behind
    // the window, from 0 to 1. The window has to have an alpha channel. Text is
    // smoothed in grey then: a pixel of the window has only one opacity.
    void setBackgroundTransparency(qreal transparency);
    [[nodiscard]] qreal backgroundTransparency() const { return transparency_; }
    // How much all that is on the background fades into it, from 0 to 1.
    void setDimming(qreal dimming);
    [[nodiscard]] qreal dimming() const { return dimming_; }
    // Where the background goes, in item units, when that is not the item: the
    // cells keep to the item. Empty for the item.
    void setBackgroundArea(const QRectF& area);
    // Free space around the cells, in item units.
    void setPadding(qreal padding);
    void setCursorOptions(const CursorOptions& options);
    // What text has at least against its background, as WCAG defines contrast;
    // 1 shows the colours as they are.
    void setMinimumContrast(double contrast);
    void setTextBlinking(bool blinking); // Where programs want it.

    // Cells that fit now; at least one.
    [[nodiscard]] const terminal_core::Size& gridSize() const { return grid_; }
    [[nodiscard]] QRectF cellRectangle(int column, int row, int columns = 1) const;

    // What is selected, as HTML that looks as it does here.
    [[nodiscard]] QString selectedHtml(const terminal_core::Terminal& terminal) const;

    // Marks where the terminal has the text and goes to the newest place. That
    // takes a while; searchChanged() tells of what was found. An empty text
    // ends it. While marking, it goes to the next place above or below instead.
    void search(const terminal_core::SearchPattern& pattern, bool newer = false);
    void selectMatch(bool newer);
    [[nodiscard]] const terminal_core::SearchProgress& searchProgress() const { return searchProgress_; }

    // The user goes through the text with keys, see Terminal::startMarking().
    // Until that ends, nothing that is typed or clicked reaches the program.
    void startMarking();
    void stopMarking();
    [[nodiscard]] const std::optional<terminal_core::MarkSelection>& marking() const { return marking_; }
    // These only while marking.
    void moveMark(terminal_core::MarkMotion motion, int count = 1);
    bool moveMark(const terminal_core::MarkCharacter& wanted, int count = 1, bool again = false);
    void selectFromMark(terminal_core::MarkSelection selection);
    bool selectWordAtMark(bool big = false);
    bool selectOver(terminal_core::MarkMotion motion, int count = 1);
    void swapMark();

    [[nodiscard]] bool scrollable() const { return frame_.totalRows > frame_.rows.size(); }
    [[nodiscard]] bool atEnd() const { return frame_.firstRow + frame_.rows.size() >= frame_.totalRows; }
    [[nodiscard]] qreal scrollPosition() const { return scrollable() ? qreal(pixelsAbove()) / qreal(frame_.totalRows * rowPixels()) : 0; }
    [[nodiscard]] qreal scrollSize() const { return scrollable() ? qreal(frame_.rows.size()) / qreal(frame_.totalRows) : 1; }
    [[nodiscard]] QRectF cursorRectangle() const { return cellRectangle(frame_.cursor.column, frame_.cursor.row); }
    Q_INVOKABLE void scrollTo(qreal position);
    // In device pixels, so also to a place between two rows, down if positive.
    void scrollBy(int pixels);
    [[nodiscard]] int rowPixels() const { return grid_.cellHeight; }
    // Out of sight above and below, in device pixels.
    [[nodiscard]] qint64 pixelsAbove() const { return frame_.firstRow * rowPixels() + shift_; }
    [[nodiscard]] qint64 pixelsBelow() const { return (frame_.totalRows - frame_.rows.size()) * rowPixels() - pixelsAbove(); }

    [[nodiscard]] QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

signals:
    // The terminal already has the new size; the program still needs it.
    void gridSizeChanged(const terminal_core::Size& size);
    // The user finished selecting something.
    void selected();
    // A click that neither the program nor selecting used, at item units.
    void clicked(Qt::MouseButton button, QPointF position);
    void searchChanged();
    void markingChanged();
    // The text that was selected while marking is not there any more.
    void markedTextGone();
    // The wheel wants to see so many rows further down, or up if negative. Who
    // shows the view scrolls it there, as smoothly as all else.
    void wheelTurned(int rows);
    void scrollableChanged();
    void scrolled();
    // Somewhere else in the history is seen; not just more output at its end.
    void browsed();
    void cursorMoved();
    // Ctrl and a click on a link. The address is whatever the program wrote.
    void linkActivated(const QString& address);

protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void timerEvent(QTimerEvent* event) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void updatePolish() override;
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData* data) override;

private:
    [[nodiscard]] qreal pixelRatio() const;
    [[nodiscard]] QPointF origin() const;
    [[nodiscard]] QPointF toTerminal(QPointF position) const;
    void updateGrid();
    void updateMetrics();
    void requestFrame();
    void searchOn();
    void updateMarking();
    void repaint(); // All of it, where update() only gives the cursor another look.
    void useCursorOptions();
    [[nodiscard]] CursorStyle cursorStyle() const;
    void moveCursor(bool moves);
    void restartCursor();
    void runCursorAnimation();
    void animateCursor();
    [[nodiscard]] int cursorThickness() const;
    [[nodiscard]] detail::CursorLook cursorLook() const;
    [[nodiscard]] bool mayFocusUnderPointer() const;
    void updateBlinking();
    void updateLink();
    void updatePointer(Qt::KeyboardModifiers modifiers);
    void updatePointer();
    void hidePointer();
    void showPointer();
    void sendKey(const QKeyEvent& event, terminal_core::KeyInput::Action action);
    [[nodiscard]] bool sendMouse(terminal_core::MouseInput::Action action, Qt::MouseButton button,
                                 Qt::KeyboardModifiers modifiers, QPointF position);

    std::shared_ptr<terminal_core::SharedTerminal> terminal_;
    QList<std::weak_ptr<terminal_core::SharedTerminal>> companions_;
    terminal_core::Frame frame_;
    terminal_core::Size grid_;
    QFont chosenFont_;
    QFont font_; // With the zoom.
    double zoom_ = 0;
    int zoomRest_ = 0; // Of the wheel.
    GlyphOptions glyphOptions_;
    InputOptions inputOptions_;
    BackgroundPicture background_;
    qreal dimming_ = 0;
    qreal transparency_ = 0;
    QRectF backgroundArea_;
    qreal padding_ = 0;
    terminal_core::Rgb selectionBackground_ = 0xff264f78;
    terminal_core::Rgb selectionForeground_ = 0;
    terminal_core::Rgb matchBackground_ = 0xffffe082;
    terminal_core::Rgb currentMatchBackground_ = 0xfff2a57e;
    terminal_core::Rgb matchForeground_ = 0xff000000;
    double minimumContrast_ = 1;
    bool searching_ = false;
    bool goesToMatch_ = false; // As soon as one is known.
    bool matchBelow_ = false;  // Which way.
    std::optional<terminal_core::MarkSelection> marking_;
    QSet<quint32> sentKeys_; // Those down that the program knows of, by scan code.
    terminal_core::SearchProgress searchProgress_;
    QBasicTimer searchTimer_;
    QString composition_;

    bool frameWanted_ = true;
    bool repaints_ = true;
    CursorOptions cursorOptions_;
    bool cursorStays_ = false; // The last frame had it in the same grid.
    std::unique_ptr<detail::CursorAnimation> cursorAnimation_;
    QVariantAnimation cursorTicks_; // For each frame that Qt Quick draws meanwhile.
    QElapsedTimer cursorTime_;
    bool cursorOn_ = true;
    QBasicTimer cursorTimer_;
    bool textBlinks_ = true;
    bool blinkOn_ = true; // Text that blinks.
    QBasicTimer blinkTimer_;
    QBasicTimer holdTimer_;
    QBasicTimer imageTimer_; // For animated ones.
    QBasicTimer selectionTimer_;
    // What a locally handled button does: selects text or opens a link.
    enum class Drag : quint8 { None, Selection, Link };
    Drag drag_ = Drag::None;
    Qt::MouseButton dragButton_ = Qt::NoButton;
    Qt::MouseButtons programButtons_;
    Qt::MouseButtons clickButtons_; // Non-left presses accepted as local clicks.
    bool programTookClick_ = false;
    bool altClick_ = false; // So far.
    bool pointerHidden_ = false;
    QPointF pointer_;
    // The link under the pointer while Ctrl is down.
    std::unique_ptr<detail::Link> link_;
    QString pressedLink_; // Its address then; the program may change it.
    std::optional<QPointF> hovered_;
    bool control_ = false;
    bool rectangle_ = false;
    enum class WheelMode : quint8 { None, Scrollback, AltScroll, Program };
    WheelMode wheelMode_ = WheelMode::None;
    QPointF wheelRest_;
    QPointF pixelRest_;
    int shift_ = 0; // How far the rows of `frame_` are moved up, in device pixels; less than a row.
    int nextShift_ = 0; // With the next frame.
};

} // namespace terminal_view
