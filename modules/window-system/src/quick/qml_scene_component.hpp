// SPDX-License-Identifier: MIT
#pragma once

class QQmlComponent;
class QQmlEngine;

namespace window_system { struct Theme; }

namespace window_system::quick {

enum class SceneComponent { Mask, PathStroke, Menu, MenuRow, MenuSeparator, MenuBar, ToolTip, CommandPanel, SettingsPage, Dialog, ShortcutsPage, Accessibility, DialogShade };

// Retained components and menus share one GUI-thread engine. Components and the
// engine are owned by the application; created items belong to their callers.
[[nodiscard]] QQmlEngine& sceneEngine();
[[nodiscard]] QQmlComponent& sceneComponent(SceneComponent kind);

// Gives the controls of GlassUi the colors of the theme, and the font, text
// size and zoom of the interface.
void setControlLook(const Theme& theme);

} // namespace window_system::quick
