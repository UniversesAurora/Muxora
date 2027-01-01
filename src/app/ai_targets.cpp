#include "ai_targets.hpp"

#include <window_system/window_manager.hpp>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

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
    return id.toString(QUuid::WithoutBraces).first(8);
}

CommandContext targetOf(const AiCall& call, const WindowManager& windows)
{
    const LayoutModel& model = windows.model();
    const QString wanted = call.arguments["target"_L1].toString();
    if (wanted.isEmpty()) {
        const TabId tab = model.tabForPane(call.terminal);
        return tab.isNull() ? windows.context() : contextOf(windows, model.groupForTab(tab), tab, call.terminal);
    }
    QList<CommandContext> found;
    const auto isWanted = [&](const QUuid& id) { return id.toString(QUuid::WithoutBraces).startsWith(wanted, Qt::CaseInsensitive); };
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
        throw AiError{u"Several things have an id that begins with \"%1\". Give more of it."_s.arg(wanted)};
    return found.first();
}

} // namespace muxora
