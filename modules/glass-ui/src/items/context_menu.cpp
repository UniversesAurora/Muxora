// SPDX-License-Identifier: MIT
#include "context_menu.hpp"

#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QMetaMethod>
#include <QQuickWindow>
#include <QtQuick/private/qquickitem_p.h>
#include <QtQuickTemplates2/private/qquickmenu_p.h>
#include <QtQuickTemplates2/private/qquickpopup_p_p.h>

#include <algorithm>

namespace glass_ui {
namespace {

QRectF visibleSceneRect(const QQuickItem* item)
{
    if (!item || !item->window())
        return {};
    QRectF scene = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    for (const QQuickItem* parent = item->parentItem(); parent; parent = parent->parentItem()) {
        if (parent->clip())
            scene = scene.intersected(parent->mapRectToScene(parent->clipRect()));
    }
    const QQuickWindow* win = item->window();
    return scene.intersected(QRectF(0, 0, win->width(), win->height()));
}

QRectF toGlobalRect(const QQuickWindow* win, const QRectF& scene)
{
    if (!win || scene.isEmpty())
        return {};
    return QRectF(win->mapToGlobal(scene.topLeft()), win->mapToGlobal(scene.bottomRight()));
}

QRectF caretAnchorRect(QQuickItem* editor)
{
    if (!editor || !editor->window() || !editor->isVisible())
        return {};
    if (editor->metaObject()->indexOfProperty("cursorRectangle") < 0)
        return {};
    const QRectF visible = visibleSceneRect(editor);
    if (visible.isEmpty())
        return {};
    QRectF caret = editor->property("cursorRectangle").toRectF();
    caret.setWidth(std::max(caret.width(), 1.0));
    caret.setHeight(std::max(caret.height(), 1.0));
    QRectF scene = editor->mapRectToScene(caret);
    // Keep the menu inside the visible editor area even when the caret was scrolled out of view.
    scene.setWidth(std::min(scene.width(), visible.width()));
    scene.setHeight(std::min(scene.height(), visible.height()));
    scene.moveLeft(std::clamp(scene.left(), visible.left(), std::max(visible.left(), visible.right() - scene.width())));
    scene.moveTop(std::clamp(scene.top(), visible.top(), std::max(visible.top(), visible.bottom() - scene.height())));
    return toGlobalRect(editor->window(), scene);
}

QRectF currentViewItemAnchorRect(QQuickItem* view)
{
    if (!view || !view->window() || !view->isVisible())
        return {};
    const QMetaObject* meta = view->metaObject();
    if (meta->indexOfProperty("currentIndex") < 0 || meta->indexOfProperty("currentItem") < 0)
        return {};
    const int index = view->property("currentIndex").toInt();
    if (index < 0)
        return {};
    // ListView::Contain and GridView::Contain share value 2.
    if (meta->indexOfMethod("positionViewAtIndex(int,int)") >= 0)
        QMetaObject::invokeMethod(view, "positionViewAtIndex", Q_ARG(int, index), Q_ARG(int, 2));
    if (meta->indexOfMethod("forceLayout()") >= 0)
        QMetaObject::invokeMethod(view, "forceLayout");
    auto* current = view->property("currentItem").value<QQuickItem*>();
    if (!current || !current->isVisible())
        return {};
    return visibleItemRect(current);
}

void placePopupInWindow(QQuickPopup* menu)
{
    if (!menu || !menu->parentItem() || !menu->parentItem()->window())
        return;
    if (QQuickPopupPrivate::get(menu)->popupWindow)
        return;
    const QQuickWindow* win = menu->parentItem()->window();
    const double margin = qMax(0.0, menu->margins());
    const QRectF bounds = toGlobalRect(win, QRectF(0, 0, win->width(), win->height()).adjusted(margin, margin, -margin, -margin));
    const QSizeF size(menu->width(), menu->height());
    if (size.isEmpty() || !bounds.isValid())
        return;
    const QRectF anchorRect = menu->property("anchorRect").toRectF();
    const bool hasPointer = menu->property("hasPointerAnchor").toBool();
    QPointF topLeft;
    if (!anchorRect.isEmpty())
        topLeft = placeMenuAtRect(anchorRect, size, bounds);
    else if (hasPointer)
        topLeft = placeMenuAtPoint(menu->property("pointerAnchor").toPointF(), size, bounds);
    else
        return;
    menu->setPosition(menu->parentItem()->mapFromGlobal(topLeft));
}

void openMenuPopup(QObject* menuObj, QQuickItem* anchor, const QPointF& globalPos, const QRectF& anchorRect, bool byKeyboard)
{
    auto* menu = qobject_cast<QQuickMenu*>(menuObj);
    if (!menu || !anchor || !anchor->window())
        return;
    const bool useRect = !anchorRect.isEmpty() && (byKeyboard || globalPos.isNull());
    const bool wasVisible = menu->isVisible();
    menu->setProperty("anchorRect", useRect ? anchorRect : QRectF());
    menu->setProperty("pointerAnchor", useRect ? QPointF() : globalPos);
    menu->setProperty("hasPointerAnchor", !useRect);
    const QPointF ref = useRect ? anchorRect.bottomLeft() : globalPos;
    menu->popup(anchor, anchor->mapFromGlobal(ref));
    if (wasVisible)
        placePopupInWindow(menu);
}

// Qt 6.12's QQuickDeliveryAgentPrivate::contextMenuTargets() hit-tests keyboard
// events at activeFocusItem->mapToScene({0, 0}), which misses scrolled/clipped
// containers and dereferences null when activeFocusItem is null. Walk from
// activeFocusItem up its item chain directly for keyboard context menus.
class WindowContextMenuFilter final : public QObject {
public:
    static void ensure(QQuickWindow* window)
    {
        static constexpr char installedProperty[] = "_glassUiContextMenuFilter";
        if (!window || window->property(installedProperty).toBool())
            return;
        window->setProperty(installedProperty, true);
        window->installEventFilter(new WindowContextMenuFilter(window));
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() != QEvent::ContextMenu)
            return false;
        auto* contextEvent = static_cast<QContextMenuEvent*>(event);
        if (contextEvent->reason() != QContextMenuEvent::Keyboard)
            return false;
        auto* window = qobject_cast<QQuickWindow*>(watched);
        if (!window)
            return false;
        QQuickItem* focus = window->activeFocusItem();
        if (!focus)
            return contextEvent->pos().isNull();
        for (QPointer<QQuickItem> item = focus; item;) {
            QPointer<QQuickItem> next = item->parentItem();
            contextEvent->ignore();
            QCoreApplication::sendEvent(item, contextEvent);
            if (contextEvent->isAccepted())
                return true;
            item = next;
        }
        return true;
    }

private:
    explicit WindowContextMenuFilter(QQuickWindow* parent)
        : QObject(parent)
    {
    }
};

} // namespace

