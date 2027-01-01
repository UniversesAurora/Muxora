#include "ai_window_tools.hpp"

#include "ai_targets.hpp"
#include "control/terminal_info.hpp"
#include "terminal/terminal_pane.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <algorithm>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

constexpr qsizetype mostCommands = 50;

QString placeOf(const GroupRecord& group)
{
    if (group.location == GroupLocation::Central)
        return u"center"_s;
    const QString edge = group.edge == Edge::Left ? u"left"_s : group.edge == Edge::Right ? u"right"_s
        : group.edge == Edge::Top                 ? u"top"_s
                                                  : u"bottom"_s;
    return group.location == GroupLocation::AutoHide ? edge + u" edge, hidden until used"_s : edge + u" edge"_s;
}

QJsonObject describe(PaneId id, const WindowManager& windows, const QuickWorkspace& workspace)
{
    const TabOptions options = windows.paneOptions(id);
    QJsonObject pane{{u"id"_s, shortId(id)}, {u"title"_s, options.title}, {u"content"_s, options.contentType}};
    if (const auto* terminal = qobject_cast<const TerminalPane*>(workspace.content(id))) {
        const TerminalInfo info = terminalInfo(*terminal, options);
        pane.insert("type"_L1, info.type);
        pane.insert("status"_L1, info.status);
        pane.insert("columns"_L1, info.columns);
        pane.insert("rows"_L1, info.rows);
        if (!info.directory.isEmpty())
            pane.insert("directory"_L1, info.directory);
    }
    return pane;
}

QJsonObject readState(const WindowManager& windows, const QuickWorkspace& workspace)
{
    const LayoutModel& model = windows.model();
    // Only said where it is so, as most are not.
    const auto mark = [](QJsonObject& object, bool active) {
        if (active)
            object.insert("active"_L1, true);
    };
    QJsonArray windowList;
    for (const WindowId& windowId : model.windowOrder()) {
        const WindowRecord& window = *model.window(windowId);
        QJsonArray groups;
        for (const GroupId& groupId : model.centralGroups(windowId) + window.edgeGroups) {
            const GroupRecord& group = *model.group(groupId);
            QJsonArray tabs;
            for (const TabId& tabId : group.tabs) {
                const TabRecord& record = *model.tab(tabId);
                QJsonArray panes;
                for (const PaneId& paneId : model.panes(tabId)) {
                    QJsonObject pane = describe(paneId, windows, workspace);
                    mark(pane, paneId == record.activePane);
                    panes.append(pane);
                }
                QJsonObject tab{{u"id"_s, shortId(tabId)}, {u"title"_s, record.title}, {u"panes"_s, panes}};
                mark(tab, tabId == group.activeTab);
                const auto folder = std::ranges::find(group.folders, record.folder, &TabFolderRecord::id);
                if (folder != group.folders.end())
                    tab.insert("folder"_L1, folder->name);
                tabs.append(tab);
            }
            QJsonObject shown{{u"id"_s, shortId(groupId)}, {u"place"_s, placeOf(group)}, {u"tabs"_s, tabs}};
            if (!group.name.isEmpty())
                shown.insert("name"_L1, group.name);
            mark(shown, groupId == window.activeGroup);
            groups.append(shown);
        }
        QJsonObject shown{{u"id"_s, shortId(windowId)}, {u"title"_s, windows.windowCaption(windowId)}, {u"groups"_s, groups}};
        mark(shown, windowId == windows.context().window);
        windowList.append(shown);
    }
    return {{u"windows"_s, windowList}};
}

QJsonObject listCommands(const AiCall& call, WindowManager& windows)
{
    const QVector<Command> commands = windows.commands().commands();
    const QStringList words = call.arguments["query"_L1].toString().split(u' ', Qt::SkipEmptyParts);
    if (words.isEmpty()) {
        QMap<QString, int> categories;
        for (const Command& command : commands)
            ++categories[command.category];
        QJsonObject counts;
        for (const auto& [category, count] : categories.asKeyValueRange())
            counts.insert(category, count);
        return {{u"categories"_s, counts}};
    }
    const CommandContext target = targetOf(call, windows);
    QJsonArray found;
    qsizetype more = 0;
    for (const Command& command : commands) {
        const QString text = command.id + u' ' + command.title + u' ' + command.category;
        if (!std::ranges::all_of(words, [&](const QString& word) { return text.contains(word, Qt::CaseInsensitive); }))
            continue;
        if (found.size() == mostCommands) {
            ++more;
            continue;
        }
        QJsonObject shown{{u"id"_s, command.id}, {u"title"_s, command.title}, {u"category"_s, command.category},
                          {u"available"_s, !command.enabled || command.enabled(target)}};
        if (!command.shortcut.isEmpty())
            shown.insert("keys"_L1, command.shortcut.toString(QKeySequence::PortableText));
        found.append(shown);
    }
    QJsonObject result{{u"commands"_s, found}};
    if (more > 0)
        result.insert("more"_L1, u"%1 others match. Use more words."_s.arg(more));
    return result;
}

QJsonObject runCommand(const AiCall& call, WindowManager& windows)
{
    const QString id = call.arguments["command"_L1].toString();
    const Command* command = windows.commands().find(id);
    if (!command)
        throw AiError{u"There is no command \"%1\". command_list finds them."_s.arg(id)};
    CommandContext target = targetOf(call, windows);
    target.args = call.arguments["arguments"_L1].toObject().toVariantMap();
    if (command->enabled && !command->enabled(target))
        throw AiError{u"\"%1\" is not available for this target now, or not with these arguments."_s.arg(id)};
    if (!windows.executeInContext(id, target))
        throw AiError{u"\"%1\" did nothing with this target and these arguments."_s.arg(id)};
    const CommandContext now = windows.context();
    QJsonObject active;
    if (!now.window.isNull())
        active.insert("window"_L1, shortId(now.window));
    if (!now.tab.isNull())
        active.insert("tab"_L1, shortId(now.tab));
    if (!now.pane.isNull())
        active.insert("pane"_L1, shortId(now.pane));
    return {{u"ran"_s, id}, {u"active"_s, active}};
}

} // namespace

void addWindowTools(AiAccess& access, WindowManager& windows, const QuickWorkspace& workspace)
{
    access.addTool(u"state_read"_s, [&windows, &workspace](const AiCall& call, AiAnswer& answer) {
        QJsonObject state = readState(windows, workspace);
        if (!windows.model().tabForPane(call.terminal).isNull())
            state.insert("here"_L1, shortId(call.terminal));
        answer.give(state);
    });
    access.addTool(u"command_list"_s, [&windows](const AiCall& call, AiAnswer& answer) { answer.give(listCommands(call, windows)); });
    access.addTool(u"command_run"_s, [&windows](const AiCall& call, AiAnswer& answer) { answer.give(runCommand(call, windows)); });
}

} // namespace muxora
