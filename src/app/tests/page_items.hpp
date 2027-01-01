#pragma once

#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <QtQuickTest/quicktest.h>

namespace muxora {

inline QQuickItem* itemNamed(QQuickItem* parent, const QString& name)
{
    if (parent->objectName() == name)
        return parent;
    for (QQuickItem* child : parent->childItems()) {
        if (auto* found = itemNamed(child, name))
            return found;
    }
    return nullptr;
}

inline QQuickWindow* dialogNamed(const QString& name)
{
    for (auto* window : QGuiApplication::topLevelWindows()) {
        if (window->isVisible() && window->objectName() == name)
            return qobject_cast<QQuickWindow*>(window);
    }
    return nullptr;
}

// The window in which the list to choose from, `name`, takes the keys.
inline QQuickWindow* picker(const QString& name)
{
    for (auto* each : QGuiApplication::topLevelWindows()) {
        auto* window = qobject_cast<QQuickWindow*>(each);
        auto* list = window && window->isVisible() ? itemNamed(window->contentItem(), name) : nullptr;
        if (list && window->activeFocusItem() && list->isAncestorOf(window->activeFocusItem()))
            return window;
    }
    return nullptr;
}

// Where it belongs, and not where it is while a row that has just changed is
// still to be laid out: another button may be there.
inline void clickItem(QQuickItem* item)
{
    QQuickWindow* window = item->window();
    QVERIFY(QTest::qWaitForWindowActive(window));
    QVERIFY(QQuickTest::qWaitForPolish(window));
    QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
}

inline void type(QQuickWindow* window, const QString& text)
{
    for (const QChar c : text)
        QTest::keyClick(window, c.toLatin1());
}

} // namespace muxora
