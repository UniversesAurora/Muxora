#include "compose_bar.hpp"

#include "terminal/terminal_pane.hpp"
#include "terminal_commands.hpp"

#include <terminal_view/terminal_view.hpp>

#include <QCoreApplication>
#include <QTimer>

using namespace window_system;

namespace muxora {
ComposeBar::ComposeBar(WindowManager& windows, QuickWorkspace& workspace, WindowId window, QStringList& sent,
                       QObject* parent)
    : QObject(parent)
    , windows_(windows)
    , workspace_(workspace)
    , window_(window)
    , sent_(sent)
{
    connect(&windows_, &WindowManager::layoutChanged, this, [this] {
        refresh();
        // Newly added panes are mounted asynchronously when QuickWorkspace syncs.
        queueRefresh();
    });
    connect(&windows_, &WindowManager::commandsChanged, this, &ComposeBar::refresh);
    refresh();
}

void ComposeBar::setTarget(Target target)
{
    if (target_ == target)
        return;
    target_ = target;
    emit targetChanged();
    refresh();
}

void ComposeBar::queueRefresh()
{
    if (refreshQueued_)
        return;
    refreshQueued_ = true;
    QTimer::singleShot(0, this, [this] {
        refreshQueued_ = false;
        refresh();
    });
}

void ComposeBar::watchTerminals()
{
    for (TerminalPane* pane : terminalsOf(windows_, workspace_, allTabs(windows_.model()))) {
        if (watched_.contains(pane))
            continue;
        watched_.insert(pane);
        connect(pane, &QObject::destroyed, this, [this, pane] {
            watched_.remove(pane);
            refresh();
        });
        connect(pane, &TerminalPane::companionsChanged, this, &ComposeBar::refresh);
        connect(&pane->view(), &terminal_view::TerminalView::markingChanged, this, &ComposeBar::refresh);
        TerminalSession& session = pane->session();
        connect(&session, &TerminalSession::started, this, &ComposeBar::refresh);
        connect(&session, &TerminalSession::opened, this, &ComposeBar::refresh);
        connect(&session, &TerminalSession::ended, this, &ComposeBar::refresh);
        connect(&session, &TerminalSession::transferChanged, this, &ComposeBar::refresh);
    }
}

void ComposeBar::refresh()
{
    watchTerminals();
    const int next = count(target_);
    if (next == receiverCount_)
        return;
    receiverCount_ = next;
    emit receiverCountChanged();
}

int ComposeBar::count(Target target) const
{
    return int(receivers(target).size());
}

bool ComposeBar::send(const QString& text)
{
    QString command = text;
    while (command.endsWith(u'\n') || command.endsWith(u'\r'))
        command.chop(1);
    if (command.isEmpty())
        return false;
    const QList<TerminalPane*> panes = receivers(target_);
    if (panes.isEmpty()) {
        windows_.setStatus(window_, QCoreApplication::translate("Muxora", "Nothing was sent: no terminal there can receive it now"));
        return false;
    }
    for (TerminalPane* pane : panes) {
        const auto& shared = pane->session().terminal();
        shared->access([&](terminal_core::Terminal& terminal) {
            (void)terminal.paste(command, true);
            terminal.sendKey({.action = terminal_core::KeyInput::Action::Press, .key = Qt::Key_Return});
            terminal.sendKey({.action = terminal_core::KeyInput::Action::Release, .key = Qt::Key_Return});
            terminal.scrollToBottom();
        });
        shared->notifyChanged();
    }
    if (sent_.isEmpty() || sent_.last() != command)
        sent_ << command;
    shown_ = -1;
    return true;
}

QString ComposeBar::older(const QString& current)
{
    if (sent_.isEmpty() || shown_ == 0)
        return current;
    if (shown_ < 0) {
        draft_ = current;
        shown_ = sent_.size();
    }
    return sent_.at(--shown_);
}

QString ComposeBar::newer(const QString& current)
{
    if (shown_ < 0)
        return current;
    if (++shown_ < sent_.size())
        return sent_.at(shown_);
    shown_ = -1;
    return draft_;
}

void ComposeBar::leave()
{
    if (QQuickItem* content = workspace_.content(windows_.context(window_).pane))
        content->forceActiveFocus();
}

QList<TerminalPane*> ComposeBar::receivers(Target target) const
{
    QList<TerminalPane*> panes;
    const LayoutModel& model = windows_.model();
    switch (target) {
    case Current:
        if (model.window(window_)) {
            if (TerminalPane* current = terminalAt(workspace_, windows_.context(window_).pane)) {
                panes << current;
                panes += current->companions();
            }
        }
        break;
    case Group:
        if (model.window(window_)) {
            if (const auto* group = model.group(windows_.context(window_).group))
                panes = terminalsOf(windows_, workspace_, group->tabs);
        }
        break;
    case Ssh:
        panes = terminalsOf(windows_, workspace_, allTabs(model));
        panes.removeIf([](const TerminalPane* pane) {
            return pane->session().protocol() != TerminalTransport::Protocol::Ssh;
        });
        break;
    case All:
        panes = terminalsOf(windows_, workspace_, allTabs(model));
        break;
    }
    panes.removeIf([](const TerminalPane* pane) {
        return !pane->session().acceptsInput() || pane->session().connecting() || pane->view().marking();
    });
    return panes;
}

} // namespace muxora
