#include "terminal_setup.hpp"

#include "platform/windows/conpty_transport.hpp"
#include "platform/windows/system_probe.hpp"
#include "terminal/profiles/shell_paths.hpp"
#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QPointer>
#include <QProcess>
#include <QUrl>
#include <qt_windows.h>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto contentType = u"terminal.local"_s;
const auto profileKey = u"profile"_s;
const auto directoryKey = u"directory"_s; // Where the shell is, as Windows names it.

// Of the file itself, zero when there is none. Qt would follow a shortcut, which
// can lead to any server, and Windows would log in there.
DWORD attributesOf(const QString& path)
{
    const DWORD attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()));
    return attributes == INVALID_FILE_ATTRIBUTES ? 0 : attributes;
}

LocalProgram programFor(const TerminalProfile& profile, const QString& directory)
{
    LocalProgram program{profile.commandLine, QDir::homePath()};
    const ShellPaths paths(profile.commandLine, SystemProbe());
    // Looking for the last one in WSL would wait until that has started.
    for (const QString& wanted : {profile.directory, paths.followsWorkingDirectory() ? directory : QString()}) {
        if (attributesOf(wanted) & FILE_ATTRIBUTE_DIRECTORY)
            program.workingDirectory = wanted;
    }
    program.environment.insert(u"TERM_PROGRAM"_s, u"Muxora"_s);
    program.environment.insert(u"COLORTERM"_s, u"truecolor"_s);
    // The names of variables that WSL takes over.
    QStringList shared = program.environment.value(u"WSLENV"_s).split(u':', Qt::SkipEmptyParts);
    shared << u"TERM_PROGRAM"_s << u"COLORTERM"_s;
    if (!directory.isEmpty() && !paths.followsWorkingDirectory()) {
        const auto variable = u"MUXORA_DIRECTORY"_s;
        program.commandLine = paths.startingIn(variable);
        program.environment.insert(variable, directory);
        shared << variable + u"/up"_s; // Only on the way there, as a path.
    }
    program.environment.insert(u"WSLENV"_s, shared.join(u':'));
    // The prompt is all that cmd can be told to do. It looks as before, and
    // reports the directory and where the prompt starts and ends.
    if (QProcess::splitCommand(profile.commandLine).value(0).endsWith(u"cmd.exe"_s, Qt::CaseInsensitive))
        program.environment.insert(u"PROMPT"_s, u"$e]9;9;$P$e\\$e]133;A$e\\"_s
            + program.environment.value(u"PROMPT"_s, u"$P$G"_s) + u"$e]133;B$e\\"_s);
    for (const auto& [name, value] : profile.environment.asKeyValueRange()) {
        if (value.isEmpty())
            program.environment.remove(name);
        else
            program.environment.insert(name, value);
    }
    return program;
}

void showInExplorer(const QString& file)
{
    QProcess explorer;
    explorer.setProgram(u"explorer.exe"_s);
    // It reads its command line in its own way: quotes around the path only.
    explorer.setNativeArguments(u"/select,\"%1\""_s.arg(QDir::toNativeSeparators(file)));
    explorer.startDetached();
}

} // namespace

TerminalSetup::TerminalSetup(WindowManager& windows, QuickWorkspace& workspace, ProfileCatalog::Sources profiles,
                             TerminalSettings settings)
    : QObject(&workspace)
    , windows_(windows)
    , workspace_(workspace)
    , profiles_(std::move(profiles))
    , settings_(settings)
{
    registerCommands();
    offerProfiles();
    const auto report = [this] {
        if (!profiles_.problem().isEmpty())
            windows_.setStatus(windows_.context().window, profiles_.problem());
    };
    connect(&profiles_, &ProfileCatalog::changed, this, [this, report] {
        offerProfiles();
        report();
    });
    QMetaObject::invokeMethod(this, report, Qt::QueuedConnection); // Once there is a window.
    windows_.setCloseGuard([this](const QVector<TabId>&) { return mayClose(); });
}

