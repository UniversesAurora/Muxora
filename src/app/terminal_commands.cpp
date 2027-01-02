#include "terminal_commands.hpp"

#include "control/session_control.hpp"
#include "file_chooser.hpp"
#include "terminal/terminal_pane.hpp"
#include "terminal/text_conversion.hpp"
#include "terminal_text.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/settings_registry.hpp>

#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto togetherStatus = u"terminal.together"_s;

const QStringList& encodingNames()
{
    static const QStringList names = [] {
        QStringList list;
        for (const QByteArray& name : TextConversion::encodings())
            list.append(QString::fromLatin1(name));
        return list;
    }();
    return names;
}

QString singleLineText(QString text)
{
    while (text.endsWith(u'\r') || text.endsWith(u'\n'))
        text.chop(1);
    text.replace(QRegularExpression(u"\\r\\n|[\\r\\n]"_s), u" "_s);
    return text;
}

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
    QSet<TerminalPane*> seen;
    const LayoutModel& model = windows.model();
    for (const TabId tab : tabs) {
        for (const PaneId pane : model.panes(tab)) {
            if (filter && !filter(windows.paneOptions(pane)))
                continue;
            if (auto* terminal = terminalAt(workspace, pane); terminal && !seen.contains(terminal)) {
                seen.insert(terminal);
                panes << terminal;
            }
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
    commands.addMenu({{u"terminal"_s}, QCoreApplication::translate("Muxora", "&Terminal"), 40});
    commands.addMenu({{u"terminal"_s}, {}, 30});
    commands.addMenu({{u"terminal"_s, u"together"_s}, QCoreApplication::translate("Muxora", "Type together"), 40});
    commands.addMenu({{u"terminal"_s}, {}, 50});
    commands.addMenu({{u"terminal"_s, u"log"_s}, QCoreApplication::translate("Muxora", "Log"), 60});
    commands.addMenu({{u"terminal"_s, u"transfer"_s}, QCoreApplication::translate("Muxora", "Send and receive files"), 70});
    commands.addMenu({{u"terminal"_s}, {}, 80});
    commands.addMenu({{u"terminal"_s, u"marks"_s}, QCoreApplication::translate("Muxora", "Marks and browsing"), 90});
    commands.addMenu({{u"terminal"_s, u"marks"_s}, {}, 25});

    using Handler = std::function<bool(TerminalPane*, const CommandContext&)>;
    struct MenuPlacement {
        QStringList path = {};
        int order = 0;
        int contextOrder = -1;
        bool startsGroup = false;
        QString icon = {};
        QString label = {};
    };
    const auto add = [this, &commands](const QString& id, const QString& title, const Handler& run, MenuPlacement placement = {},
                                       const QString& category = u"terminal"_s, std::function<bool(const CommandContext&)> enabled = {}) {
        // Enabled for every terminal, also when it has nothing to do: the keys
        // of a command that is not go to the program, and Ctrl+Shift+C would
        // interrupt it.
        Command command{.id = id, .title = title, .category = category,
                        .enabled = enabled ? std::move(enabled)
                                           : std::function<bool(const CommandContext&)>([this](const CommandContext& context) { return terminalAt(context) != nullptr; }),
                        .execute = [this, run](const CommandContext& context) { return run(terminalAt(context), context); },
                        .menuPath = std::move(placement.path), .menuOrder = placement.order,
                        .icon = std::move(placement.icon), .label = std::move(placement.label)};
        if (placement.contextOrder >= 0) { // For those of this computer and of servers.
            command.contextMenus = {{ContextMenuTarget::Pane, {}, u"terminal.local"_s, placement.contextOrder, placement.startsGroup},
                                    {ContextMenuTarget::Pane, {}, u"terminal.ssh"_s, placement.contextOrder, placement.startsGroup}};
        }
        commands.add(std::move(command));
    };
    const auto bind = [&commands](const QString& id, const QStringList& keys) {
        QVector<CommandBinding> bindings;
        for (const QString& key : keys)
            bindings << CommandBinding{QKeySequence(key), {}, u"terminalFocus"_s};
        commands.setBindings(id, bindings);
    };

    const auto terminalFocused = [this](const CommandContext& context) {
        const TerminalPane* pane = terminalAt(context);
        if (!pane)
            return false;
        const QVariantMap keys = windows_.contextKeys(context);
        // When a Quick window has active focus (including captured focus before
        // opening a menu), honor its focus context keys; otherwise fall back to
        // whether the terminal view still owns focus within the pane.
        if (keys.contains(u"textInputFocus"_s))
            return keys.value(u"terminalFocus"_s).toBool();
        return pane->view().hasFocus();
    };
    const auto addEdit = [this, &add, terminalFocused](const QString& id, const QString& title, const QString& textAction,
                                                       const Handler& run, MenuPlacement placement) {
        add(id, title,
            [this, textAction, run, terminalFocused](TerminalPane* pane, const CommandContext& context) {
                if (workspace_.canEditFocusedText(context.window, textAction).has_value())
                    return workspace_.editFocusedText(context.window, textAction);
                return terminalFocused(context) && pane && run(pane, context);
            },
            std::move(placement), u"edit"_s,
            [this, textAction, terminalFocused](const CommandContext& context) {
                if (const auto text = workspace_.canEditFocusedText(context.window, textAction))
                    return *text;
                return terminalFocused(context);
            });
    };

    // Edit menu commands: Copy, Paste and Select all target the focused text
    // editor or focused terminal; terminal-only edit items require terminal focus.
    addEdit(u"terminal.copy"_s, QCoreApplication::translate("Muxora", "Copy"), u"copy"_s,
            [](TerminalPane* pane, const CommandContext&) { return pane->copy(); },
            {.path = {u"edit"_s}, .order = 10, .contextOrder = 10});
    bind(u"terminal.copy"_s, {u"Ctrl+Shift+C"_s, u"Ctrl+Ins"_s});
    const auto hasSelection = [this, terminalFocused](const CommandContext& context) {
        if (!terminalFocused(context))
            return false;
        const TerminalPane* pane = terminalAt(context);
        return pane && pane->session().terminal()->access([](const terminal_core::Terminal& shown) { return shown.hasSelection(); });
    };
    add(u"terminal.copyWithFormatting"_s, QCoreApplication::translate("Muxora", "Copy with formatting"),
        [](TerminalPane* pane, const CommandContext&) { return pane->copy(true); }, {.path = {u"edit"_s}, .order = 12}, u"edit"_s, hasSelection);
    add(u"terminal.searchWeb"_s, QCoreApplication::translate("Muxora", "Search the web for the selected text"),
        [this](TerminalPane* pane, const CommandContext& context) { return searchWeb(*pane, context.window); },
        {.path = {u"edit"_s}, .order = 13, .contextOrder = 11}, u"edit"_s, hasSelection);
    addEdit(u"terminal.paste"_s, QCoreApplication::translate("Muxora", "Paste"), u"paste"_s,
            [](TerminalPane* pane, const CommandContext&) {
                pane->paste();
                return true;
            },
            {.path = {u"edit"_s}, .order = 15, .contextOrder = 12});
    bind(u"terminal.paste"_s, {u"Ctrl+Shift+V"_s, u"Shift+Ins"_s});
    windows_.addCommandsToSkipContent({u"terminal.copy"_s, u"terminal.paste"_s});

    add(u"terminal.pasteSelection"_s, QCoreApplication::translate("Muxora", "Paste selection"),
        [terminalFocused](TerminalPane* pane, const CommandContext& context) {
            if (!terminalFocused(context) || !pane)
                return false;
            const QString selected = pane->session().terminal()->access([](terminal_core::Terminal& shown) { return shown.selectedText(); });
            if (selected.isEmpty())
                return false;
            pane->pasteText(selected);
            return true;
        },
        {.path = {u"edit"_s}, .order = 20}, u"edit"_s, hasSelection);
    add(u"terminal.pasteSingleLine"_s, QCoreApplication::translate("Muxora", "Paste as single line"),
        [terminalFocused](TerminalPane* pane, const CommandContext& context) {
            if (!terminalFocused(context) || !pane)
                return false;
            const QString text = singleLineText(QGuiApplication::clipboard()->text());
            if (text.isEmpty())
                return false;
            pane->pasteText(text);
            return true;
        },
        {.path = {u"edit"_s}, .order = 22}, u"edit"_s, terminalFocused);
    addEdit(u"terminal.selectAll"_s, QCoreApplication::translate("Muxora", "Select all"), u"selectAll"_s,
            [](TerminalPane* pane, const CommandContext&) {
                const auto& terminal = pane->session().terminal();
                terminal->access([](terminal_core::Terminal& shown) { shown.selectAll(); });
                terminal->notifyChanged();
                return true;
            },
            {.path = {u"edit"_s}, .order = 25, .contextOrder = 14});
    add(u"terminal.selectOutput"_s, QCoreApplication::translate("Muxora", "Select last command output"),
        [terminalFocused](TerminalPane* pane, const CommandContext& context) {
            if (!terminalFocused(context) || !pane)
                return false;
            const auto& terminal = pane->session().terminal();
            const bool found = terminal->access([](terminal_core::Terminal& shown) { return shown.selectOutput(); });
            terminal->notifyChanged();
            return found;
        },
        {.path = {u"edit"_s}, .order = 28, .contextOrder = 16}, u"edit"_s, terminalFocused);
    add(u"terminal.clear"_s, QCoreApplication::translate("Muxora", "Clear screen"),
        [terminalFocused](TerminalPane* pane, const CommandContext& context) {
            if (!terminalFocused(context) || !pane)
                return false;
            pane->session().clear();
            return true;
        },
        {.path = {u"edit"_s}, .order = 70, .contextOrder = 24}, u"edit"_s, terminalFocused);
    add(u"terminal.reset"_s, QCoreApplication::translate("Muxora", "Reset terminal"),
        [terminalFocused](TerminalPane* pane, const CommandContext& context) {
            if (!terminalFocused(context) || !pane)
                return false;
            const auto& terminal = pane->session().terminal();
            terminal->access([](terminal_core::Terminal& shown) { shown.reset(); });
            terminal->notifyChanged();
            return true;
        },
        {.path = {u"edit"_s}, .order = 75}, u"edit"_s, terminalFocused);
    add(u"terminal.fontSizeReset"_s, QCoreApplication::translate("Muxora", "Reset terminal font size"),
        [](TerminalPane* pane, const CommandContext&) {
            pane->view().setZoom(0);
            return true;
        },
        {.path = {u"view"_s}, .order = 45}, u"view"_s);

    const auto goToPrompt = [](int count) {
        return [count](TerminalPane* pane, const CommandContext&) {
            const auto& terminal = pane->session().terminal();
            terminal->access([count](terminal_core::Terminal& shown) { shown.scrollToPrompt(count); });
            terminal->notifyChanged();
            return true;
        };
    };
    add(u"terminal.previousPrompt"_s, QCoreApplication::translate("Muxora", "Previous prompt"), goToPrompt(-1),
        {.path = {u"terminal"_s, u"marks"_s}, .order = 10});
    add(u"terminal.nextPrompt"_s, QCoreApplication::translate("Muxora", "Next prompt"), goToPrompt(1),
        {.path = {u"terminal"_s, u"marks"_s}, .order = 20});
    bind(u"terminal.previousPrompt"_s, {u"Ctrl+Shift+Up"_s});
    bind(u"terminal.nextPrompt"_s, {u"Ctrl+Shift+Down"_s});
    windows_.addCommandsToSkipContent({u"terminal.previousPrompt"_s, u"terminal.nextPrompt"_s});

    add(u"terminal.restart"_s, QCoreApplication::translate("Muxora", "Reconnect / restart"),
        [this](TerminalPane* pane, const CommandContext&) {
            const auto restart = [pane = QPointer(pane)] {
                if (pane)
                    pane->restart();
            };
            if (!askToEnd(windows_, pane->session().runningPrograms(), QCoreApplication::translate("Muxora", "Start the terminal again?"),
                          QCoreApplication::translate("Muxora", "Start again"), restart))
                restart();
            return true;
        },
        {.path = {u"terminal"_s}, .order = 10, .contextOrder = 32});
    const auto isConnectedRemote = [this](const CommandContext& context) {
        const TerminalPane* pane = terminalAt(context);
        return pane && windows_.paneOptions(context.pane).contentType == u"terminal.ssh" && isRemoteSessionActive(*pane);
    };
    const auto hangUp = [](TerminalPane* pane, const QString& type) {
        const bool connected = pane && type == u"terminal.ssh" && isRemoteSessionActive(*pane);
        if (connected)
            pane->session().hangUp();
        return connected;
    };
    commands.add({.id = u"terminal.disconnect"_s, .title = QCoreApplication::translate("Muxora", "Disconnect"),
                  .category = u"terminal"_s,
                  .enabled = isConnectedRemote,
                  .execute = [this, hangUp](const CommandContext& context) {
                      return hangUp(terminalAt(context), windows_.paneOptions(context.pane).contentType);
                  },
                  .menuPath = {u"terminal"_s}, .menuOrder = 15,
                  .contextMenus = {{ContextMenuTarget::Pane, {}, u"terminal.ssh"_s, 34}}});
    commands.add({.id = u"terminal.disconnectAll"_s, .title = QCoreApplication::translate("Muxora", "Disconnect all"),
                  .category = u"terminal"_s,
                  .enabled = [this](const CommandContext&) {
                      const LayoutModel& model = windows_.model();
                      for (const TabId tab : model.tabs().keys()) {
                          for (const PaneId pane : model.panes(tab)) {
                              if (windows_.paneOptions(pane).contentType != u"terminal.ssh")
                                  continue;
                              if (const auto* terminal = muxora::terminalAt(workspace_, pane); terminal && isRemoteSessionActive(*terminal))
                                  return true;
                          }
                      }
                      return false;
                  },
                  .execute = [this, hangUp](const CommandContext&) {
                      int count = 0;
                      for (TerminalPane* terminal : terminalsOf(windows_, workspace_, allTabs(windows_.model()),
                                                                [](const TabOptions& pane) { return pane.contentType == u"terminal.ssh"; }))
                          count += hangUp(terminal, u"terminal.ssh"_s);
                      return count > 0;
                  },
                  .menuPath = {u"terminal"_s}, .menuOrder = 20});

    // Of those whose text can have another form than that of this computer.
    const auto remoteApplies = [this](const CommandContext& context) {
        return terminalAt(context) && windows_.paneOptions(context.pane).contentType == "terminal.ssh"_L1;
    };
    commands.add({.id = u"terminal.chooseEncoding"_s, .title = QCoreApplication::translate("Muxora", "Encoding…"),
                  .category = u"terminal"_s,
                  .enabled = remoteApplies,
                  .execute = [this](const CommandContext& context) { return chooseEncoding(context); },
                  .menuPath = {u"terminal"_s}, .menuOrder = 65,
                  .contextMenus = {{ContextMenuTarget::Pane, {}, u"terminal.ssh"_s, 40, true}},
                  .arguments = {{terminal_text::encodingKey, CommandArgument::Type::Text,
                                 QCoreApplication::translate("Muxora", "Character encoding for this terminal; asks when omitted."),
                                 encodingNames()}}});
    commands.add({.id = u"terminal.toggleBytes"_s, .title = QCoreApplication::translate("Muxora", "Show output as bytes"),
                  .category = u"terminal"_s,
                  .enabled = remoteApplies,
                  .execute = [this](const CommandContext& context) {
                      terminalAt(context)->session().setShowsBytes(!terminalAt(context)->session().showsBytes());
                      return true;
                  },
                  .menuPath = {u"terminal"_s}, .menuOrder = 67});
    addTransfers();

    add(u"terminal.toggleLog"_s, QCoreApplication::translate("Muxora", "Start or stop logging"),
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
        },
        {.path = {u"terminal"_s, u"log"_s}, .order = 10, .contextOrder = 38});
    add(u"terminal.openLog"_s, QCoreApplication::translate("Muxora", "Open log file"),
        [](TerminalPane* pane, const CommandContext&) {
            const QString path = pane->session().logPath();
            return !path.isEmpty() && QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        },
        {.path = {u"terminal"_s, u"log"_s}, .order = 20}, u"terminal"_s,
        [this](const CommandContext& context) {
            const TerminalPane* pane = terminalAt(context);
            return pane && !pane->session().logPath().isEmpty();
        });
    add(u"terminal.saveText"_s, QCoreApplication::translate("Muxora", "Save terminal text…"),
        [this](TerminalPane* pane, const CommandContext& context) { return saveText(pane, context.window); },
        {.path = {u"terminal"_s, u"log"_s}, .order = 30});

    add(u"terminal.together.toggle"_s, QCoreApplication::translate("Muxora", "Type together: pane"),
        [this](TerminalPane* pane, const CommandContext&) {
            toggleTogether({pane});
            return true;
        },
        {.path = {u"terminal"_s, u"together"_s}, .order = 10, .contextOrder = 36,
         .icon = u"keyboard"_s, .label = QCoreApplication::translate("Muxora", "Type together")});
    add(u"terminal.together.tab"_s, QCoreApplication::translate("Muxora", "Type together: tab"),
        [this](TerminalPane*, const CommandContext& context) {
            toggleTogether(terminalsOf(windows_, workspace_, {context.tab}));
            return true;
        },
        {.path = {u"terminal"_s, u"together"_s}, .order = 20});
    add(u"terminal.together.window"_s, QCoreApplication::translate("Muxora", "Type together: window"),
        [this](TerminalPane*, const CommandContext& context) {
            toggleTogether(terminalsOf(windows_, workspace_, windows_.model().orderedTabs(context.window)));
            return true;
        },
        {.path = {u"terminal"_s, u"together"_s}, .order = 30});
    commands.add({.id = u"terminal.together.stop"_s, .title = QCoreApplication::translate("Muxora", "Stop typing together"),
                  .category = u"terminal"_s,
                  .enabled = [this](const CommandContext&) { return !together_.isEmpty(); },
                  .execute = [this](const CommandContext&) {
                      useTogether({});
                      return true;
                  },
                  .menuPath = {u"terminal"_s, u"together"_s}, .menuOrder = 40});
    windows_.registerStatusItem({togetherStatus, {}, QCoreApplication::translate("Muxora", "Click to stop typing together"),
                                 u"terminal.together.stop"_s});
}

