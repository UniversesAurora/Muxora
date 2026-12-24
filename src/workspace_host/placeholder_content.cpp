#include "placeholder_content.hpp"
#include <window_system/interface_appearance.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QGuiApplication>

namespace muxora {
using namespace window_system;
QString notesText()
{
    return QCoreApplication::translate("Muxora",
        "Muxora / Workspace notes\n\nThis is a local editor. Type here and check that content survives moving between windows.\n\nTry these operations:\n  · Drag a tab onto the center or direction guide of a target group\n  · Drag to the desktop to create a floating window, then drag its title bar to dock it again\n  · Right-click a tab to auto-hide it in any sidebar or split its panes\n\nCtrl+Shift+P     Command palette\nCtrl+Shift+E     Split pane right\nCtrl+Shift+O     Split pane down\nCtrl+Alt+Arrow   Navigate tab groups\nAlt+Arrow        Navigate panes\nCtrl+Shift+D     Move to floating window\n");
}
QFont notesFont()
{
    auto font = QGuiApplication::font(); font.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Microsoft YaHei"), QStringLiteral("monospace")});
    font.setStyleHint(QFont::Monospace); font.setPointSizeF(11 * interfaceScale());
    prepareFont(font);
    return font;
}
QString welcomeSubtitle() { return QCoreApplication::translate("Muxora", "Arrange remote workspaces your way"); }
QString welcomeDescription()
{
    return QCoreApplication::translate("Muxora",
        "This is the first Muxora window system preview.\n\nDrag tabs, arrange tab groups, split panes, and auto-hide tabs in sidebars.\nDetach a floating window and dock it into another window.");
}
QString welcomeTip() { return QCoreApplication::translate("Muxora", "Right-click a tab or floating window title bar for more layout operations."); }
QVector<QPair<QString, QString>> welcomeActions()
{
    return {{QCoreApplication::translate("Muxora", "Open a terminal"), "terminal.new"},
        {QCoreApplication::translate("Muxora", "Show all commands"), "workbench.showCommandPalette"},
        {QCoreApplication::translate("Muxora", "Adjust window behavior"), "window.settings"}};
}
TabId addPlaceholderTab(WindowManager& windows, WindowId window, const TabOptions& options, GroupId group)
{
    return windows.addTab(window, options, group);
}
WindowId createInitialWindow(WindowManager& windows)
{
    return windows.createWindow(WindowKind::Workbench, {"Muxora", QSize(1320, 850)});
}

void populateInitialWorkspace(WindowManager& windows, WindowId window)
{
    const auto first = addPlaceholderTab(windows, window, {QCoreApplication::translate("Muxora", "Welcome"), "welcome", {}});
    addPlaceholderTab(windows, window, {QCoreApplication::translate("Muxora", "Workspace 1"), "notes", {}});
    const auto fileTab = addPlaceholderTab(windows, window, {QCoreApplication::translate("Muxora", "Files"), "files", {}});
    windows.moveTab(fileTab, windows.model().groupForTab(first), Placement::Right);
    const auto sessionTab = addPlaceholderTab(windows, window, {QCoreApplication::translate("Muxora", "Sessions"), "sessions", {}});
    windows.moveTabToEdge(sessionTab, Edge::Left, true);
    const auto transferTab = addPlaceholderTab(windows, window, {QCoreApplication::translate("Muxora", "Transfers"), "transfers", {}});
    windows.moveTabToEdge(transferTab, Edge::Bottom);
    windows.activateTab(first);
}
} // namespace muxora
