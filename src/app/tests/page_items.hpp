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
