#include "terminal_setup.hpp"

#include "platform/windows/conpty_transport.hpp"
#include "platform/windows/system_probe.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QDir>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto contentType = u"terminal.local"_s;
const auto profileKey = u"profile"_s;

LocalProgram programFor(const TerminalProfile& profile)
{
    LocalProgram program{profile.commandLine, QDir::homePath()};
    program.environment.insert(u"TERM_PROGRAM"_s, u"Muxora"_s);
    program.environment.insert(u"COLORTERM"_s, u"truecolor"_s);
    // The names of variables that WSL takes over.
    QStringList shared = program.environment.value(u"WSLENV"_s).split(u':', Qt::SkipEmptyParts);
    shared << u"TERM_PROGRAM"_s << u"COLORTERM"_s;
    program.environment.insert(u"WSLENV"_s, shared.join(u':'));
    return program;
}

} // namespace

TerminalSetup::TerminalSetup(WindowManager& windows, QuickWorkspace& workspace)
    : QObject(&workspace)
    , windows_(windows)
    , workspace_(workspace)
    , profiles_(detectProfiles(SystemProbe()))
{
    registerCommands();
    windows_.setCloseGuard([this](const QVector<TabId>&) { return mayClose(); });
}

QQuickItem* TerminalSetup::create(const TabOptions& options, PaneId pane)
{
    if (options.contentType != contentType)
        return nullptr;
    const QString id = options.state.value(profileKey).toString();
    const auto connectTo = [profiles = profiles_, id](const terminal_core::Size& size,
                                                      TerminalTransport::Callbacks callbacks,
                                                      QString* error) -> std::unique_ptr<TerminalTransport> {
        for (const TerminalProfile& profile : profiles) {
            if (profile.id != id)
                continue;
            auto transport = ConptyTransport::start(programFor(profile), size, std::move(callbacks), error);
            if (!transport)
                *error = QCoreApplication::translate("Muxora", "The terminal could not be started: %1").arg(*error);
            return transport;
        }
        *error = QCoreApplication::translate("Muxora", "This shell is not installed any more.");
        return nullptr;
    };
    terminal_core::Options terminal;
    terminal.resizeRevealsHistory = false; // The pseudo console redraws its own screen.
    return createPane(terminal, connectTo, pane);
}

TerminalPane* TerminalSetup::createPane(const terminal_core::Options& options, TerminalSession::Connect connectTo, PaneId pane)
{
    auto* item = new TerminalPane(std::make_unique<TerminalSession>(options, std::move(connectTo)));
    // Later: closing destroys the terminal that says so.
    connect(item, &TerminalPane::closeRequested, this,
            [this, pane] { windows_.closePane(windows_.model().tabForPane(pane), pane); }, Qt::QueuedConnection);
    connect(item, &TerminalPane::pasteNeedsConfirmation, this,
            [this, pane](const QString& text) { askToPaste(pane, text); });
    return item;
}

