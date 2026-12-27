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
        engine = new QQmlEngine;
        // Not a child of the application: that deletes its children when it no
        // longer delivers events, and the engine then waits forever for its
        // thread that reads images.
        qAddPostRoutine([] { delete engine; });
    }
    return *engine;
}

QQuickItem* createSceneItem(SceneComponent kind, QQuickItem& parent, const QVariantMap& values)
{
    auto& component = sceneComponent(kind);
    auto* item = qobject_cast<QQuickItem*>(component.createWithInitialProperties(values));
    if (!item) qFatal("Cannot create a Quick scene item: %s", qPrintable(component.errorString()));
    item->setParent(&parent);
    item->setParentItem(&parent);
    return item;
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
        static const std::array names{"PopupMenuNode", "PopupMenuRow", "PopupMenuSeparator", "DropMenuNode", "DropSubmenuNode", "DropMenuRow", "DropTilesRow", "StripView", "HoverToolTip", "CommandPanelView", "CommandPanelDrop", "SettingsPageView", "DialogView", "ShortcutsPageView", "AccessibleMetadata", "DialogShade", "TabGroupView", "EdgeCapsule", "PeekView", "DockGuides", "CaptionLights"};
        static_assert(names.size() == components.size());
        components[index]->loadFromModule("WindowSystem.Internal", QLatin1String(names[index]));
        if (components[index]->isError())
            qFatal("Cannot load Quick scene component: %s", qPrintable(components[index]->errorString()));
    }
    return *components[index];
}

} // namespace window_system::quick
