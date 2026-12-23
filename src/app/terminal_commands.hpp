#pragma once

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QObject>
#include <QPointer>

namespace muxora {

class TerminalPane;

// What the user can do with an open terminal, whatever is at its other end.
class TerminalCommands final : public QObject {
public:
    TerminalCommands(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QObject* parent);

private:
    [[nodiscard]] TerminalPane* terminalAt(const window_system::CommandContext& context) const;
    // Puts all of them in the group of those that get the same input, or takes
    // them out when they are in it.
    void toggleTogether(const QList<TerminalPane*>& panes);
    void useTogether(QList<QPointer<TerminalPane>> panes);
    // Where the log would go.
    bool saveText(TerminalPane* pane, window_system::WindowId window);

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    QList<QPointer<TerminalPane>> together_;
};

} // namespace muxora
