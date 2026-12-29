// SPDX-License-Identifier: MIT
#include "popup_window.hpp"

#include "../platform/window_cloak.hpp"
#include <glass_ui/context_menu.hpp>

#include <QGuiApplication>
#include <QQuickWindow>
#include <QRunnable>
#include <QScreen>
#include <QtGui/private/qguiapplication_p.h>
#include <QtQuick/private/qquicklistview_p.h>
#include <QtQuickTemplates2/private/qquickmenu_p.h>
#include <QtQuickTemplates2/private/qquickmenuitem_p.h>
#include <QtQuickTemplates2/private/qquickpopup_p_p.h>
#include <QtQuickTemplates2/private/qquickpopupwindow_p_p.h>

namespace glass_ui {

PopupWindow::PopupWindow(QQuickItem* parent)
    : QQuickItem(parent)
{
}

void PopupWindow::setPopup(QObject* popup)
{
    Q_ASSERT(!popup_ && qobject_cast<QQuickPopup*>(popup));
    popup_ = popup;
    // Queued because QQuickPopupWindow::resizeEvent temporarily replaces
    // popupPrivate->x/y with window coordinates before emitting widthChanged/heightChanged.
    connect(static_cast<QQuickPopup*>(popup), &QQuickPopup::widthChanged, this, &PopupWindow::place, Qt::QueuedConnection);
    connect(static_cast<QQuickPopup*>(popup), &QQuickPopup::heightChanged, this, &PopupWindow::place, Qt::QueuedConnection);
    // Its size is asked for before there is a window.
    connect(static_cast<QQuickPopup*>(popup), &QQuickPopup::aboutToShow, this, &PopupWindow::measure);
    connect(static_cast<QQuickPopup*>(popup), &QQuickPopup::aboutToShow, this, &PopupWindow::place);
    connect(static_cast<QQuickPopup*>(popup), &QQuickPopup::aboutToShow, this, [this] { leaving_ = pressedHere_ = false; });
    connect(static_cast<QQuickPopup*>(popup), &QQuickPopup::aboutToHide, this, &PopupWindow::leave);
    // Qt forgets to hide the window of a submenu that goes after the menu it
    // belongs to: it has no transient parent any more. The window is not seen,
    // but Qt goes on giving all input to it.
    connect(static_cast<QQuickPopup*>(popup), &QQuickPopup::closed, this, [popup] {
        if (auto* own = QQuickPopupPrivate::get(static_cast<QQuickPopup*>(popup))->popupWindow)
            own->hide();
    });
    attach();
    emit popupChanged();
}

void PopupWindow::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemSceneChange)
        attach();
}

void PopupWindow::attach()
{
    // Before its first time in a window of its own, Qt puts the popup into the
    // one it belongs to, which must not be taken for the popup's.
    auto* popup = qobject_cast<QQuickPopup*>(popup_);
    QQuickWindow* own = popup ? QQuickPopupPrivate::get(popup)->popupWindow : nullptr;
    if (own != window())
        own = nullptr;
    if (own == placed_)
        return;
    if (placed_) {
        disconnect(placed_, nullptr, this, nullptr);
        placed_->removeEventFilter(this);
        ++showing_;
        setCloaked(placed_, true); // Qt hides it next.
    }
    placed_ = own;
    if (!placed_)
        return;
    placed_->installEventFilter(this);
    // A click in a menu must not make it the active window: it would come up
    // over its open submenu, and the window it belongs to would look inactive.
    // Keys reach it all the same.
    if (qobject_cast<QQuickMenu*>(popup_))
        placed_->setFlag(Qt::WindowDoesNotAcceptFocus);
    // The window stays for the next time, and Windows shows it again where it
    // was among the others: below the menu that this one belongs to, if that
    // was brought to the front in the meantime.
    connect(placed_, &QWindow::visibleChanged, this, [this](bool visible) {
        if (visible) {
            placed_->raise();
            uncover();
        }
    });
    connect(placed_, &QWindow::xChanged, this, &PopupWindow::place);
    connect(placed_, &QWindow::yChanged, this, &PopupWindow::place);
    connect(placed_, &QWindow::widthChanged, this, &PopupWindow::place);
    connect(placed_, &QWindow::heightChanged, this, &PopupWindow::place);
}

void PopupWindow::setReady(bool ready)
{
    ready_ = ready;
    uncover();
}