QQuickItem* TerminalSetup::create(const TabOptions& options, PaneId pane)
{
    if (options.contentType != contentType)
        return nullptr;
    const QString id = options.state.value(profileKey).toString();
    // Looked up when it starts, so that starting again takes what changed.
    const auto connectTo = [this, id, pane](const terminal_core::Size& size,
                                                      TerminalTransport::Callbacks callbacks,
                                                      QString* error) -> std::unique_ptr<TerminalTransport> {
        const TerminalProfile* profile = profiles_.find(id);
        if (!profile) {
            *error = QCoreApplication::translate("Muxora", "This shell is not installed any more.");
            return nullptr;
        }
        auto transport = ConptyTransport::start(
            programFor(*profile, windows_.paneOptions(pane).state.value(directoryKey).toString()), size, std::move(callbacks), error);
        if (!transport)
            *error = QCoreApplication::translate("Muxora", "The terminal could not be started: %1").arg(*error);
        return transport;
    };
    terminal_core::Options terminal;
    terminal.resizeRevealsHistory = false; // The pseudo console redraws its own screen.
    TerminalPane* item = createPane(terminal, connectTo, pane);
    connect(&item->session(), &TerminalSession::directoryReported, this, [this, id, pane](const QString& location) {
        const TerminalProfile* profile = profiles_.find(id);
        const QString directory = profile ? ShellPaths(profile->commandLine, SystemProbe()).toWindows(location) : QString();
        QVariantMap state = windows_.paneOptions(pane).state;
        if (directory.isEmpty())
            return;
        state.insert(directoryKey, directory);
        windows_.setPaneState(pane, state);
    });
    return item;
}

TerminalPane* TerminalSetup::createPane(const terminal_core::Options& options, TerminalSession::Connect connectTo, PaneId pane)
{
    auto* item = new TerminalPane(std::make_unique<TerminalSession>(options, std::move(connectTo)));
    item->view().setBuiltinGlyphs(settings_.builtinGlyphs);
    // Later: closing destroys the terminal that says so.
    connect(item, &TerminalPane::closeRequested, this,
            [this, pane] { windows_.closePane(windows_.model().tabForPane(pane), pane); }, Qt::QueuedConnection);
    connect(item, &TerminalPane::pasteNeedsConfirmation, this,
            [this, pane](const QString& text) { askToPaste(pane, text); });
    connect(item, &TerminalPane::linkActivated, this, [this, pane](const QString& address) { openLink(pane, address); });
    return item;
}

bool TerminalSetup::open(const CommandContext& context, const QString& id)
{
    const TerminalProfile* profile = profiles_.find(id);
    return profile
        && !windows_.addTab(context.window, {profile->name, contentType, {{profileKey, id}}}, context.group).isNull();
}

QStringList TerminalSetup::creationMenu() const
{
    const QList<TerminalProfile>& profiles = profiles_.profiles();
    QStringList menu;
    for (int i = 0; i < profiles.size(); ++i) {
        if (i && profiles.at(i).source != profiles.at(i - 1).source)
            menu << QString();
        menu << creationCommands_.at(i);
    }
    return menu;
}

void TerminalSetup::chooseProfile(const CommandContext& context)
{
    PickRequest request;
    request.name = u"ProfilePicker"_s;
    request.title = QCoreApplication::translate("Muxora", "New terminal");
    request.placeholder = QCoreApplication::translate("Muxora", "Search for a name or a command…");
    request.acceptText = QCoreApplication::translate("Muxora", "Open");
    request.columns = {QCoreApplication::translate("Muxora", "Terminal"), QCoreApplication::translate("Muxora", "Command")};
    for (const TerminalProfile& profile : profiles_.profiles())
        request.items.append({profile.id, {profile.name, profile.commandLine}});
    request.picked = [self = QPointer(this), context](const QString& id) {
        if (self)
            self->open(context, id);
    };
    workspace_.pick(context.window, std::move(request));
}

void TerminalSetup::offerProfiles()
{
    CommandRegistry& commands = windows_.commands();
    const QList<TerminalProfile>& profiles = profiles_.profiles();
    while (creationCommands_.size() > profiles.size())
        commands.remove(creationCommands_.takeLast());
    QStringList skipping = windows_.commandsToSkipContent();
    for (int i = 0; i < profiles.size(); ++i) {
        const QString title = QCoreApplication::translate("Muxora", "New terminal: %1").arg(profiles.at(i).name);
        if (i < creationCommands_.size()) {
            commands.setTitle(creationCommands_.at(i), title); // Keeps the keys that the user chose.
            continue;
        }
        const QString id = u"terminal.openProfile.%1"_s.arg(i + 1);
        // As in Windows Terminal, the first nine have keys.
        const auto keys = i < 9 ? QKeySequence(u"Ctrl+Shift+%1"_s.arg(i + 1)) : QKeySequence();
        commands.add({id, title, u"file"_s, keys, {},
                      [this, i](const CommandContext& context) { return open(context, profiles_.profiles().at(i).id); },
                      {u"file"_s, u"newTab"_s}, 2 + std::min(i, 7)});
        creationCommands_ << id;
        if (!skipping.contains(id))
            skipping << id;
    }
    windows_.setCommandsToSkipContent(skipping);
    emit creationCommandsChanged();
}

