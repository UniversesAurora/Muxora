#pragma once
#include <window_system/quick_workspace.hpp>

class QQmlEngine;

namespace muxora {
// The welcome page, whose rows run commands of the manager, and pages to type
// in.
window_system::QuickWorkspace::ContentFactory quickPlaceholderFactory(window_system::WindowManager& windows,
                                                                      QQmlEngine& engine);

// An item from a QML file of this module.
QQuickItem* createPage(QQmlEngine& engine, const QString& name, const QVariantMap& properties);
} // namespace muxora
