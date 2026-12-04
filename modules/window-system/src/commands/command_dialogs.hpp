// SPDX-License-Identifier: MIT
#pragma once

#include <QUuid>

class QString;

namespace window_system {
using WindowId = QUuid;

class WindowManager;

// Opens the built-in page as a tab in `window`, or the current window; an
// open page comes forward instead of a second one.
void openBehaviorSettings(WindowManager* manager, WindowId window = {});
void openShortcutEditor(WindowManager* manager, WindowId window = {});
[[nodiscard]] bool isInternalSettingsContentType(const QString& type);

} // namespace window_system
