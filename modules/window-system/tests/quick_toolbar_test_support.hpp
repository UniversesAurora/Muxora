// SPDX-License-Identifier: MIT
// The strips around the content of a window, and the menus that come out of
// them, for the suites that use them.
#pragma once

#include "quick/main_menu.hpp"
#include "quick/strip_host_item.hpp"
#include "quick/strip_item.hpp"
#include "quick_menu_test_support.hpp"
#include "quick_settle.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/ui_scale.hpp>
#include <window_system/window_manager.hpp>

#include <QContextMenuEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QTest>

#include <utility>

namespace quick_toolbar_test {

using namespace window_system;
using namespace quick_menu_test;
using quick::StripItem;

inline quick::StripHostItem* toolbarsOf(QQuickWindow* view) { return view->contentItem()->findChild<quick::StripHostItem*>(); }

inline StripItem* stripItem(QQuickWindow* view, const QString& id)
{
    return view ? toolbarsOf(view)->findChild<StripItem*>(QStringLiteral("Strip/") + id) : nullptr;
}

// Of a command on a strip, shown or not.
inline QQuickItem* toolButton(QQuickWindow* view, const QString& strip, const QString& command)
{
    auto* item = stripItem(view, strip);
    return item ? namedItem(item, command) : nullptr;
}

// By its size: the bounding rectangle of a text field is that of its text.
inline QPoint middleOf(const QQuickItem* item) { return item->mapToScene(QRectF({}, item->size()).center()).toPoint(); }

inline void click(QQuickWindow* view, const QQuickItem* item)
{
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, middleOf(item));
}

inline void askForMenu(QQuickWindow* view, QPoint at)
{
    QContextMenuEvent event(QContextMenuEvent::Mouse, at, view->mapToGlobal(at));
    QCoreApplication::sendEvent(view, &event);
}

// A row of a menu that came out of glass, which lies in the window itself. Until
// the menu has its full size, its rows are still at the button.
inline QQuickItem* dropRow(QQuickWindow* view, const QString& id)
{
    for (auto* item : view->contentItem()->childItems())
        if (item->inherits("QQuickOverlay"))
            if (auto* row = namedItem(item, id); row && row->isVisible()) {
                const auto* menu = row->property("menu").value<QObject*>();
                const QSizeF whole(menu ? menu->property("width").toReal() : 0, menu ? menu->property("height").toReal() : 0);
                return !menu || menu->property("drawn").toRectF().size() == whole ? row : nullptr;
            }
    return nullptr;
}

// Whether it comes to rest in time.
inline bool comesToRest(const QPointer<QQuickItem>& item)
{
    QRectF last;
    return QTest::qWaitFor([&] {
        quick_settle::settle();
        const auto now = item ? item->mapRectToScene(QRectF({}, item->size())) : QRectF();
        return !now.isEmpty() && std::exchange(last, now) == now;
    });
}

inline void choose(QQuickWindow* view, const QString& id)
{
    QTRY_VERIFY2(dropRow(view, id), qPrintable(id));
    QVERIFY(comesToRest(dropRow(view, id)));
    click(view, dropRow(view, id));
}

// A row in a normal popup menu (or its open submenu) belonging to `view`.
inline QPair<QQuickWindow*, QQuickItem*> popupRow(QQuickWindow* view, const QString& id)
{
    for (QQuickWindow* menu = popup(view); menu; menu = popup(menu))
        if (auto* row = namedItem(menu->contentItem(), id); row && row->isVisible())
            return {menu, row};
    return {nullptr, nullptr};
}

inline void choosePopup(QQuickWindow* view, const QString& id)
{
    QPair<QQuickWindow*, QQuickItem*> found{nullptr, nullptr};
    QTRY_VERIFY2((found = popupRow(view, id)).second != nullptr, qPrintable(id));
    QVERIFY(QTest::qWaitForWindowExposed(found.first));
    QVERIFY(comesToRest(found.second));
    click(found.first, found.second);
}

inline QQuickWindow* keysToPopup(QQuickWindow* view, const QString& id)
{
    QPair<QQuickWindow*, QQuickItem*> found{nullptr, nullptr};
    if (!QTest::qWaitFor([&] { return (found = popupRow(view, id)).second != nullptr; })) return nullptr;
    if (!QTest::qWaitForWindowExposed(found.first)) return nullptr;
    const auto lit = [&] { const auto now = popupRow(view, id); return now.second && now.second->property("highlighted").toBool(); };
    QTest::keyClick(found.first, Qt::Key_Home);
    for (int step = 0; step < 40 && !lit(); ++step) QTest::keyClick(found.first, Qt::Key_Down);
    return lit() ? found.first : nullptr;
}

inline void closePopups(QQuickWindow* view)
{
    for (int step = 0; step < 5; ++step) {
        QPointer<QQuickWindow> deepest;
        for (QQuickWindow* menu = popup(view); menu; menu = popup(menu)) deepest = menu;
        if (!deepest) break;
        QTest::keyClick(deepest, Qt::Key_Escape);
        QTest::qWaitFor([&] { return !deepest || !deepest->isVisible(); }, 500);
    }
}

// Moves the keyboard to a row of the menu that has it, from its first.
inline bool keysTo(QQuickWindow* view, const QString& id)
{
    if (!QTest::qWaitFor([&] { return dropRow(view, id); })) return false;
    const auto lit = [&] { const auto* row = dropRow(view, id); return row && row->property("highlighted").toBool(); };
    QTest::keyClick(view, Qt::Key_Home);
    for (int step = 0; step < 40 && !lit(); ++step) QTest::keyClick(view, Qt::Key_Down);
    return lit();
}

inline quick::MainMenu* mainMenu(QQuickWindow* view) { return view->findChild<quick::MainMenu*>(); }

// A title of the window's menu, and its menu opened with the mouse.
inline QQuickItem* menuTitle(QQuickWindow* view, const QString& id)
{
    auto* strip = stripItem(view, QStringLiteral("menu"));
    if (!strip) strip = stripItem(view, QStringLiteral("floating-menu"));
    return strip ? namedItem(strip, id) : nullptr;
}
inline void openMenu(QQuickWindow* view, const QString& title)
{
    QTRY_VERIFY(menuTitle(view, title) && menuTitle(view, title)->isEnabled());
    QVERIFY(comesToRest(menuTitle(view, title)));
    click(view, menuTitle(view, title));
    QTRY_VERIFY(mainMenu(view)->isOpen());
}

// A window's record in a saved layout, and the layout with its strips replaced.
inline QJsonObject windowRecord(const QJsonObject& snapshot, WindowId window)
{
    for (const auto& value : snapshot.value("windows").toArray())
        if (value.toObject().value("id").toString() == window.toString(QUuid::WithoutBraces)) return value.toObject();
    return {};
}

inline QJsonObject withStrips(QJsonObject snapshot, WindowId window, const QJsonObject& strips)
{
    auto records = snapshot.value("windows").toArray();
    for (qsizetype index = 0; index < records.size(); ++index) {
        auto record = records.at(index).toObject();
        if (record.value("id").toString() != window.toString(QUuid::WithoutBraces)) continue;
        record.insert("strips", strips); records[index] = record;
    }
    snapshot.insert("windows", records);
    return snapshot;
}

} // namespace quick_toolbar_test
