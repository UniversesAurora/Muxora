#include "terminal_commands.hpp"

#include "file_chooser.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal_text.hpp"

#include <window_system/settings_registry.hpp>

#include <QCoreApplication>
#include <QDesktopServices>
#include <QQuickWindow>
#include <QUrl>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto togetherStatus = u"terminal.together"_s;

} // namespace

bool askToEnd(WindowManager& windows, QStringList programs, const QString& title, const QString& acceptText,
              const std::function<void()>& accepted)
{
    if (programs.isEmpty() || !windows.settings().value(u"terminal.confirmOnKill"_s).toBool())
        return false;
    programs.removeDuplicates();
    DialogRequest question;
    question.name = u"EndProgramsDialog"_s;
    question.title = title;
    question.text = QCoreApplication::translate("Muxora", "Still running: %1\n\nThis ends these programs.").arg(programs.join(u", "_s));
    question.acceptText = acceptText;
    question.accepted = [accepted](const QVariantMap&) { accepted(); };
    // Without a dialog there is nobody to ask.
    return windows.openDialog(windows.context().window, std::move(question)) != 0;
}

TerminalPane* terminalAt(const QuickWorkspace& workspace, PaneId pane)
{
    return qobject_cast<TerminalPane*>(workspace.content(pane));
}

QVector<TabId> allTabs(const LayoutModel& model)
{
    QVector<TabId> tabs;
    for (const WindowId window : model.windowOrder())
        tabs += model.orderedTabs(window);
    return tabs;
}

QList<TerminalPane*> terminalsOf(const WindowManager& windows, const QuickWorkspace& workspace,
                                 const QVector<TabId>& tabs, const std::function<bool(const TabOptions&)>& filter)
{
    QList<TerminalPane*> panes;
    const LayoutModel& model = windows.model();
    for (const TabId tab : tabs) {
        for (const PaneId pane : model.panes(tab)) {
            if (filter && !filter(windows.paneOptions(pane)))
                continue;
            if (auto* terminal = terminalAt(workspace, pane); terminal && !panes.contains(terminal))
                panes << terminal;
        }
    }
    return panes;
}

