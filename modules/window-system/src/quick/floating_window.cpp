// SPDX-License-Identifier: MIT
#include "floating_window.hpp"

#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <algorithm>

namespace window_system::quick {

FloatingWindow createFloatingWindow(QObject* parent, QWindow* owner, SceneComponent kind, const QVariantMap& properties)
{
    auto* window = new QQuickWindow;
    window->QObject::setParent(parent); // Owned, not a native child window.
    window->setFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    window->setTransientParent(owner);
    window->setColor(Qt::transparent);
    auto* content = qobject_cast<QQuickItem*>(sceneComponent(kind).createWithInitialProperties(properties));
    Q_ASSERT(content);
    QQmlEngine::setObjectOwnership(content, QQmlEngine::CppOwnership);
    content->setParent(window);
    content->setParentItem(window->contentItem());
    QObject::connect(window->contentItem(), &QQuickItem::widthChanged, content, [content, window] { content->setWidth(window->width()); });
    QObject::connect(window->contentItem(), &QQuickItem::heightChanged, content, [content, window] { content->setHeight(window->height()); });
    arrangeItems(content);
    return {window, content};
}

QRect placeOver(const QWindow* owner, QSize size, std::optional<int> top)
{
    const QPoint middle = owner ? owner->geometry().center() : QPoint();
    const auto* screen = owner ? QGuiApplication::screenAt(middle) : nullptr;
    if (!screen) screen = QGuiApplication::primaryScreen();
    const QRect available = screen ? screen->availableGeometry() : QRect(QPoint(), size);
    size = size.boundedTo(available.size());
    const QPoint anchor = owner ? middle : available.center();
    QPoint position = anchor - QPoint(size.width() / 2, size.height() / 2);
    if (top) position.setY((owner ? owner->geometry() : available).top() + *top);
    position.setX(std::clamp(position.x(), available.left(), available.right() - size.width() + 1));
    position.setY(std::clamp(position.y(), available.top(), available.bottom() - size.height() + 1));
    return {position, size};
}

} // namespace window_system::quick