void TerminalSetup::addProfile(const TerminalProfile& original)
{
    DialogRequest request;
    request.name = u"AddProfileDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Add a terminal");
    request.fields = {
        {u"name"_s, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text, original.name},
        {u"command"_s, QCoreApplication::translate("Muxora", "Command line"), DialogField::Kind::Text,
         original.commandLine},
        {u"directory"_s, QCoreApplication::translate("Muxora", "Start in (your own folder when empty)"),
         DialogField::Kind::Text, original.directory}};
    request.acceptText = QCoreApplication::translate("Muxora", "Add");
    request.minimumSize = QSize(420, 0);
    const auto entered = [original](const QVariantMap& values) {
        const auto value = [&values](const QString& id) { return values.value(id).toString().trimmed(); };
        TerminalProfile profile = original;
        profile.name = value(u"name"_s);
        profile.commandLine = value(u"command"_s);
        profile.directory = value(u"directory"_s);
        return profile;
    };
    request.acceptable = [entered](const QVariantMap& values) {
        const TerminalProfile profile = entered(values);
        return !profile.name.isEmpty() && !profile.commandLine.isEmpty();
    };
    const WindowId window = windows_.context().window;
    request.accepted = [this, entered, window](const QVariantMap& values) {
        QString error;
        if (!profiles_.add(entered(values), &error))
            windows_.setStatus(window, error);
    };
    windows_.openDialog(window, std::move(request));
}

void TerminalSetup::configureShell(const TerminalProfile& profile, bool integrated)
{
    const WindowId window = windows_.context().window;
    const auto tell = [this, window](const QString& text) { windows_.setStatus(window, text); };
    shellIntegration_ = ShellIntegration::create(profile.commandLine, SystemProbe());
    shellIntegration_->load([this, window, tell, integrated, command = profile.commandLine,
                             shell = shellIntegration_.get()](const QString& error) {
        if (!error.isEmpty())
            return tell(error);
        // This names the distribution too.
        QString file = ShellPaths(command, SystemProbe()).toWindows(shell->file());
        if (file.isEmpty())
            file = QDir::toNativeSeparators(shell->file());
        if (!integrated && !shell->installed())
            return tell(QCoreApplication::translate("Muxora", "Muxora has added nothing to this file: %1").arg(file));
        DialogRequest request;
        request.name = u"ShellIntegrationDialog"_s;
        if (integrated) {
            request.title = QCoreApplication::translate("Muxora", "Let this shell report its directory");
            request.text = QCoreApplication::translate(
                "Muxora", "These lines are added to %1. They only do something in Muxora, and can be taken out again.")
                               .arg(file)
                + u"\n\n"_s + shell->lines();
            request.acceptText = QCoreApplication::translate("Muxora", "Add");
        } else {
            request.title = QCoreApplication::translate("Muxora", "No longer let this shell report its directory");
            request.text = QCoreApplication::translate("Muxora", "The lines that Muxora added are taken out of %1.").arg(file);
            request.acceptText = QCoreApplication::translate("Muxora", "Take out");
        }
        request.minimumSize = QSize(420, 0);
        request.applies = [this, shell] { return shellIntegration_.get() == shell; };
        request.accepted = [tell, integrated, shell = QPointer(shell)](const QVariantMap&) {
            if (!shell)
                return;
            const auto done = [tell](const QString& failure) {
                tell(failure.isEmpty() ? QCoreApplication::translate("Muxora", "Saved. It counts for terminals opened from now on.")
                                       : failure);
            };
            integrated ? shell->install(done) : shell->remove(done);
        };
        windows_.openDialog(window, std::move(request));
    });
}