TerminalCommands::TerminalCommands(WindowManager& windows, QuickWorkspace& workspace, QObject* parent)
    : QObject(parent)
    , windows_(windows)
    , workspace_(workspace)
{
    CommandRegistry& commands = windows_.commands();
    using Handler = std::function<bool(TerminalPane*, const CommandContext&)>;
    const auto add = [this, &commands](const QString& id, const QString& title, const Handler& run, int menuOrder = -1, const QString& icon = {}, const QString& label = {}) {
        // Enabled for every terminal, also when it has nothing to do: the keys
        // of a command that is not go to the program, and Ctrl+Shift+C would
        // interrupt it.
        Command command{.id = id, .title = title, .category = u"terminal"_s,
                        .enabled = [this](const CommandContext& context) { return terminalAt(context) != nullptr; },
                        .execute = [this, run](const CommandContext& context) { return run(terminalAt(context), context); }, .icon = icon, .label = label};
        if (menuOrder >= 0) { // For those of this computer and of servers.
            command.contextMenus = {{ContextMenuTarget::Pane, {}, u"terminal.local"_s, menuOrder},
                                    {ContextMenuTarget::Pane, {}, u"terminal.ssh"_s, menuOrder}};
        }
        commands.add(std::move(command));
    };
    const auto bind = [&commands](const QString& id, const QStringList& keys) {
        QVector<CommandBinding> bindings;
        for (const QString& key : keys)
            bindings << CommandBinding{QKeySequence(key), {}, u"terminalFocus"_s};
        commands.setBindings(id, bindings);
    };

    add(u"terminal.copy"_s, QCoreApplication::translate("Muxora", "Copy from the terminal"),
        [](TerminalPane* pane, const CommandContext&) { return pane->copy(); }, 0);
    bind(u"terminal.copy"_s, {u"Ctrl+Shift+C"_s, u"Ctrl+Ins"_s});
    add(u"terminal.paste"_s, QCoreApplication::translate("Muxora", "Paste into the terminal"),
        [](TerminalPane* pane, const CommandContext&) {
            pane->paste();
            return true;
        }, 1);
    bind(u"terminal.paste"_s, {u"Ctrl+Shift+V"_s, u"Shift+Ins"_s});
    windows_.addCommandsToSkipContent({u"terminal.copy"_s, u"terminal.paste"_s});

    add(u"terminal.selectOutput"_s, QCoreApplication::translate("Muxora", "Select the output of the last command"),
        [](TerminalPane* pane, const CommandContext&) {
            const auto& terminal = pane->session().terminal();
            const bool found = terminal->access([](terminal_core::Terminal& shown) { return shown.selectOutput(); });
            terminal->notifyChanged();
            return found;
        }, 2);
    const auto goToPrompt = [](int count) {
        return [count](TerminalPane* pane, const CommandContext&) {
            const auto& terminal = pane->session().terminal();
            terminal->access([count](terminal_core::Terminal& shown) { shown.scrollToPrompt(count); });
            terminal->notifyChanged();
            return true;
        };
    };
    add(u"terminal.previousPrompt"_s, QCoreApplication::translate("Muxora", "Go to the previous prompt"), goToPrompt(-1));
    add(u"terminal.nextPrompt"_s, QCoreApplication::translate("Muxora", "Go to the next prompt"), goToPrompt(1));
    bind(u"terminal.previousPrompt"_s, {u"Ctrl+Shift+Up"_s});
    bind(u"terminal.nextPrompt"_s, {u"Ctrl+Shift+Down"_s});
    windows_.addCommandsToSkipContent({u"terminal.previousPrompt"_s, u"terminal.nextPrompt"_s});

    add(u"terminal.restart"_s, QCoreApplication::translate("Muxora", "Connect or start the terminal again"),
        [this](TerminalPane* pane, const CommandContext&) {
            const auto restart = [pane = QPointer(pane)] {
                if (pane)
                    pane->restart();
            };
            if (!askToEnd(windows_, pane->session().runningPrograms(), QCoreApplication::translate("Muxora", "Start the terminal again?"),
                          QCoreApplication::translate("Muxora", "Start again"), restart))
                restart();
            return true;
        });
    const auto hangUp = [](TerminalPane* pane, const QString& type) {
        const bool connected = type == u"terminal.ssh" && (pane->session().running() || pane->session().retrying() || pane->session().waiting());
        if (connected)
            pane->session().hangUp();
        return connected;
    };
    add(u"terminal.disconnect"_s, QCoreApplication::translate("Muxora", "Disconnect from the server"),
        [this, hangUp](TerminalPane* pane, const CommandContext& context) {
            return hangUp(pane, windows_.paneOptions(context.pane).contentType);
        });
    commands.add({u"terminal.disconnectAll"_s, QCoreApplication::translate("Muxora", "Disconnect from all servers"), u"terminal"_s, {}, {},
                  [this, hangUp](const CommandContext&) {
                      int count = 0;
                      for (TerminalPane* terminal : terminalsOf(windows_, workspace_, allTabs(windows_.model()),
                                                                [](const TabOptions& pane) { return pane.contentType == u"terminal.ssh"; }))
                          count += hangUp(terminal, u"terminal.ssh"_s);
                      return count > 0;
                  }});

    // Of those whose text can have another form than that of this computer.
    const auto addRemote = [&](const QString& id, const QString& title, const Handler& run, int menuOrder) {
        const auto applies = [this](const CommandContext& context) { return terminalAt(context) && windows_.paneOptions(context.pane).contentType == "terminal.ssh"_L1; };
        commands.add({.id = id, .title = title, .category = u"terminal"_s,
                      .enabled = applies,
                      .execute = [this, run](const CommandContext& context) { return run(terminalAt(context), context); },
                      .contextMenus = {{ContextMenuTarget::Pane, {}, u"terminal.ssh"_s, menuOrder}}});
    };
    addRemote(u"terminal.chooseEncoding"_s, QCoreApplication::translate("Muxora", "Encoding of this terminal…"),
              [this](TerminalPane*, const CommandContext& context) { return chooseEncoding(context); }, 18);
    addRemote(u"terminal.toggleBytes"_s, QCoreApplication::translate("Muxora", "Show the output as bytes, or as text again"),
              [](TerminalPane* pane, const CommandContext&) {
                  pane->session().setShowsBytes(!pane->session().showsBytes());
                  return true;
              }, 19);
    addTransfers();

    add(u"terminal.toggleLog"_s, QCoreApplication::translate("Muxora", "Start or stop the log of the terminal"),
        [this](TerminalPane* pane, const CommandContext& context) {
            const QString path = pane->session().logPath();
            if (!path.isEmpty()) {
                pane->session().stopLog();
                windows_.setStatus(context.window, QCoreApplication::translate("Muxora", "The log is complete: %1").arg(path));
                return true;
            }
            QString error;
            const bool started = pane->startLog(&error);
            windows_.setStatus(context.window, started
                ? QCoreApplication::translate("Muxora", "Writing a log: %1").arg(pane->session().logPath())
                : QCoreApplication::translate("Muxora", "The log of the terminal could not be written: %1").arg(error));
            return started;
        });
    add(u"terminal.openLog"_s, QCoreApplication::translate("Muxora", "Open the log of the terminal"),
        [](TerminalPane* pane, const CommandContext&) {
            const QString path = pane->session().logPath();
            return !path.isEmpty() && QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        });
    add(u"terminal.saveText"_s, QCoreApplication::translate("Muxora", "Save the text of the terminal"),
        [this](TerminalPane* pane, const CommandContext& context) { return saveText(pane, context.window); });

    add(u"terminal.together.toggle"_s, QCoreApplication::translate("Muxora", "Type together: this terminal"),
        [this](TerminalPane* pane, const CommandContext&) {
            toggleTogether({pane});
            return true;
        }, -1, u"keyboard"_s, QCoreApplication::translate("Muxora", "Type together"));
    add(u"terminal.together.tab"_s, QCoreApplication::translate("Muxora", "Type together: all terminals of the tab"),
        [this](TerminalPane*, const CommandContext& context) {
            toggleTogether(terminalsOf(windows_, workspace_, {context.tab}));
            return true;
        });
    add(u"terminal.together.window"_s, QCoreApplication::translate("Muxora", "Type together: all terminals of the window"),
        [this](TerminalPane*, const CommandContext& context) {
            toggleTogether(terminalsOf(windows_, workspace_, windows_.model().orderedTabs(context.window)));
            return true;
        });
    commands.add({u"terminal.together.stop"_s, QCoreApplication::translate("Muxora", "Stop typing together"), u"terminal"_s, {},
                  [this](const CommandContext&) { return !together_.isEmpty(); },
                  [this](const CommandContext&) {
                      useTogether({});
                      return true;
                  }});
    windows_.registerStatusItem({togetherStatus, {}, QCoreApplication::translate("Muxora", "Click to stop typing together"),
                                 u"terminal.together.stop"_s});
}

