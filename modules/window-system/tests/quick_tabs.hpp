// SPDX-License-Identifier: MIT
// Finds what a group shows for its tabs, for the suites that press or read it.
#pragma once

#include "chrome/strip_layout.hpp"
#include "quick/caption_buttons.hpp"
#include "quick/group_item.hpp"
#include "quick/qml_scene_component.hpp"

#include <window_system/ui_scale.hpp>

#include <QQuickItem>
#include <QQuickWindow>
#include <cmath>

namespace window_system::test {

// The item of a tab or of the head of a folder, null without one.
inline QQuickItem* tabItem(const quick::GroupItem* group, QUuid id)
{
    const int number = group->tabs()->number(id);
    const auto search = [number](const auto& self, QQuickItem* item) -> QQuickItem* {
        if (item->inherits("glass_ui::TabItem") && item->property("tabId").toInt() == number) return item;
        for (auto* child : item->childItems()) if (auto* found = self(self, child)) return found;
        return nullptr;
    };
    if (number == 0) return nullptr;
    // The bar may lie in the title bar of the window.
    for (auto* from : {static_cast<QQuickItem*>(const_cast<quick::GroupItem*>(group)), group->titlePlace()})
        if (auto* found = from ? search(search, from) : nullptr) return found;
    return nullptr;
}

// What lays a group's tabs out, in the title bar too.
inline QQuickItem* tabFlow(const quick::GroupItem* group)
{
    if (!group) return nullptr;
    const auto search = [](const auto& self, QQuickItem* item) -> QQuickItem* {
        if (item->inherits("glass_ui::TabFlow")) return item;
        for (auto* child : item->childItems()) if (auto* found = self(self, child)) return found;
        return nullptr;
    };
    for (auto* from : {static_cast<QQuickItem*>(const_cast<quick::GroupItem*>(group)), group->titlePlace()})
        if (auto* found = from ? search(search, from) : nullptr) return found;
    return nullptr;
}

// Shown, laid out and at rest, so that a click hits it.
inline bool tabReady(const quick::GroupItem* group, QUuid id)
{
    auto* item = group && group->window() ? tabItem(group, id) : nullptr;
    if (!item) return false;
    quick::arrangeItems(group->window()->contentItem());
    for (auto* parent = item->parentItem(); parent; parent = parent->parentItem())
        if (parent->inherits("glass_ui::TabFlow") && !group->look().upright
            && std::abs(parent->implicitHeight() - parent->property("restHeight").toDouble()) >= 0.5)
            return false;
    // One that is still on its way to its width lies over its neighbours.
    for (const auto* other : item->parentItem()->childItems())
        if (other->isVisible() && other->property("restWidth").isValid()
            && std::abs(other->width() - other->property("restWidth").toDouble()) >= 0.5)
            return false;
    return item->isVisible() && item->opacity() >= 1 && !item->property("leaving").toBool();
}

// The middle of a tab on the screen, where it is now.
inline QPoint tabPoint(const quick::GroupItem* group, QUuid id)
{
    auto* item = tabItem(group, id);
    return item ? item->mapToGlobal(QPointF(item->width() / 2, item->height() / 2)).toPoint() : QPoint();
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
