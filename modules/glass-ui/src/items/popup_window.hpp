// SPDX-License-Identifier: MIT
#pragma once

#include <QPointer>
#include <QQuickItem>

namespace glass_ui {

// In the background of a popup that is a window of its own, for what Qt does
// not do for such a window:
// - It puts the window where the popup fits on the screen. Qt takes the
//   position of the window, with the room for the shadow, for the popup's.
// - While the popup fades away, the mouse and the keyboard are no longer its.
// - A click in a menu does not make it the active window.
// - A press outside closes it, with the menus it belongs to, and goes nowhere
//   else, but the right button opens the menu of what is there right away.
// - It tells what becomes of a press that was made before the window came. Qt
//   sends the pointer to the popup from then on, whose items know of no press.
class PopupWindow : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QObject* popup MEMBER popup_ WRITE setPopup NOTIFY popupChanged REQUIRED FINAL)
    // To the other side of its parent where there is no room below.
    Q_PROPERTY(bool flipsUp MEMBER flipsUp_ FINAL)
    // The position asked for is that of its lower edge. It cannot be reckoned
    // from the height in QML: as its window changes the size, Qt puts back the
    // position that the popup had before.
    Q_PROPERTY(bool above MEMBER above_ FINAL)
    // Whether it has all it needs to show itself. Until it has drawn that, the
    // window is kept off the screen.
    Q_PROPERTY(bool ready MEMBER ready_ WRITE setReady FINAL)
    // How large the popup can be: as wide as its screen, and as high as the
    // highest window of the application: longer lists scroll.
    Q_PROPERTY(QSizeF available READ available NOTIFY availableChanged FINAL)
public:
    explicit PopupWindow(QQuickItem* parent = nullptr);

    void setPopup(QObject* popup);
    void setReady(bool ready);
    QSizeF available() const { return available_; }

signals:
    void popupChanged();
    void availableChanged();
    void heldMoved(QPointF at); // On the screen.
    void letGo();

protected:
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    bool eventFilter(QObject* object, QEvent* event) override;

private slots:
    // Reckons what is available, which the size of the popup follows; so it
    // must not be asked for by a change of that size, as place() is.
    void measure();
    void place();
    void leave();

private:
    [[nodiscard]] QRectF bounds() const;
    void attach();
    void uncover();
    bool isOutsideOfAll(QPointF at) const; // Also of the menus it belongs to.
    bool triggerMenuAt(QPointF at) const;
    void closeAll();

    QPointer<QObject> popup_;
    QPointer<QQuickWindow> placed_;
    bool flipsUp_ = false;
    bool above_ = false;
    bool ready_ = true;
    int showing_ = 0; // Counts the times it was in a window.
    bool leaving_ = false;
    bool pressedHere_ = false;
    QSizeF available_{1e6, 1e6};
};

} // namespace glass_ui