void TerminalCommands::addTransfers()
{
    int order = 42;
    int menuOrder = 10;
    const QString transferMenu = QCoreApplication::translate("Muxora", "Send and receive files");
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
                                 .menuPath = {u"terminal"_s, u"transfer"_s}, .menuOrder = menuOrder,
                                 .contextMenus = {{ContextMenuTarget::Pane, {transferMenu}, u"terminal.ssh"_s, order++}}});
        menuOrder += 10;
    };
    // Meanwhile the terminal may have been connected again, perhaps to another device.
    const auto ifStillThere = [](TerminalPane* pane, auto transfer) {
        return [pane, transfer, connection = pane->session().connection()](const auto& chosen) {
            if (pane->session().connection() == connection)
                transfer(pane->session(), chosen);
        };
    };
    add(u"terminal.xmodem.send"_s, QCoreApplication::translate("Muxora", "Send file (XMODEM)…"), [=](TerminalPane* pane, QWindow* window) {
        chooseFile(QCoreApplication::translate("Muxora", "File to send"), window, pane, ifStillThere(pane, [](TerminalSession& session, const QString& file) {
            if (!file.isEmpty())
                session.sendFiles(TransferProtocol::Xmodem, {file});
        }));
    });
    add(u"terminal.xmodem.receive"_s, QCoreApplication::translate("Muxora", "Receive file (XMODEM)…"), [=](TerminalPane* pane, QWindow* window) {
        chooseNewFile(QCoreApplication::translate("Muxora", "Save the received file as"), window, pane,
                      ifStillThere(pane, [](TerminalSession& session, const QString& file) { session.receiveFiles(TransferProtocol::Xmodem, file); }));
    });
    add(u"terminal.ymodem.send"_s, QCoreApplication::translate("Muxora", "Send files (YMODEM)…"), [=](TerminalPane* pane, QWindow* window) {
        chooseFiles(QCoreApplication::translate("Muxora", "Files to send"), window, pane,
                    ifStillThere(pane, [](TerminalSession& session, const QStringList& files) { session.sendFiles(TransferProtocol::Ymodem, files); }));
    });
    add(u"terminal.ymodem.receive"_s, QCoreApplication::translate("Muxora", "Receive files (YMODEM)…"), [=](TerminalPane* pane, QWindow*) {
        emit pane->receiveFolderNeeded(ifStillThere(pane, [](TerminalSession& session, const QString& folder) { session.receiveFiles(TransferProtocol::Ymodem, folder); }));
    });
}

