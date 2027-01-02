// SPDX-License-Identifier: MIT
#include "glass_ui/glass_ui.hpp"

#include "platform/display_state.hpp"

#include <QGuiApplication>
#include <QQmlEngine>
#include <QStyleHints>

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
    // As on macOS: one press can open a menu and go on to an item of it.
    QGuiApplication::styleHints()->setContextMenuTrigger(Qt::ContextMenuTrigger::Press);
    keepAnimationsGoingWithoutDisplay();
}

void glass_ui::setLook(QQmlEngine& engine, const Look& look)
{
    auto* theme = engine.singletonInstance<QObject*>("GlassUi", "GlassTheme");
    theme->setProperty("dark", look.dark);
    theme->setProperty("accent", look.accent);
    theme->setProperty("baseFont", look.font);
    theme->setProperty("unit", look.unit);
}

bool glass_ui::reducesMotion(QQmlEngine& engine)
{
    return engine.singletonInstance<QObject*>("GlassUi", "GlassTheme")->property("reduceMotion").toBool();
}

int glass_ui::toolTipDelay(QQmlEngine& engine)
{
    return engine.singletonInstance<QObject*>("GlassUi", "GlassTheme")->property("toolTipDelay").toInt();
}

QString glass_ui::translationCatalog()
{
    initializeResources();
    return QStringLiteral(":/glass_ui/i18n/glass_ui");
}
