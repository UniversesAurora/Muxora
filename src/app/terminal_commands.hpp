#pragma once

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QObject>

namespace muxora {

class TerminalPane;

// What the user can do with an open terminal, whatever is at its other end.
class TerminalCommands final : public QObject {
public:
    TerminalCommands(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QObject* parent);

private:
    [[nodiscard]] TerminalPane* terminalAt(const window_system::CommandContext& context) const;

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
};

} // namespace muxora