void PopupWindow::uncover()
{
    if (!ready_ || !placed_ || !placed_->isVisible())
        return;
    struct Job final : QRunnable {
        explicit Job(PopupWindow* item) : item(item), showing(item->showing_) {}
        void run() override
        {
            QMetaObject::invokeMethod(qApp, [item = item, showing = showing] {
                if (item && item->placed_ && item->showing_ == showing)
                    setCloaked(item->placed_, false);
            }, Qt::QueuedConnection);
        }
        QPointer<PopupWindow> item;
        int showing;
    };
    placed_->scheduleRenderJob(new Job(this), QQuickWindow::AfterSwapStage);
    placed_->update();
}

void PopupWindow::leave()
{
    leaving_ = true;
    if (!placed_)
        return;
    // Or no other window could become the active one until it is gone.
    QGuiApplicationPrivate::hideModalWindow(placed_);
    // Qt gives all input to the popup shown last, which is then the menu that
    // this one belongs to.
    if (auto* outer = placed_->transientParent(); outer && outer->type() == Qt::Popup)
        QGuiApplicationPrivate::activatePopup(outer);
}

bool PopupWindow::isOutsideOfAll(QPointF at) const
{
    for (QWindow* window = placed_; window && window->type() == Qt::Popup; window = window->transientParent()) {
        auto* own = qobject_cast<QQuickPopupWindow*>(window);
        if (!own || QQuickPopupPrivate::get(own->popup())->contains(own->contentItem()->mapFromGlobal(at)))
            return false;
    }
    return true;
}

bool PopupWindow::triggerMenuAt(QPointF at) const
{
    // QQuickMenuPrivate::handleReleaseWithoutGrab passes viewport coordinates
    // to ListView::itemAt(), which expects contentItem coordinates and misses
    // once scrolled. Resolve against contentItem directly.
    for (QWindow* window = placed_; window && window->type() == Qt::Popup; window = window->transientParent()) {
        auto* own = qobject_cast<QQuickPopupWindow*>(window);
        auto* menu = own ? qobject_cast<QQuickMenu*>(own->popup()) : nullptr;
        if (!menu || !QQuickPopupPrivate::get(menu)->contains(own->contentItem()->mapFromGlobal(at)))
            continue;
        if (auto* list = qobject_cast<QQuickListView*>(menu->contentItem()); list && list->contains(list->mapFromGlobal(at))) {
            const QPointF inside = list->contentItem()->mapFromGlobal(at);
            if (auto* item = qobject_cast<QQuickMenuItem*>(list->itemAt(inside.x(), inside.y()));
                item && item->isVisible() && item->isEnabled() && item->isHighlighted() && !item->subMenu()) {
                item->animateClick();
            }
        }
        return true;
    }
    return false;
}

void PopupWindow::closeAll()
{
    for (QWindow* window = placed_; window && window->type() == Qt::Popup;) {
        auto* popup = static_cast<QQuickPopupWindow*>(window)->popup();
        window = window->transientParent();
        popup->close();
    }
}

bool PopupWindow::eventFilter(QObject* object, QEvent* event)
{
    if (event->type() == QEvent::MouseButtonPress && !leaving_ && placed_->type() == Qt::Popup) {
        const auto* mouse = static_cast<QMouseEvent*>(event);
        if (isOutsideOfAll(mouse->globalPosition())) {
            // Qt takes what is not accepted to the window it came for, which is
            // one of ours where only its shadow is.
            QWindow* below = placed_;
            bool inShadow = false;
            for (; below && below->type() == Qt::Popup; below = below->transientParent())
                inShadow = inShadow || below->geometry().contains(mouse->globalPosition().toPoint());
            closeAll();
            const bool passes = mouse->button() == Qt::RightButton;
            event->setAccepted(!passes || inShadow);
            if (passes && inShadow && below && below->geometry().contains(mouse->globalPosition().toPoint())) {
                QMouseEvent same(mouse->type(), below->mapFromGlobal(mouse->globalPosition()), mouse->globalPosition(),
                                 mouse->button(), mouse->buttons(), mouse->modifiers(), mouse->pointingDevice());
                QCoreApplication::sendEvent(below, &same);
            }
            return true;
        }
    }
    if (event->type() == QEvent::MouseButtonPress)
        pressedHere_ = true;
    if (!leaving_) {
        const auto* mouse = event->isSinglePointEvent() ? static_cast<QSinglePointEvent*>(event) : nullptr;
        if (event->type() == QEvent::MouseMove && !pressedHere_ && mouse->buttons())
            emit heldMoved(mouse->globalPosition());
        else if (event->type() == QEvent::MouseButtonRelease && !std::exchange(pressedHere_, false)) {
            const QPointF at = mouse->globalPosition();
            const QPointer<PopupWindow> self(this);
            emit letGo();
            if (self && !leaving_ && qobject_cast<QQuickMenu*>(popup_) && triggerMenuAt(at)) {
                event->accept();
                return true;
            }
        }
        return false;
    }
    if (event->isPointerEvent()) {
        event->ignore(); // Qt then takes it to where it belongs
        return true;
    }
    if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
        if (auto* owner = placed_->transientParent())
            QCoreApplication::sendEvent(owner, event);
        return true;
    }
    return QQuickItem::eventFilter(object, event);
}

