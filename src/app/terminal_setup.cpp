#include "terminal_setup.hpp"

#include "platform/windows/conpty_transport.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto contentType = u"terminal.local"_s;
const auto profileKey = u"profile"_s;

LocalProgram programFor(const TerminalProfile& profile)
{
    LocalProgram program{profile.commandLine, QFileInfo(profile.directory).isDir() ? profile.directory : QDir::homePath()};
    program.environment.insert(u"TERM_PROGRAM"_s, u"Muxora"_s);
    program.environment.insert(u"COLORTERM"_s, u"truecolor"_s);
    // The names of variables that WSL takes over.
    QStringList shared = program.environment.value(u"WSLENV"_s).split(u':', Qt::SkipEmptyParts);
    shared << u"TERM_PROGRAM"_s << u"COLORTERM"_s;
    program.environment.insert(u"WSLENV"_s, shared.join(u':'));
    for (const auto& [name, value] : profile.environment.asKeyValueRange()) {
        if (value.isEmpty())
            program.environment.remove(name);
        else
            program.environment.insert(name, value);
    }
    return program;
}

} // namespace

TerminalSetup::TerminalSetup(WindowManager& windows, QuickWorkspace& workspace, ProfileCatalog::Sources profiles)
    : QObject(&workspace)
    , windows_(windows)
    , workspace_(workspace)
    , profiles_(std::move(profiles))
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
    const auto connectTo = [this, id](const terminal_core::Size& size,
                                                      TerminalTransport::Callbacks callbacks,
                                                      QString* error) -> std::unique_ptr<TerminalTransport> {
        const TerminalProfile* profile = profiles_.find(id);
        if (!profile) {
            *error = QCoreApplication::translate("Muxora", "This shell is not installed any more.");
            return nullptr;
        }
        auto transport = ConptyTransport::start(programFor(*profile), size, std::move(callbacks), error);
        if (!transport)
            *error = QCoreApplication::translate("Muxora", "The terminal could not be started: %1").arg(*error);
        return transport;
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

bool TerminalSetup::open(const CommandContext& context, const QString& id)
{
    const TerminalProfile* profile = profiles_.find(id);
    return profile
        && !windows_.addTab(context.window, {profile->name, contentType, {{profileKey, id}}}, context.group).isNull();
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
    const auto* group = windows_.model().group(windows_.model().groupForTab(windows_.model().tabForPane(pane)));
    windows_.openDialog(group ? group->windowId : WindowId(), std::move(question));
}

} // namespace muxora