QPointF placeMenuAtPoint(const QPointF& pointer, const QSizeF& menuSize, const QRectF& bounds)
{
    if (!bounds.isValid())
        return pointer;
    const double w = menuSize.width();
    const double h = menuSize.height();
    double x = pointer.x();
    if (x + w > bounds.right() && pointer.x() - w >= bounds.left())
        x = pointer.x() - w;
    double y = pointer.y();
    if (y + h > bounds.bottom() && pointer.y() - h >= bounds.top())
        y = pointer.y() - h;
    x = std::clamp(x, bounds.left(), std::max(bounds.left(), bounds.right() - w));
    y = std::clamp(y, bounds.top(), std::max(bounds.top(), bounds.bottom() - h));
    return {x, y};
}

QPointF placeMenuAtRect(const QRectF& anchor, const QSizeF& menuSize, const QRectF& bounds)
{
    if (!anchor.isValid() || !bounds.isValid())
        return anchor.bottomLeft();
    const double w = menuSize.width();
    const double h = menuSize.height();
    double x = anchor.left();
    if (x + w > bounds.right())
        x = anchor.right() - w;
    double y = anchor.bottom();
    if (y + h > bounds.bottom())
        y = anchor.top() - h;
    x = std::clamp(x, bounds.left(), std::max(bounds.left(), bounds.right() - w));
    y = std::clamp(y, bounds.top(), std::max(bounds.top(), bounds.bottom() - h));
    return {x, y};
}

QRectF visibleItemRect(const QQuickItem* item)
{
    if (!item || !item->window())
        return {};
    return toGlobalRect(item->window(), visibleSceneRect(item));
}

QRectF keyboardAnchorRect(QQuickItem* focusItem, QQuickItem* fallback)
{
    if (focusItem && focusItem->window() && focusItem->isVisible()) {
        if (const QRectF caret = caretAnchorRect(focusItem); !caret.isEmpty())
            return caret;
        if (const QRectF current = currentViewItemAnchorRect(focusItem); !current.isEmpty())
            return current;
        if (!fallback || focusItem == fallback || fallback->isAncestorOf(focusItem)) {
            if (const QRectF rect = visibleItemRect(focusItem); !rect.isEmpty())
                return rect;
        }
    }
    if (fallback && fallback->window()) {
        if (const QRectF caret = caretAnchorRect(fallback); !caret.isEmpty())
            return caret;
        if (const QRectF current = currentViewItemAnchorRect(fallback); !current.isEmpty())
            return current;
        if (const QRectF rect = visibleItemRect(fallback); !rect.isEmpty())
            return rect;
        const QQuickWindow* win = fallback->window();
        return QRectF(win->mapToGlobal(QPointF(win->width() / 2.0, win->height() / 2.0)), QSizeF(1, 1));
    }
    return {};
}

