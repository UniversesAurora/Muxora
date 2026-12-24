// SPDX-License-Identifier: MIT
#include "glass_ui/glass_ui.hpp"

#include <QString>

void qml_register_types_GlassUi();

static void initializeResources()
{
    Q_INIT_RESOURCE(glass_ui_shaders);
    Q_INIT_RESOURCE(qmake_GlassUi);
    Q_INIT_RESOURCE(glass_ui_translations);
}

void glass_ui::registerModule()
{
    initializeResources();
    qml_register_types_GlassUi();
}

QString glass_ui::translationCatalog()
{
    initializeResources();
    return QStringLiteral(":/glass_ui/i18n/glass_ui");
}