// Of the screen where it is asked for.
QRectF PopupWindow::bounds() const
{
    auto* popup = qobject_cast<QQuickPopup*>(popup_);
    const auto* asked = QQuickPopupPrivate::get(popup);
    const QRectF anchorRect = popup->property("anchorRect").toRectF();
    const QPointF ref = !anchorRect.isEmpty()
        ? anchorRect.center()
        : popup->parentItem()->mapToGlobal(QPointF(asked->x, asked->y));
    const QScreen* screen = QGuiApplication::screenAt(ref.toPoint());
    if (!screen)
        screen = popup->parentItem()->window()->screen();
    const double margin = qMax(0.0, popup->margins());
    return screen->availableGeometry().toRectF().adjusted(margin, margin, -margin, -margin);
}

void PopupWindow::measure()
{
    auto* popup = qobject_cast<QQuickPopup*>(popup_);
    if (!popup || !popup->parentItem() || !popup->parentItem()->window())
        return;
    int highest = popup->parentItem()->window()->height();
    for (const QWindow* other : QGuiApplication::topLevelWindows()) {
        if (other->isVisible() && other->type() == Qt::Window)
            highest = qMax(highest, other->height());
    }
    const QRectF bounds = this->bounds();
    const QSizeF available(bounds.width(), qMin(bounds.height(), double(highest)));
    if (available_ != available) {
        available_ = available;
        emit availableChanged();
    }
}

void PopupWindow::place()
{
    auto* popup = qobject_cast<QQuickPopup*>(popup_);
    if (!popup || !popup->parentItem() || !popup->parentItem()->window())
        return;
    const auto* d = QQuickPopupPrivate::get(popup);
    if (!d->popupWindow || d->popupWindow != window())
        return;
    const QRectF bounds = this->bounds();
    const QRectF anchorRect = popup->property("anchorRect").toRectF();
    const QSizeF size = popup->popupItem()->size();
    const QPointF asked(d->x, d->y);
    QPointF topLeft;
    if (!anchorRect.isEmpty()) {
        topLeft = placeMenuAtRect(anchorRect, size, bounds);
    } else if (!d->allowHorizontalFlip && !above_ && !flipsUp_ && qobject_cast<QQuickMenu*>(popup)) {
        topLeft = placeMenuAtPoint(popup->parentItem()->mapToGlobal(asked), size, bounds);
    } else {
        QRectF rect(popup->parentItem()->mapToGlobal(asked), size);
        if (above_)
            rect.translate(0, -rect.height());
        const double overlap = popup->property("overlap").toDouble();
        if (d->allowHorizontalFlip && (rect.left() < bounds.left() || rect.right() > bounds.right())) {
            const auto* outer = qobject_cast<QQuickPopup*>(popup->parent());
            rect.moveLeft(rect.left() - asked.x() - rect.width() + overlap - (outer ? outer->leftPadding() : 0));
        }
        if (flipsUp_ && (rect.top() < bounds.top() || rect.bottom() > bounds.bottom()))
            rect.moveTop(rect.top() - asked.y() - rect.height() + overlap);
        rect.moveLeft(qMax(bounds.left(), qMin(rect.left(), bounds.right() - rect.width())));
        rect.moveTop(qMax(bounds.top(), qMin(rect.top(), bounds.bottom() - rect.height())));
        topLeft = rect.topLeft();
    }
    window()->setPosition((topLeft - d->windowInsetsTopLeft()).toPoint());
}

} // namespace glass_ui