void TerminalSetup::registerCommands()
{
    CommandRegistry& commands = windows_.commands();
    commands.add({u"terminal.new"_s, QCoreApplication::translate("Muxora", "New terminal"), u"file"_s, {},
                  [this](const CommandContext&) { return profiles_.preferred() != nullptr; },
                  [this](const CommandContext& context) { return open(context, profiles_.preferred()->id); },
                  {u"file"_s, u"newTab"_s}, 1});
    // A terminal needs Ctrl+T itself; Ctrl+Shift+T works everywhere.
    commands.setBindings(u"terminal.new"_s, {{QKeySequence(u"Ctrl+T"_s), {}, u"!contentCapturesKeys"_s},
                                             {QKeySequence(u"Ctrl+Shift+T"_s)}});
    commands.add({u"terminal.newWithProfile"_s, QCoreApplication::translate("Muxora", "New terminal, choose which…"),
                  u"file"_s, {}, [this](const CommandContext&) { return !profiles_.profiles().isEmpty(); },
                  [this](const CommandContext& context) {
                      chooseProfile(context);
                      return true;
                  }});
    commands.add({u"terminal.addProfile"_s, QCoreApplication::translate("Muxora", "Add a terminal…"), u"terminal"_s, {}, {},
                  [this](const CommandContext&) {
                      addProfile({});
                      return true;
                  }});
    const auto profileAt = [this](const CommandContext& context) {
        return profiles_.find(windows_.paneOptions(context.pane).state.value(profileKey).toString());
    };
    commands.add({u"terminal.duplicateProfile"_s,
                  QCoreApplication::translate("Muxora", "Add a terminal like this one…"), u"terminal"_s, {},
                  [profileAt](const CommandContext& context) { return profileAt(context) != nullptr; },
                  [this, profileAt](const CommandContext& context) {
                      addProfile(*profileAt(context));
                      return true;
                  }});
    const auto isShell = [profileAt](const CommandContext& context) {
        const TerminalProfile* profile = profileAt(context);
        return profile && ShellIntegration::create(profile->commandLine, SystemProbe()) != nullptr;
    };
    for (const bool integrated : {true, false})
        commands.add({integrated ? u"terminal.configureShellIntegration"_s : u"terminal.removeShellIntegration"_s,
                      integrated ? QCoreApplication::translate("Muxora", "Let this shell report its directory…")
                                 : QCoreApplication::translate("Muxora", "No longer let this shell report its directory…"),
                      u"terminal"_s, {}, isShell, [this, profileAt, integrated](const CommandContext& context) {
                          configureShell(*profileAt(context), integrated);
                          return true;
                      }});
    const QStringList everywhere{u"terminal.new"_s, u"terminal.copy"_s, u"terminal.paste"_s};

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
    windows_.openDialog(windowOf(pane), std::move(question));
}

// The address comes from whatever the program printed, so only what cannot do
// anything by itself opens at once.
void TerminalSetup::openLink(PaneId pane, const QString& address)
{
    const QUrl url(address, QUrl::StrictMode);
    const QString scheme = url.scheme();
    const auto tell = [this, pane](const QString& text) { windows_.setStatus(windowOf(pane), text); };
    if (!url.isValid() || scheme.isEmpty())
        return tell(QCoreApplication::translate("Muxora", "This is not an address that can be opened: %1").arg(address));
    if (scheme == u"http" || scheme == u"https" || scheme == u"mailto") {
        QDesktopServices::openUrl(url);
        return;
    }
    if (scheme == u"file") {
        const TerminalProfile* profile = profiles_.find(windows_.paneOptions(pane).state.value(profileKey).toString());
        const QString file = profile ? ShellPaths(profile->commandLine, SystemProbe()).toWindows(address) : QString();
        const DWORD attributes = attributesOf(file);
        if (attributes & FILE_ATTRIBUTE_DIRECTORY && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            QDesktopServices::openUrl(QUrl::fromLocalFile(file));
        else if (attributes)
            showInExplorer(file); // Opening it could run it, or lead to another computer.
        else
            tell(QCoreApplication::translate("Muxora", "This file is not on this computer: %1").arg(address));
        return;
    }
    DialogRequest question;
    question.name = u"OpenLinkDialog"_s;
    question.title = QCoreApplication::translate("Muxora", "Open this address?");
    question.text = QCoreApplication::translate("Muxora", "Another program opens it:") + u"\n\n"_s + address.left(500);
    question.acceptText = QCoreApplication::translate("Muxora", "Open");
    question.accepted = [url](const QVariantMap&) { QDesktopServices::openUrl(url); };
    windows_.openDialog(windowOf(pane), std::move(question));
}

WindowId TerminalSetup::windowOf(PaneId pane) const
{
    const auto* group = windows_.model().group(windows_.model().groupForTab(windows_.model().tabForPane(pane)));
    return group ? group->windowId : WindowId();
}

} // namespace muxora
