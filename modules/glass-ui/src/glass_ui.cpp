// SPDX-License-Identifier: MIT
#include "glass_ui/glass_ui.hpp"

#include <QtGlobal>

void qml_register_types_GlassUi();

static void initializeResources()
{
    Q_INIT_RESOURCE(glass_ui_shaders);
    Q_INIT_RESOURCE(qmake_GlassUi);
}

void glass_ui::registerModule()
{
    initializeResources();
    qml_register_types_GlassUi();
}
