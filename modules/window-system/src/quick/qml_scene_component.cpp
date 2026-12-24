// SPDX-License-Identifier: MIT
#include "qml_scene_component.hpp"

#include <glass_ui/glass_ui.hpp>
#include <window_system/interface_appearance.hpp>
#include <window_system/theme.hpp>
#include <window_system/ui_scale.hpp>
#include <QGuiApplication>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <array>

void qml_register_types_WindowSystem_Internal();
static void initializeSceneResources()
{
    Q_INIT_RESOURCE(window_system_masks);
    Q_INIT_RESOURCE(window_system_mask_shaders);
    Q_INIT_RESOURCE(qmake_WindowSystem_Internal);
    qml_register_types_WindowSystem_Internal();
    glass_ui::registerModule();
}

namespace window_system::quick {

QQmlEngine& sceneEngine()
{
    static QPointer<QQmlEngine> engine;
    if (!engine) {
        initializeSceneResources();
        engine = new QQmlEngine(qApp);
    }
    return *engine;
}

void setControlLook(const Theme& theme)
{
    const auto* appearance = InterfaceAppearanceController::applicationInstance();
    const InterfaceAppearance usual;
    const double text = appearance ? double(appearance->appearance().fontSize) / usual.fontSize : 1;
    glass_ui::setLook(sceneEngine(), {theme.surface.lightnessF() < 0.5, theme.accent, QGuiApplication::font(), interfaceScale() * text});
}

void arrangeItems(QQuickItem* item)
{
    // Items first, then what holds them.
    const auto children = item->childItems();
    for (auto* child : children) arrangeItems(child);
    item->ensurePolished();
}

QQmlComponent& sceneComponent(SceneComponent kind)
{
    static std::array<QPointer<QQmlComponent>, size_t(SceneComponent::Count)> components;
    const auto index = size_t(kind);
    Q_ASSERT(index < components.size());
    if (!components[index]) {
        components[index] = new QQmlComponent(&sceneEngine(), &sceneEngine());
        if (kind == SceneComponent::Mask || kind == SceneComponent::PathStroke) {
            const auto name = kind == SceneComponent::Mask ? QStringLiteral("MaskedLayer.qml") : QStringLiteral("PathStroke.qml");
            components[index]->loadUrl(QUrl(QStringLiteral("qrc:/window-system/") + name));
        } else {
            static const std::array names{"PopupMenuNode", "PopupMenuRow", "PopupMenuSeparator", "ApplicationMenuBar", "HoverToolTip", "CommandPanelView", "SettingsPageView", "DialogView", "ShortcutsPageView", "AccessibleMetadata", "DialogShade"};
            static_assert(names.size() == components.size() - size_t(SceneComponent::Menu));
            components[index]->loadFromModule("WindowSystem.Internal", QLatin1String(names[index - size_t(SceneComponent::Menu)]));
        }
        if (components[index]->isError())
            qFatal("Cannot load Quick scene component: %s", qPrintable(components[index]->errorString()));
    }
    return *components[index];
}

} // namespace window_system::quick
