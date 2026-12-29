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

bool isEnded(const TerminalPane* terminal)
{
    return terminal && !terminal->session().running() && !terminal->session().retrying() && !terminal->session().waiting();
}

} // namespace

void SessionRestore::declareSettings(SettingsRegistry& settings)
{
    settings.add({.category = u"terminal/restart"_s,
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
    settings.add({.category = u"terminal/restart"_s,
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
    windows_.commands().add({.id = u"terminal.restartEnded"_s,
                             .title = QCoreApplication::translate("Muxora", "Reconnect ended terminals"), .category = u"terminal"_s,
                             .enabled = [this](const CommandContext&) { return hasEndedTerminals(); },
                             .execute = [this](const CommandContext&) { return restartEnded(); },
                             .menuPath = {u"terminal"_s}, .menuOrder = 25});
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
        enqueue(pane, terminal);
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
    enqueue(pane, terminal);
}

bool SessionRestore::hasEndedTerminals() const
{
    const LayoutModel& model = windows_.model();
    for (const TabId tab : model.tabs().keys()) {
        for (const PaneId pane : model.panes(tab)) {
            if (isEnded(qobject_cast<TerminalPane*>(workspace_.content(pane))))
                return true;
        }
    }
    return false;
}

bool SessionRestore::restartEnded()
{
    const LayoutModel& model = windows_.model();
    bool found = false;
    for (const TabId tab : model.tabs().keys()) {
        for (const PaneId pane : model.panes(tab)) {
            auto* terminal = qobject_cast<TerminalPane*>(workspace_.content(pane));
            if (!isEnded(terminal))
                continue;
            enqueue(pane, terminal);
            found = true;
        }
    }
    if (found)
        begin();
    return found;
}

QList<SessionRestore::Entry>::iterator SessionRestore::find(PaneId pane)
{
    return std::ranges::find(queue_, pane, &Entry::pane);
}

void SessionRestore::enqueue(PaneId pane, TerminalPane* terminal)
{
    queue_ << Entry{pane, terminal};
    TerminalSession& session = terminal->session();
    session.setWaiting();
    // Also by the user, or since it is shown: that does not wait for its turn,
    // but takes one.
    connect(&session, &TerminalSession::started, this, [this, pane] { find(pane)->starting = true; });
    const auto over = [this, pane] { settled(pane); };
    connect(&session, &TerminalSession::opened, this, over);
    connect(&session, &TerminalSession::ended, this, over);
    connect(&session, &TerminalSession::retryScheduled, this, over);
    connect(terminal, &TerminalPane::startDeferredChanged, this, &SessionRestore::startNext);
    connect(terminal, &QObject::destroyed, this, over);
}

void SessionRestore::settled(PaneId pane)
{
    const auto entry = find(pane);
    if (entry == queue_.end())
        return;
    if (entry->terminal) {
        entry->terminal->session().disconnect(this);
        entry->terminal->disconnect(this);
    }
    queue_.erase(entry);
    // Later, as more may go at the same time: those of a window that closes,
    // or that the user disconnects.
    QMetaObject::invokeMethod(this, &SessionRestore::startNext, Qt::QueuedConnection);
}

void SessionRestore::begin()
{
    const auto visited = [this](const Entry& entry) {
        const LayoutModel& model = windows_.model();
        return model.tabs().value(model.tabForPane(entry.pane)).visitedOrder;
    };
    std::ranges::stable_sort(queue_, std::ranges::greater(), visited);
    count_ = queue_.size();
    startNext();
}

void SessionRestore::startNext()
{
    // A pane that was closed is deleted a moment later.
    const auto next = std::ranges::find_if(queue_, [this](const Entry& entry) {
        return !entry.starting && entry.terminal && !entry.terminal->startDeferred()
            && !windows_.model().tabForPane(entry.pane).isNull();
    });
    if (next != queue_.end() && std::ranges::count(queue_, true, &Entry::starting) < windows_.settings().value(atATime).toInt()) {
        TerminalPane* terminal = next->terminal;
        if (terminal->size().isEmpty())
            terminal->setSize(sizeFor(next->pane)); // Starts it, unless it has been started before.
        if (terminal->session().waiting())
            terminal->restart();
        // Starting a program takes a moment, so let others have their turn.
        QMetaObject::invokeMethod(this, &SessionRestore::startNext, Qt::QueuedConnection);
    }
    showProgress();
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
    const qsizetype left = queue_.size();
    windows_.setStatusItemText(progress, left ? QCoreApplication::translate("Muxora", "Connecting: %1 of %2").arg(count_ - left).arg(count_)
                                              : QString());
}

} // namespace muxora
