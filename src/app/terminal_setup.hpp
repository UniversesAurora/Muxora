#pragma once

#include "terminal/profiles/local_profiles.hpp"
#include "terminal/terminal_session.hpp"

#include <window_system/quick_workspace.hpp>

#include <QObject>

namespace muxora {

class TerminalPane;

// Terminals in the workspace: their content, commands, and the questions
// before pasting or closing.
class TerminalSetup final : public QObject {
    Q_OBJECT

public:
    TerminalSetup(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace);

    // Null for content that is not a terminal.
    [[nodiscard]] QQuickItem* create(const window_system::TabOptions& options, window_system::PaneId pane);
    // A terminal that pastes, copies and closes like all others.
    [[nodiscard]] TerminalPane* createPane(const terminal_core::Options& options, TerminalSession::Connect connectTo,
                                           window_system::PaneId pane);
    // One for each shell, in the order of menus.
    [[nodiscard]] const QStringList& creationCommands() const { return creationCommands_; }

private:
    void registerCommands();
    [[nodiscard]] bool mayClose();
    void askToPaste(window_system::PaneId pane, const QString& text);

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    QList<TerminalProfile> profiles_;
    QStringList creationCommands_;
    QVector<window_system::PaneId> closeApproved_;
};

} // namespace muxora