bool TerminalCommands::applyEncoding(PaneId pane, const QString& encoding)
{
    if (!windows_.model().tabs().contains(windows_.model().tabForPane(pane)))
        return false;
    QVariantMap state = windows_.paneOptions(pane).state;
    state.insert(terminal_text::encodingKey, encoding);
    windows_.setPaneState(pane, state);
    return true;
}

bool TerminalCommands::chooseEncoding(const CommandContext& context)
{
    if (context.args.contains(terminal_text::encodingKey))
        return applyEncoding(context.pane, context.args.value(terminal_text::encodingKey).toString());
    PickRequest request;
    request.name = u"EncodingPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Terminal encoding");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for an encoding…");
    for (const auto& choice : windows_.settings().find(terminal_text::encoding)->choices)
        request.items.append({choice.value.toString(), choice.label, {}, {}});
    request.picked = [this, guard = QPointer(this), pane = context.pane](const QString& encoding) {
        if (guard)
            applyEncoding(pane, encoding);
    };
    return workspace_.pick(context.window, std::move(request));
}

bool TerminalCommands::searchWeb(const TerminalPane& pane, WindowId window)
{
    const QString text = pane.session().terminal()->access([](const terminal_core::Terminal& shown) { return shown.selectedText(); }).simplified();
    QString address = windows_.settings().value(u"terminal.searchWebUrl"_s).toString();
    address.replace(u"%s"_s, QString::fromLatin1(QUrl::toPercentEncoding(text)));
    if (QDesktopServices::openUrl(QUrl(address)))
        return true;
    windows_.setStatus(window, QCoreApplication::translate("Muxora", "Could not open %1.").arg(address));
    return false;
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
