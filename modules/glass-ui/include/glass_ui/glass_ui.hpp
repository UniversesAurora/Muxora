// SPDX-License-Identifier: MIT
#pragma once

namespace glass_ui {

// Makes `import GlassUi` available to every QQmlEngine. Call it once, before
// the first component is loaded.
void registerModule();

} // namespace glass_ui
