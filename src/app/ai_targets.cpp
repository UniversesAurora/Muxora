#include "ai_targets.hpp"

#include <window_system/window_manager.hpp>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

constexpr qsizetype shortLength = 8;

bool begins(const QUuid& id, const QString& text)
{
    return id.toString(QUuid::WithoutBraces).startsWith(text, Qt::CaseInsensitive);
}

AiError severalHave(const QString& id)
{
    return {u"Several things have an id that begins with \"%1\". Give more of it."_s.arg(id)};
}

CommandContext contextOf(const WindowManager& windows, GroupId group, TabId tab = {}, PaneId pane = {})
{
    const LayoutModel& model = windows.model();
    CommandContext context;
    context.group = group;
    context.window = model.group(group)->windowId;
    context.tab = tab.isNull() ? model.group(group)->activeTab : tab;
    if (const auto* record = model.tab(context.tab))
        context.pane = pane.isNull() ? record->activePane : pane;
    return context;
}

} // namespace

QString shortId(const QUuid& id)
{
    return id.toString(QUuid::WithoutBraces).first(shortLength);
}

QString fullId(const QString& id, const WindowManager& windows)
{
    if (id.size() < shortLength)
        return id;
    const LayoutModel& model = windows.model();
    QList<QUuid> open = model.windows().keys() + model.groups().keys() + model.tabs().keys();
    for (const TabId& tab : model.tabs().keys())
        open << model.panes(tab);
    for (const GroupRecord& group : model.groups()) {
        for (const TabFolderRecord& folder : group.folders)
            open << folder.id;
    }
    open.removeIf([&](const QUuid& one) { return !begins(one, id); });
    if (open.size() > 1)
        throw severalHave(id);
    return open.isEmpty() ? id : open.first().toString();
}

CommandContext targetOf(const AiCall& call, const WindowManager& windows)
{
    const LayoutModel& model = windows.model();
    const QString wanted = call.arguments["target"_L1].toString();
    if (wanted.isEmpty()) {
        const PaneId pane = model.tabForPane(call.terminal).isNull() ? call.shown : call.terminal;
        if (pane.isNull())
            return windows.context();
        const TabId tab = model.tabForPane(pane);
        if (tab.isNull())
            throw AiError{u"What the user was looking at has been closed. Give a target: state_read lists what is open."_s};
        return contextOf(windows, model.groupForTab(tab), tab, pane);
    }
    QList<CommandContext> found;
    const auto isWanted = [&](const QUuid& id) { return begins(id, wanted); };
    for (const WindowId& window : model.windows().keys()) {
        if (isWanted(window))
            found << windows.context(window);
    }
    for (const GroupId& group : model.groups().keys()) {
        if (isWanted(group))
            found << contextOf(windows, group);
    }
    for (const TabId& tab : model.tabs().keys()) {
        if (isWanted(tab))
            found << contextOf(windows, model.groupForTab(tab), tab);
        for (const PaneId& pane : model.panes(tab)) {
            if (isWanted(pane))
                found << contextOf(windows, model.groupForTab(tab), tab, pane);
        }
    }
    if (found.isEmpty())
        throw AiError{u"Nothing has the id \"%1\" now; it may have been closed. state_read lists what is open."_s.arg(wanted)};
    if (found.size() > 1)
        throw severalHave(wanted);
    return found.first();
}

QString openDialogText(const QString& title)
{
    return u"\"%1\" waits for an answer on the screen. If another question is open there, that one comes first."_s.arg(title);
}

QString loginDialogText(const QString& title)
{
    return openDialogText(title) + u" ui_read and ui_act can answer it."_s;
}

} // namespace muxora
