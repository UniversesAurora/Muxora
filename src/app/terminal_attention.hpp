#pragma once

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QObject>
#include <functional>

namespace muxora {

class TerminalPane;

// Tells the workspace what goes on in the terminals, and calls the user to
// those that need them.
class TerminalAttention final : public QObject {
    Q_OBJECT

public:
    struct Bell {
        bool sounds = false;
        bool flashes = false; // The window's button in the taskbar.
    };

    TerminalAttention(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, QObject* parent);
    void follow(TerminalPane* terminal, window_system::PaneId pane, std::function<Bell()> bell);

private:
    void flash(window_system::PaneId pane);
    void countThem();

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
};

} // namespace muxora
