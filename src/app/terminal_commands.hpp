#pragma once

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QObject>
#include <QPointer>
#include <functional>

namespace muxora {

class TerminalPane;

// Asks the user before these programs end. False when that needs no question,
// so that nothing is called.
bool askToEnd(window_system::WindowManager& windows, QStringList programs, const QString& title, const QString& acceptText,
              const std::function<void()>& accepted);

[[nodiscard]] TerminalPane* terminalAt(const window_system::QuickWorkspace& workspace, window_system::PaneId pane);
[[nodiscard]] QVector<window_system::TabId> allTabs(const window_system::LayoutModel& model);
// Every terminal in `tabs`, in their order and at most once.
[[nodiscard]] QList<TerminalPane*> terminalsOf(const window_system::WindowManager& windows,
                                               const window_system::QuickWorkspace& workspace,
                                               const QVector<window_system::TabId>& tabs,
                                               const std::function<bool(const window_system::TabOptions&)>& filter = {});

// What the user can do with an open terminal, whatever is at its other end.
class TerminalCommands final : public QObject {
public:
    TerminalCommands(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QObject* parent);

private:
    [[nodiscard]] TerminalPane* terminalAt(const window_system::CommandContext& context) const;
    // Puts all of them in the group of those that get the same input, or takes
    // them out when they are in it.
    void toggleTogether(const QList<TerminalPane*>& panes);
    // With the protocols that the user has to start on both sides.
    void addTransfers();
    void useTogether(QList<QPointer<TerminalPane>> panes);
    bool applyEncoding(window_system::PaneId pane, const QString& encoding);
    bool chooseEncoding(const window_system::CommandContext& context);
    // Where the log would go.
    bool saveText(TerminalPane* pane, window_system::WindowId window);
    bool searchWeb(const TerminalPane& pane, window_system::WindowId window);

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    QList<QPointer<TerminalPane>> together_;
};

} // namespace muxora