void TerminalCommands::addTransfers()
{
    int order = 20;
    const auto add = [&](const QString& id, const QString& title, const std::function<void(TerminalPane*, QWindow*)>& run) {
        const auto applies = [this](const CommandContext& context) {
            const TerminalPane* pane = terminalAt(context);
            return pane && windows_.paneOptions(context.pane).contentType == "terminal.ssh"_L1 && pane->session().running();
        };
        windows_.commands().add({.id = id, .title = title, .category = u"terminal"_s,
                                 .enabled = applies,
                                 .execute = [this, run](const CommandContext& context) {
                                     run(terminalAt(context), workspace_.window(context.window));
                                     return true;
                                 },
                                 .contextMenus = {{ContextMenuTarget::Pane, {u"XMODEM/YMODEM"_s}, u"terminal.ssh"_s, order++}}});
    };
    // Meanwhile the terminal may have been connected again, perhaps to another device.
    const auto ifStillThere = [](TerminalPane* pane, auto transfer) {
        return [pane, transfer, connection = pane->session().connection()](const auto& chosen) {
            if (pane->session().connection() == connection)
                transfer(pane->session(), chosen);
        };
    };
    add(u"terminal.xmodem.receive"_s, QCoreApplication::translate("Muxora", "Receive a file with XMODEM…"), [=](TerminalPane* pane, QWindow* window) {
        chooseNewFile(QCoreApplication::translate("Muxora", "Save the received file as"), window, pane,
                      ifStillThere(pane, [](TerminalSession& session, const QString& file) { session.receiveFiles(TransferProtocol::Xmodem, file); }));
    });
    add(u"terminal.xmodem.send"_s, QCoreApplication::translate("Muxora", "Send a file with XMODEM…"), [=](TerminalPane* pane, QWindow* window) {
        chooseFile(QCoreApplication::translate("Muxora", "File to send"), window, pane, ifStillThere(pane, [](TerminalSession& session, const QString& file) {
            if (!file.isEmpty())
                session.sendFiles(TransferProtocol::Xmodem, {file});
        }));
    });
    add(u"terminal.ymodem.receive"_s, QCoreApplication::translate("Muxora", "Receive files with YMODEM…"), [=](TerminalPane* pane, QWindow*) {
        emit pane->receiveFolderNeeded(ifStillThere(pane, [](TerminalSession& session, const QString& folder) { session.receiveFiles(TransferProtocol::Ymodem, folder); }));
    });
    add(u"terminal.ymodem.send"_s, QCoreApplication::translate("Muxora", "Send files with YMODEM…"), [=](TerminalPane* pane, QWindow* window) {
        chooseFiles(QCoreApplication::translate("Muxora", "Files to send"), window, pane,
                    ifStillThere(pane, [](TerminalSession& session, const QStringList& files) { session.sendFiles(TransferProtocol::Ymodem, files); }));
    });
}

