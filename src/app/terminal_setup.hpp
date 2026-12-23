#pragma once

#include "terminal/profiles/profile_catalog.hpp"
#include "terminal/shell_integration/shell_integration.hpp"
#include "terminal/terminal_session.hpp"

#include <window_system/command_registry.hpp>
#include <window_system/quick_workspace.hpp>

#include <QObject>

namespace muxora {

class TerminalPane;

// What the user can change about terminals.
struct TerminalSettings {
    bool builtinGlyphs = true;
};

// Terminals in the workspace: their content, commands, and the questions
// before pasting or closing.
class TerminalSetup final : public QObject {
    Q_OBJECT

public:
    TerminalSetup(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace,
                  ProfileCatalog::Sources profiles, TerminalSettings settings = {});

    // Null for content that is not a terminal.
    [[nodiscard]] QQuickItem* create(const window_system::TabOptions& options, window_system::PaneId pane);
    // A terminal that pastes, copies and closes like all others.
    [[nodiscard]] TerminalPane* createPane(const terminal_core::Options& options, TerminalSession::Connect connectTo,
                                           window_system::PaneId pane);
    // One for each shell, in the order of menus; an empty one between groups.
    [[nodiscard]] QStringList creationMenu() const;

signals:
    void creationCommandsChanged();

private:
    void registerCommands();
    void offerProfiles();
    void chooseProfile(const window_system::CommandContext& context);
    bool open(const window_system::CommandContext& context, const QString& profile);
    // Asks for its parts, which start as those of the original.
    void addProfile(const TerminalProfile& original);
    // Lets the shell report its directory, or no longer, once the user agrees.
    void configureShell(const TerminalProfile& profile, bool integrated);
    [[nodiscard]] bool mayClose();
    void askToPaste(window_system::PaneId pane, const QString& text);
    void openLink(window_system::PaneId pane, const QString& address);
    [[nodiscard]] window_system::WindowId windowOf(window_system::PaneId pane) const;

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    ProfileCatalog profiles_;
    TerminalSettings settings_;
    QStringList creationCommands_;
    QVector<window_system::PaneId> closeApproved_;
    std::unique_ptr<ShellIntegration> shellIntegration_; // Being configured.
};

} // namespace muxora
