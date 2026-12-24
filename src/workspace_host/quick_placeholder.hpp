#pragma once
#include <window_system/quick_workspace.hpp>

class QQmlEngine;

namespace muxora {
// The preview's placeholder pages for the Quick workspace, from one compiled
// QML component. Buttons on the pages run manager commands.
window_system::QuickWorkspace::ContentFactory quickPlaceholderFactory(window_system::WindowManager& windows,
                                                                      QQmlEngine& engine);

// An item from a QML file of this module.
QQuickItem* createPage(QQmlEngine& engine, const QString& name, const QVariantMap& properties);
// The same for one that is given the colors and fonts of the
// interface, now and whenever they change.
QQuickItem* createStyledPage(QQmlEngine& engine, window_system::WindowManager& windows, const QString& name,
                             const QVariantMap& properties);
} // namespace muxora
