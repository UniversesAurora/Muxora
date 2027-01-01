// SPDX-License-Identifier: MIT
#pragma once

#include "terminal/connection_icons.hpp"

#include <window_system/quick_workspace.hpp>

#include <QString>
#include <functional>

class QObject;

namespace muxora {

// Lets the user pick an icon for a terminal profile or session: automatic
// (empty string), any bundled OS logo ("os/..."), a common built-in symbol,
// or a local picture chosen from the system file dialog.
void pickConnectionIcon(window_system::QuickWorkspace& workspace, window_system::WindowId window,
                        QObject* context, const QString& automaticSymbol,
                        std::function<void(const QString& icon)> picked);

} // namespace muxora
