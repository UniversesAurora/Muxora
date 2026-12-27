#pragma once

#include "compose_bar.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QHash>
#include <QObject>
#include <QPointer>

class QQmlEngine;

namespace muxora {

// The compose bar among the toolbars of each window, and the way there. Before
// the first window is there.
class ComposeStrip final : public QObject {
public:
    ComposeStrip(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QQmlEngine& engine,
                 ComposeBar::IsSsh isSsh);

private:
    QQuickItem* create(window_system::WindowId window);
    void edit(window_system::WindowId window);
    [[nodiscard]] QString fontFamily() const;

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    QQmlEngine& engine_;
    ComposeBar::IsSsh isSsh_;
    QStringList sent_;
    QHash<window_system::WindowId, QPointer<QQuickItem>> bars_;
};

} // namespace muxora
