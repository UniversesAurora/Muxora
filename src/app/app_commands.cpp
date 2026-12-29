// SPDX-License-Identifier: MIT
#include "app_commands.hpp"

#include "layout_store.hpp"
#include "ssh_setup.hpp"
#include "terminal_setup.hpp"
#include "workspace_host/placeholder_content.hpp"
#include <window_system/window_manager.hpp>

#include <QCoreApplication>

namespace muxora {

void openInitialWindow(window_system::WindowManager& windows)
{
    const auto window = createInitialWindow(windows);
    populateInitialWorkspace(windows, window);
    windows.showWindow(window);
}

void registerApplicationCommands(window_system::WindowManager& windows, LayoutStore& layout, const TerminalSetup& terminals, const SshSetup& ssh)
{
    windows.commands().addMenu({{"file", "newTab"}, {}, 60});
    windows.commands().add({"host.newTab", QCoreApplication::translate("Muxora", "New workspace tab"), "file", {}, {},
        [&windows, count = 1](const window_system::CommandContext& ctx) mutable {
            const window_system::TabOptions options{QCoreApplication::translate("Muxora", "Workspace %1").arg(++count), "notes", {}};
            return !addPlaceholderTab(windows, ctx.window, options, ctx.group).isNull();
        }, {"file", "newTab"}, 73});
    struct TabKind { const char* command; const char* type; const char* title; };
    const TabKind previewKinds[] = {
        {"host.newFilesTab", "files", QT_TRANSLATE_NOOP("Muxora", "Files")},
        {"host.newSessionsTab", "sessions", QT_TRANSLATE_NOOP("Muxora", "Sessions")},
        {"host.newTransfersTab", "transfers", QT_TRANSLATE_NOOP("Muxora", "Transfers")},
    };
    int creationOrder = 70;
    for (const auto& kind : previewKinds) {
        const auto title = QCoreApplication::translate("Muxora", kind.title);
        const auto type = QString::fromLatin1(kind.type);
        windows.commands().add({kind.command, QCoreApplication::translate("Muxora", "New %1 tab").arg(title), "file", {}, {},
            [&windows, title, type](const window_system::CommandContext& ctx) {
                return !addPlaceholderTab(windows, ctx.window, {title, type, {}}, ctx.group).isNull();
            }, {"file", "newTab"}, creationOrder++});
    }
    const auto offerTabs = [&windows, &terminals, &ssh] {
        windows.setTabCreationCommands("terminal.new",
            terminals.creationMenu() + QStringList{""} + ssh.creationMenu()
                + QStringList{"ssh.connect", "ssh.tunnels", "ssh.keys", "", "host.newTab", "host.newFilesTab", "host.newSessionsTab", "host.newTransfersTab", "", "window.settings"});
    };
    offerTabs();
    QObject::connect(&terminals, &TerminalSetup::creationCommandsChanged, &windows, offerTabs);
    QObject::connect(&ssh, &SshSetup::creationCommandsChanged, &windows, offerTabs);
    windows.registerToolbar({"connect", QCoreApplication::translate("Muxora", "Connections"),
        {"ssh.connect", "terminal.files", "transfers.show", "ssh.tunnels", "ssh.keys"}, window_system::ToolbarArea::Top, 0, {"ssh.keys"}});
    windows.registerToolbar({"view", QCoreApplication::translate("Muxora", "Layout"),
        {"workbench.showCommandPalette", "pane.split.right", "pane.split.down", "terminal.together.toggle", "window.settings"},
        window_system::ToolbarArea::Top, 0, {"pane.split.down", "terminal.together.toggle", "window.settings"}});
    windows.commands().add({"layout.save", QCoreApplication::translate("Muxora", "Save layout"), "file", QKeySequence("Ctrl+S"), {},
        [&windows, &layout](const window_system::CommandContext& ctx) { const auto ok = layout.save(); windows.setStatus(ctx.window, ok ? QCoreApplication::translate("Muxora", "Layout saved") : QCoreApplication::translate("Muxora", "Failed to save layout")); return ok; }, {"file"}, 40});
    windows.commands().add({"application.exit", QCoreApplication::translate("Muxora", "Exit"), "file", QKeySequence(QKeySequence::Quit),
        [&windows](const window_system::CommandContext&) { return !windows.model().windows().isEmpty(); },
        [&windows, &layout](const window_system::CommandContext& ctx) {
            if (layout.keepsSaved()) return false;
            const auto exiting = layout.keepSaved();
            if (!layout.save()) { windows.setStatus(ctx.window, QCoreApplication::translate("Muxora", "Failed to save layout; application remains open")); return false; }
            return windows.requestCloseAllWindows();
        }, {"file"}, 100});
    windows.commands().add({"layout.reset", QCoreApplication::translate("Muxora", "Reset layout"), "layout", {}, {},
        [&windows](const window_system::CommandContext&) {
            const auto current = windows.model().windowOrder();
            for (const auto id : current) if (windows.model().window(id)) windows.requestCloseWindow(id);
            openInitialWindow(windows); return true;
        }, {"file"}, 45});
    windows.commands().add({"help.about", QCoreApplication::translate("Muxora", "About Muxora"), "help", {}, {},
        [&windows](const window_system::CommandContext& ctx) {
            window_system::DialogRequest about;
            about.name = QStringLiteral("AboutDialog");
            about.title = QStringLiteral("Muxora");
            about.text = QCoreApplication::translate("Muxora", "Muxora 0.1.0\nPreview\n\nQt / Native C++, open source under MIT.");
            about.cancellable = false;
            return windows.openDialog(ctx.window, std::move(about)) != 0;
        }, {"help"}, 10});
}

} // namespace muxora
