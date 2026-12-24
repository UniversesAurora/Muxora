#include "session_restore.hpp"

#include "terminal/terminal_pane.hpp"

#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QScopedValueRollback>
#include <QTimer>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const QString restoreSessions = u"workbench.restoreSessions"_s;
const QString atATime = u"ssh.restore.maxConcurrent"_s;
const QString progress = u"sessions.restore"_s;

} // namespace

void SessionRestore::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"terminal"_s,
                  .id = restoreSessions,
                  .title = QCoreApplication::translate("Muxora", "After a restart"),
                  .description = QCoreApplication::translate("Muxora", "Connections are made anew: what ran in a terminal is not there any more."),
                  .kind = SettingDefinition::Kind::Choice,
                  .defaultValue = u"reconnect"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Open the windows of the last time and connect"), u"reconnect"_s},
                              {QCoreApplication::translate("Muxora", "Open the windows of the last time, connect only on Enter"), u"layout"_s},
                              {QCoreApplication::translate("Muxora", "Start with an empty window"), u"none"_s}}});
    // Hundreds of logins at once would slow down each other and the interface,
    // and OpenSSH refuses some of those beyond ten that have not logged in.
    settings.add({.category = u"terminal"_s,
                  .id = atATime,
                  .title = QCoreApplication::translate("Muxora", "Terminals that connect at the same time after a restart"),
                  .kind = SettingDefinition::Kind::Integer,
                  .defaultValue = 8,
                  .minimum = 1,
                  .maximum = 100});
}

SessionRestore::SessionRestore(WindowManager& windows, QuickWorkspace& workspace, QObject* parent)
    : QObject(parent)
    , windows_(windows)
    , workspace_(workspace)
{
    windows_.registerStatusItem({progress, {}, {}, {}});
    windows_.commands().add({u"terminal.restartEnded"_s,
                             QCoreApplication::translate("Muxora", "Connect all terminals again that have ended"), u"terminal"_s, {}, {},
                             [this](const CommandContext&) { return restartEnded(); }});
}

bool SessionRestore::wanted() const
{
    return windows_.settings().value(restoreSessions).toString() != "none"_L1;
}

void SessionRestore::during(const std::function<void()>& restoreLayout)
{
    {
        const QScopedValueRollback restoring(restoring_, true);
        restoreLayout();
    }
    // Once what is shown has its size and has started.
    QTimer::singleShot(0, this, &SessionRestore::begin);
}

void SessionRestore::follow(TerminalPane* terminal, PaneId pane)
{
    if (opened_.remove(pane)) {
        waiting_ << Waiting{pane, terminal, false};
        QTimer::singleShot(0, this, &SessionRestore::begin); // Once the others are there too.
        return;
    }
    if (!restoring_)
        return;
    if (windows_.settings().value(restoreSessions).toString() == "layout"_L1) {
        terminal->startOnEnter(QCoreApplication::translate("Muxora", "Not connected. Press Enter to connect."));
        return;
    }
    terminal->session().setMissed();
    waiting_ << Waiting{pane, terminal, false};
}

void SessionRestore::waitsForUser(PaneId pane)
{
    settled(pane);
}

bool SessionRestore::restartEnded()
{
    const LayoutModel& model = windows_.model();
    const auto before = waiting_.size();
    for (const TabId tab : model.tabs().keys()) {
        for (const PaneId pane : model.panes(tab)) {
            auto* terminal = qobject_cast<TerminalPane*>(workspace_.content(pane));
            if (terminal && !terminal->session().running() && !terminal->session().retrying()
                && std::ranges::find(waiting_, pane, &Waiting::pane) == waiting_.end())
                waiting_ << Waiting{pane, terminal, terminal->started()};
        }
    }
    if (waiting_.size() == before)
        return false;
    begin();
    return true;
}

void SessionRestore::begin()
{
    const auto visited = [this](const Waiting& waiting) {
        const LayoutModel& model = windows_.model();
        return model.tabs().value(model.tabForPane(waiting.pane)).visitedOrder;
    };
    std::ranges::stable_sort(waiting_, std::ranges::greater(), visited);
    // What is shown did not wait for its turn, but takes one.
    for (const Waiting& waiting : std::as_const(waiting_)) {
        if (waiting.terminal && !waiting.started && waiting.terminal->session().running())
            watch(waiting.pane, waiting.terminal);
    }
    waiting_.removeIf([this](const Waiting& waiting) { return starting_.contains(waiting.pane); });
    count_ = waiting_.size() + starting_.size();
    startNext();
}

void SessionRestore::startNext()
{
    while (!waiting_.isEmpty() && starting_.size() < windows_.settings().value(atATime).toInt()) {
        const auto [pane, terminal, started] = waiting_.takeFirst();
        if (!terminal || terminal->started() != started || terminal->session().running()) // The user was faster.
            continue;
        watch(pane, terminal);
        if (terminal->size().isEmpty())
            terminal->setSize(sizeFor(pane)); // Starts it, unless it has been started before.
        if (starting_.contains(pane) && !terminal->session().running())
            terminal->restart();
        // Starting a program takes a moment, so let others have their turn.
        QMetaObject::invokeMethod(this, &SessionRestore::startNext, Qt::QueuedConnection);
        break;
    }
    showProgress();
}

void SessionRestore::watch(PaneId pane, TerminalPane* terminal)
{
    starting_.insert(pane, terminal);
    const auto over = [this, pane] { settled(pane); };
    connect(&terminal->session(), &TerminalSession::opened, this, over);
    connect(&terminal->session(), &TerminalSession::ended, this, over);
    connect(&terminal->session(), &TerminalSession::retryScheduled, this, over);
    connect(terminal, &QObject::destroyed, this, over);
}

void SessionRestore::settled(PaneId pane)
{
    if (!starting_.contains(pane))
        return;
    if (const auto terminal = starting_.take(pane)) {
        terminal->session().disconnect(this);
        terminal->disconnect(this);
    }
    startNext();
}

QSizeF SessionRestore::sizeFor(PaneId pane) const
{
    const LayoutModel& model = windows_.model();
    if (const auto* group = model.group(model.groupForTab(model.tabForPane(pane)))) {
        const QQuickItem* shown = workspace_.content(model.tabs().value(group->activeTab).activePane);
        if (shown && !shown->size().isEmpty())
            return shown->size();
    }
    return TerminalPane::unseenSize;
}

void SessionRestore::showProgress()
{
    const qsizetype left = waiting_.size() + starting_.size();
    windows_.setStatusItemText(progress, left ? QCoreApplication::translate("Muxora", "Connecting: %1 of %2").arg(count_ - left).arg(count_)
                                              : QString());
}

} // namespace muxora