void TerminalSetup::registerCommands()
{
    const auto open = [this](const CommandContext& context, const TerminalProfile& profile) {
        return !windows_.addTab(context.window, {profile.name, contentType, {{profileKey, profile.id}}}, context.group)
                    .isNull();
    };
    CommandRegistry& commands = windows_.commands();
    commands.add({u"terminal.new"_s, QCoreApplication::translate("Muxora", "New terminal"), u"file"_s, {},
                  [this](const CommandContext&) { return !profiles_.isEmpty(); },
                  [this, open](const CommandContext& context) { return open(context, profiles_.first()); },
                  {u"file"_s, u"newTab"_s}, 1});
    // A terminal needs Ctrl+T itself; Ctrl+Shift+T works everywhere.
    commands.setBindings(u"terminal.new"_s, {{QKeySequence(u"Ctrl+T"_s), {}, u"!contentCapturesKeys"_s},
                                             {QKeySequence(u"Ctrl+Shift+T"_s)}});
    QStringList everywhere{u"terminal.new"_s, u"terminal.copy"_s, u"terminal.paste"_s};
    for (qsizetype i = 0; i < profiles_.size(); ++i) {
        const TerminalProfile& profile = profiles_.at(i);
        const QString id = u"terminal.openProfile.%1"_s.arg(i + 1);
        // As in Windows Terminal, the first nine have keys.
        const auto keys = i < 9 ? QKeySequence(u"Ctrl+Shift+%1"_s.arg(i + 1)) : QKeySequence();
        commands.add({id, QCoreApplication::translate("Muxora", "New terminal: %1").arg(profile.name), u"file"_s, keys,
                      {}, [open, profile](const CommandContext& context) { return open(context, profile); },
                      {u"file"_s, u"newTab"_s}, 2 + int(std::min<qsizetype>(i, 7))});
        creationCommands_ << id;
        everywhere << id;
    }

    const auto terminalAt = [this](const CommandContext& context) {
        return qobject_cast<TerminalPane*>(workspace_.content(context.pane));
    };
    const auto enabled = [terminalAt](const CommandContext& context) { return terminalAt(context) != nullptr; };
    commands.add({u"terminal.copy"_s, QCoreApplication::translate("Muxora", "Copy from the terminal"), u"terminal"_s,
                  {}, enabled, [terminalAt](const CommandContext& context) { return terminalAt(context)->copy(); }});
    commands.setBindings(u"terminal.copy"_s, {{QKeySequence(u"Ctrl+Shift+C"_s), {}, u"terminalFocus"_s},
                                              {QKeySequence(u"Ctrl+Ins"_s), {}, u"terminalFocus"_s}});
    commands.add({u"terminal.paste"_s, QCoreApplication::translate("Muxora", "Paste into the terminal"),
                  u"terminal"_s, {}, enabled, [terminalAt](const CommandContext& context) {
                      terminalAt(context)->paste();
                      return true;
                  }});
    commands.setBindings(u"terminal.paste"_s, {{QKeySequence(u"Ctrl+Shift+V"_s), {}, u"terminalFocus"_s},
                                               {QKeySequence(u"Shift+Ins"_s), {}, u"terminalFocus"_s}});
    windows_.setCommandsToSkipContent(windows_.commandsToSkipContent() + everywhere);
}

bool TerminalSetup::mayClose()
{
    QStringList programs;
    const auto pending = windows_.pendingClose();
    for (const PaneId pane : pending.panes) {
        if (closeApproved_.contains(pane))
            continue;
        if (const auto* terminal = qobject_cast<TerminalPane*>(workspace_.content(pane)))
            programs += terminal->session().runningPrograms();
    }
    if (programs.isEmpty())
        return true;
    programs.removeDuplicates();
    DialogRequest question;
    question.name = u"CloseTerminalDialog"_s;
    question.title = QCoreApplication::translate("Muxora", "Close terminals?");
    question.text = QCoreApplication::translate("Muxora", "Still running: %1\n\nClosing ends these programs.")
                        .arg(programs.join(u", "_s));
    question.acceptText = QCoreApplication::translate("Muxora", "Close");
    question.accepted = [this, pending](const QVariantMap&) {
        closeApproved_ = pending.panes;
        pending.repeat();
        closeApproved_.clear();
    };
    // Without a dialog there is nobody to ask.
    return windows_.openDialog(windows_.context().window, std::move(question)) == 0;
}

void TerminalSetup::askToPaste(PaneId pane, const QString& text)
{
    constexpr int shownLines = 8;
    constexpr int shownColumns = 100;
    const QStringList lines = text.split(u'\n');
    QStringList shown;
    for (const QString& line : lines.first(std::min<qsizetype>(lines.size(), shownLines)))
        shown += line.size() > shownColumns ? line.left(shownColumns) + u'…' : line;
    if (lines.size() > shownLines)
        shown += u"…"_s;
    DialogRequest question;
    question.name = u"PasteDialog"_s;
    question.title = QCoreApplication::translate("Muxora", "Paste several lines?");
    question.text = QCoreApplication::translate("Muxora", "The program may run each line as soon as it is pasted.")
        + u"\n\n"_s + shown.join(u'\n');
    question.acceptText = QCoreApplication::translate("Muxora", "Paste");
    question.applies = [this, pane] { return !windows_.model().tabForPane(pane).isNull(); };
    question.accepted = [this, pane, text](const QVariantMap&) {
        if (auto* terminal = qobject_cast<TerminalPane*>(workspace_.content(pane)))
            terminal->pasteConfirmed(text);
    };
    const auto* group = windows_.model().group(windows_.model().groupForTab(windows_.model().tabForPane(pane)));
    windows_.openDialog(group ? group->windowId : WindowId(), std::move(question));
}

} // namespace muxora
