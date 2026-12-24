// SPDX-License-Identifier: MIT
#pragma once

#include "qml_scene_component.hpp"
#include <QRect>
#include <QVariantMap>
#include <optional>

class QQuickWindow;
class QWindow;

namespace window_system::quick {

struct FloatingWindow {
    QQuickWindow* window;
    QQuickItem* content; // owned by the window, and as large
};

// A window with nothing of its own to see over `owner`, for a dialog or a
// panel that draws its background and shadow itself.
[[nodiscard]] FloatingWindow createFloatingWindow(QObject* parent, QWindow* owner, SceneComponent kind, const QVariantMap& properties);

// Where something of this size goes on the screen of its owner: in the middle
// of it, or `top` below its upper edge.
[[nodiscard]] QRect placeOver(const QWindow* owner, QSize size, std::optional<int> top = {});

} // namespace window_system::quick
