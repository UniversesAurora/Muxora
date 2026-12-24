// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

namespace glass_ui {

// Makes `import GlassUi` available to every QQmlEngine. Call it once, before
// the first component is loaded.
void registerModule();

// Where the words of the controls are translated, for QTranslator: with
// "_en.qm" or "_zh_CN.qm" behind it.
QString translationCatalog();

} // namespace glass_ui
