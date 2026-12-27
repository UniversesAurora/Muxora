// SPDX-License-Identifier: MIT
#pragma once

#include <QVariantMap>

class QQmlComponent;
class QQmlEngine;
class QQuickItem;

namespace window_system { struct Theme; }

namespace window_system::quick {

enum class SceneComponent { Menu, MenuRow, MenuSeparator, DropMenu, DropSubmenu, DropMenuRow, DropTiles, Strip, ToolTip, CommandPanel, CommandDrop, SettingsPage, Dialog, ShortcutsPage, Accessibility, DialogShade, TabGroup, EdgeCapsule, Peek, DockGuides, WindowButtons, Count };

// Retained components and menus share one GUI-thread engine. Components and the
// engine are owned by the application; created items belong to their callers.
[[nodiscard]] QQmlEngine& sceneEngine();
[[nodiscard]] QQmlComponent& sceneComponent(SceneComponent kind);

// An item that belongs to the one it lies in and is created with these values.
[[nodiscard]] QQuickItem* createSceneItem(SceneComponent kind, QQuickItem& parent, const QVariantMap& values);

// Gives the controls of GlassUi the colors of the theme, and the font, text
// size and zoom of the interface.
void setControlLook(const Theme& theme);

// Rows and columns arrange their items before the next frame only, and until
// then do not know how large they are; this does it now.
void arrangeItems(QQuickItem* item);

} // namespace window_system::quick