ContextMenuTarget resolveContextMenu(QQuickItem* target, const QContextMenuEvent* event, QQuickItem* keyboardAnchor)
{
    if (!event)
        return {};
    if (event->reason() == QContextMenuEvent::Keyboard) {
        QQuickItem* focus = keyboardAnchor;
        if (!focus && target && target->window()) {
            // If target itself is a text editor, prefer its own caret directly.
            focus = target->metaObject()->indexOfProperty("cursorRectangle") >= 0
                ? target
                : target->window()->activeFocusItem();
        }
        const QRectF rect = keyboardAnchorRect(focus, target);
        return {rect.bottomLeft(), rect, true};
    }
    return {QPointF(event->globalPos()), {}, false};
}

ContextMenu::ContextMenu(QObject* parent)
    : QObject(parent)
    , target_(qobject_cast<QQuickItem*>(parent))
{
    if (target_) {
        connect(target_, &QQuickItem::windowChanged, this, [this](QQuickWindow* window) {
            if (attached_)
                WindowContextMenuFilter::ensure(window);
        });
    }
}

ContextMenu::~ContextMenu()
{
    if (attached_ && target_) {
        auto* priv = QQuickItemPrivate::get(target_);
        if (priv->extra.isAllocated() && priv->extra->contextMenu == this)
            priv->setContextMenu(nullptr);
    }
}

ContextMenu* ContextMenu::qmlAttachedProperties(QObject* object)
{
    return new ContextMenu(object);
}

void ContextMenu::setMenu(QObject* menu)
{
    if (menu_ == menu)
        return;
    menu_ = menu;
    updateAttachment();
    emit menuChanged();
}

void ContextMenu::setEnabled(bool enabled)
{
    if (enabled_ == enabled)
        return;
    enabled_ = enabled;
    updateAttachment();
    emit enabledChanged();
}

void ContextMenu::setKeyboardAnchor(QQuickItem* anchor)
{
    if (keyboardAnchor_ == anchor)
        return;
    keyboardAnchor_ = anchor;
    emit keyboardAnchorChanged();
}

void ContextMenu::connectNotify(const QMetaMethod& signal)
{
    QObject::connectNotify(signal);
    if (signal == QMetaMethod::fromSignal(&ContextMenu::requested))
        updateAttachment();
}

void ContextMenu::disconnectNotify(const QMetaMethod& signal)
{
    QObject::disconnectNotify(signal);
    if (signal == QMetaMethod::fromSignal(&ContextMenu::requested))
        updateAttachment();
}

void ContextMenu::updateAttachment()
{
    if (!target_)
        return;
    const bool want = enabled_ && (menu_ != nullptr || isSignalConnected(QMetaMethod::fromSignal(&ContextMenu::requested)));
    if (want == attached_)
        return;
    attached_ = want;
    auto* priv = QQuickItemPrivate::get(target_);
    if (want) {
        priv->setContextMenu(this);
        WindowContextMenuFilter::ensure(target_->window());
    } else if (priv->extra.isAllocated() && priv->extra->contextMenu == this) {
        priv->setContextMenu(nullptr);
    }
}

bool ContextMenu::event(QEvent* ev)
{
    if (ev->type() != QEvent::ContextMenu)
        return QObject::event(ev);
    const bool hasHandler = isSignalConnected(QMetaMethod::fromSignal(&ContextMenu::requested));
    if (!enabled_ || !target_ || !target_->window() || (!menu_ && !hasHandler)) {
        ev->ignore();
        return false;
    }
    const auto* contextEvent = static_cast<QContextMenuEvent*>(ev);
    const ContextMenuTarget resolved = resolveContextMenu(target_, contextEvent, keyboardAnchor_);
    ev->accept();
    if (menu_)
        openMenuPopup(menu_, target_, resolved.globalPos, resolved.anchorRect, resolved.byKeyboard);
    if (hasHandler)
        emit requested(resolved.globalPos, resolved.anchorRect, resolved.byKeyboard);
    return true;
}

void ContextMenu::open(QObject* menu, QQuickItem* anchor, QPointF globalPos, QRectF anchorRect, bool byKeyboard) const
{
    openMenuPopup(menu, anchor, globalPos, anchorRect, byKeyboard);
}

void ContextMenu::openAtItem(QObject* menu, QQuickItem* item) const
{
    if (!item)
        return;
    openMenuPopup(menu, item, {}, visibleItemRect(item), true);
}

QRectF ContextMenu::itemRect(QQuickItem* item) const
{
    return visibleItemRect(item);
}

void ContextMenu::placeInWindow(QObject* menuObj) const
{
    placePopupInWindow(qobject_cast<QQuickPopup*>(menuObj));
}

} // namespace glass_ui
