// SPDX-License-Identifier: MIT
// Finds what a bar shows for its tabs, for the suites that press or read it.
#pragma once

#include "chrome/strip_layout.hpp"
#include "quick/caption_buttons.hpp"
#include "quick/edge_bar_item.hpp"
#include "quick/group_item.hpp"
#include "quick/qml_scene_component.hpp"

#include <window_system/ui_scale.hpp>

#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <cmath>

namespace window_system::test {

// The first item for which this holds of those that a bar is made of, which may
// lie in the title bar of the window or in a strip.
template <typename Is>
QQuickItem* itemOf(const quick::TabBarOwner* owner, const Is& is)
{
    const auto search = [&is](const auto& self, QQuickItem* item) -> QQuickItem* {
        if (is(item)) return item;
        for (auto* child : item->childItems()) if (auto* found = self(self, child)) return found;
        return nullptr;
    };
    const auto* edge = qobject_cast<const quick::EdgeBarItem*>(owner);
    const auto* group = qobject_cast<const quick::GroupItem*>(owner);
    for (auto* from : {edge ? edge->view() : const_cast<quick::TabBarOwner*>(owner), group ? group->titlePlace() : nullptr})
        if (auto* found = from ? search(search, from) : nullptr) return found;
    return nullptr;
}

// The item of a tab or of the head of a folder, null without one.
inline QQuickItem* tabItem(const quick::TabBarOwner* owner, QUuid id)
{
    const int number = owner ? owner->tabs()->number(id) : 0;
    if (number == 0) return nullptr;
    return itemOf(owner, [number](const QQuickItem* item) {
        return item->inherits("glass_ui::TabItem") && item->property("tabId").toInt() == number;
    });
}

// What lays the tabs of a bar out.
inline QQuickItem* tabFlow(const quick::TabBarOwner* owner)
{
    return owner ? itemOf(owner, [](const QQuickItem* item) { return item->inherits("glass_ui::TabFlow"); }) : nullptr;
}

// The middle of a tab on the screen, where it is now.
inline QPoint tabPoint(const quick::TabBarOwner* owner, QUuid id)
{
    auto* item = tabItem(owner, id);
    return item ? item->mapToGlobal(QPointF(item->width() / 2, item->height() / 2)).toPoint() : QPoint();
}

// Shown, laid out and at rest, so that a click hits it.
inline bool tabReady(const quick::TabBarOwner* owner, QUuid id)
{
    auto* item = tabItem(owner, id);
    if (!item || !item->window()) return false;
    quick::arrangeItems(item->window()->contentItem());
    const auto* edge = qobject_cast<const quick::EdgeBarItem*>(owner);
    const auto* group = qobject_cast<const quick::GroupItem*>(owner);
    // Of one at the side there may only be the handle.
    if (edge && !edge->barRectGlobal().contains(tabPoint(owner, id))) return false;
    const bool upright = edge ? edge->upright() : group->look().upright;
    for (auto* parent = item->parentItem(); parent; parent = parent->parentItem())
        if (parent->inherits("glass_ui::TabFlow") && !upright
            && std::abs(parent->implicitHeight() - parent->property("restHeight").toDouble()) >= 0.5)
            return false;
    // One that is still on its way to its width lies over its neighbours.
    for (const auto* other : item->parentItem()->childItems())
        if (other->isVisible() && other->property("restWidth").isValid()
            && std::abs(other->width() - other->property("restWidth").toDouble()) >= 0.5)
            return false;
    return item->isVisible() && item->opacity() >= 1 && !item->property("leaving").toBool();
}

// Points at the side of the window where the bar lies, until it has come out as
// far as it does and the tab can be clicked.
inline bool pointAtTab(const quick::EdgeBarItem* bar, QUuid id)
{
    return QTest::qWaitFor([&] {
        const auto entry = bar->entryInScene(id);
        if (entry.isEmpty()) return false;
        if (bar->upright()) {
            const double side = bar->view()->mapToScene(QPointF(bar->onRight() ? bar->view()->width() - 3 : 3, 0)).x();
            QTest::mouseMove(bar->view()->window(), QPointF(side, entry.center().y()).toPoint());
        }
        return tabReady(bar, id);
    });
}

// Where nothing lies in the first row of a window, on the screen: beside the
// window buttons. A window is carried by it.
inline QPoint titleGrip(const QQuickWindow* window)
{
    const auto* buttons = window->contentItem()->findChild<quick::CaptionButtons*>();
    const double x = buttons->leading() ? buttons->x() + buttons->width() - 2 : buttons->x() - uiPixels(stripGap) / 2.0;
    return window->mapToGlobal(QPointF(x, uiPixels(stripGap + stripLineHeight / 2))).toPoint();
}

} // namespace window_system::test
