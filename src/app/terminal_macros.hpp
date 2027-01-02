// SPDX-License-Identifier: MIT
#pragma once

#include <terminal_core/input.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QList>
#include <QObject>
#include <QPointer>

namespace muxora {

class TerminalPane;
class TerminalSnippets;

// Records what the user types into a terminal and types it again. The last
// one is kept until Muxora ends, or as a snippet.
class TerminalMacros final : public QObject {
public:
    TerminalMacros(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, TerminalSnippets& snippets,
                   QObject* parent = nullptr);

private:
    void start(TerminalPane* terminal);
    void stop(window_system::WindowId window);
    bool play(window_system::PaneId pane, int times);
    bool save(window_system::WindowId window);
    void showState();

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    TerminalSnippets& snippets_;
    QPointer<TerminalPane> recording_;
    QList<terminal_core::TypedInput> macro_;
};

} // namespace muxora
