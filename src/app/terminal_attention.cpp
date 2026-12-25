#include "terminal_attention.hpp"

#include "beep.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/settings_registry.hpp>

#include <QGuiApplication>
#include <QQuickWindow>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

const auto waitingStatus = u"terminal.attention"_s;

PaneActivity shown(const TerminalActivity& activity)
{
    using State = TerminalActivity::State;
    using Progress = terminal_core::Progress::State;
    PaneActivity result{.message = activity.message(), .unread = activity.unread(), .notice = activity.notice()};
    switch (activity.state()) {
    case State::Idle: break;
    case State::Done: result.state = PaneActivity::State::Done; break;
    case State::Working: result.state = PaneActivity::State::Working; break;
    case State::Error: result.state = PaneActivity::State::Error; break;
    case State::Waiting: result.state = PaneActivity::State::Waiting; break;
    }
    result.percent = activity.progress().percent;
    switch (activity.progress().state) {
    case Progress::None: break;
    case Progress::Normal: result.progress = PaneActivity::Progress::Known; break;
    case Progress::Indeterminate: result.progress = PaneActivity::Progress::Unknown; break;
    case Progress::Paused: result.progress = PaneActivity::Progress::Paused; break;
    case Progress::Error: result.progress = PaneActivity::Progress::Failed; break;
    }
    return result;
}

} // namespace

TerminalAttention::TerminalAttention(WindowManager& windows, QuickWorkspace& workspace, ShowNotification notify, QObject* parent)
    : QObject(parent)
    , windows_(windows)
    , workspace_(workspace)
    , notify_(std::move(notify))
{
    windows_.registerStatusItem({waitingStatus, {}, {}, u"workspace.nextAttention"_s});
    connect(&windows_, &WindowManager::paneActivityChanged, this, &TerminalAttention::countThem);
    connect(&windows_, &WindowManager::layoutChanged, this, &TerminalAttention::countThem); // Panes go.
}

void TerminalAttention::follow(TerminalPane* terminal, PaneId pane, const std::function<Bell()>& bell)
{
    TerminalSession* session = &terminal->session();
    connect(session, &QObject::destroyed, this, [pane] { removeSystemNotification(pane); });
    connect(session, &TerminalSession::activityChanged, this, [this, session, pane, called = 0, notified = false]() mutable {
        const TerminalActivity activity = session->activity();
        windows_.setPaneActivity(pane, shown(activity));
        if (notified && !windows_.paneActivity(pane).needsUser()) { // It went on by itself.
            removeSystemNotification(pane);
            notified = false;
        }
        // Nobody has to be called to what they look at.
        if (std::exchange(called, activity.calls()) == activity.calls() || !windows_.paneActivity(pane).needsUser())
            return;
        flash(pane);
        if (!notify_ || QGuiApplication::applicationState() == Qt::ApplicationActive || !windows_.settings().value(systemNotifications).toBool())
            return;

        const LayoutModel& model = windows_.model();
        const auto tab = model.tabForPane(pane);
        notified = notify_({model.tab(tab)->title, activity.reason(), model.group(model.groupForTab(tab))->windowId, pane});
    });
    connect(session, &TerminalSession::bellRang, this, [this, pane, bell] {
        const Bell wanted = bell();
        if (wanted.sounds)
            beep();
        if (wanted.flashes)
            flash(pane);
    });
    connect(&windows_, &WindowManager::paneActivitySeen, session, [session, pane](PaneId seen) {
        if (seen == pane)
            session->activitySeen();
    });
}

void TerminalAttention::flash(PaneId pane)
{
    const LayoutModel& model = windows_.model();
    const GroupRecord* group = model.group(model.groupForTab(model.tabForPane(pane)));
    if (QQuickWindow* window = group ? workspace_.window(group->windowId) : nullptr)
        window->alert(0); // Nothing if it is the active one.
}

void TerminalAttention::countThem()
{
    const auto count = windows_.panesNeedingUser().size();
    windows_.setStatusItemText(waitingStatus,
                               count == 0 ? QString() : QCoreApplication::translate("Muxora", "%n panes need you", nullptr, int(count)),
                               QCoreApplication::translate("Muxora", "Click to go to the next one"));
}

} // namespace muxora
