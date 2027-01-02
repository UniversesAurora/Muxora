#pragma once

#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QHash>
#include <QObject>

class QQmlEngine;

namespace muxora {

class TerminalPane;

// Tells several terminals apart: dims those without the focus, and says how
// large one gets while the user drags an edge.
class TerminalHints final : public QObject {
    Q_OBJECT

public:
    static void declareSettings(window_system::SettingsRegistry& settings, const QString& general, const QString& colors);

    TerminalHints(window_system::WindowManager& windows, QQmlEngine& engine, QObject* parent = nullptr);

    void follow(TerminalPane* terminal, window_system::PaneId pane);

private:
    void dim();
    void showSize(TerminalPane& terminal);

    window_system::WindowManager& windows_;
    QQmlEngine& engine_;
    QHash<window_system::PaneId, TerminalPane*> terminals_;
};

} // namespace muxora