bool TerminalCommands::chooseEncoding(const CommandContext& context)
{
    PickRequest request;
    request.name = u"EncodingPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Encoding of this terminal");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for an encoding…");
    for (const auto& choice : windows_.settings().find(terminal_text::encoding)->choices)
        request.items.append({choice.value.toString(), choice.label, {}, {}});
    request.picked = [this, guard = QPointer(this), pane = context.pane](const QString& encoding) {
        if (!guard || !windows_.model().tabs().contains(windows_.model().tabForPane(pane)))
            return;
        QVariantMap state = windows_.paneOptions(pane).state;
        state.insert(terminal_text::encodingKey, encoding);
        windows_.setPaneState(pane, state);
    };
    return workspace_.pick(context.window, std::move(request));
}

TerminalPane* TerminalCommands::terminalAt(const CommandContext& context) const
{
    return muxora::terminalAt(workspace_, context.pane);
}

void TerminalCommands::toggleTogether(const QList<TerminalPane*>& panes)
{
    auto together = together_;
    if (std::ranges::all_of(panes, [&](TerminalPane* pane) { return together.contains(pane); }))
        together.removeIf([&](const auto& pane) { return panes.contains(pane); });
    else
        for (TerminalPane* pane : panes) {
            if (!together.contains(pane))
                together << pane;
        }
    useTogether(std::move(together));
}

void TerminalCommands::useTogether(QList<QPointer<TerminalPane>> panes)
{
    for (const auto& pane : std::exchange(together_, {})) {
        if (!pane)
            continue;
        pane->setCompanions({});
        disconnect(pane, &QObject::destroyed, this, nullptr);
    }
    panes.removeIf([](const auto& pane) { return !pane; });
    together_ = panes;
    const QList<TerminalPane*> members(together_.begin(), together_.end());
    for (TerminalPane* pane : members) {
        pane->setCompanions(members);
        connect(pane, &QObject::destroyed, this, [this] { useTogether(together_); });
    }
    windows_.setStatusItemText(togetherStatus,
                               together_.isEmpty() ? QString() : QCoreApplication::translate("Muxora", "Typing into %n terminals", nullptr, int(together_.size())),
                               QCoreApplication::translate("Muxora", "Click to stop typing together"));
}

bool TerminalCommands::saveText(TerminalPane* pane, WindowId window)
{
    SessionLog::Options options = pane->behavior().log;
    options.raw = options.timestamps = false;
    SessionLog file;
    const bool saved = file.open(options) && [&] {
        file.addLine(pane->session().terminal()->access([](terminal_core::Terminal& terminal) { return terminal.allText(); }));
        return file.write();
    }();
    windows_.setStatus(window, (saved ? QCoreApplication::translate("Muxora", "Saved: %1").arg(file.path())
                                      : QCoreApplication::translate("Muxora", "The text could not be saved: %1").arg(file.error())));
    return saved;
}

} // namespace muxora
