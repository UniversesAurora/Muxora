#include "layout_model_p.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <utility>

namespace window_system {

OperationResult LayoutModel::moveGroupToEdge(GroupId groupId, Edge edge, bool pinned)
{
    return transact([&](LayoutModel& model) {
        if (!model.group(groupId)) return failure(QCoreApplication::translate("WindowSystem", "The group does not exist."));
        const auto windowId = model.groups_[groupId].windowId;
        model.unlinkGroupUnchecked(groupId);
        auto& record = model.groups_[groupId];
        record.edge = edge;
        record.edgeExtent = edge == Edge::Top || edge == Edge::Bottom ? 170 : 250;
        record.location = pinned ? GroupLocation::Pinned : GroupLocation::AutoHide;
        // An explicit drop always makes a partition of its own.
        model.windows_[windowId].edgeGroups.append(groupId);
        if (pinned) model.placePinnedGroupOutermostUnchecked(groupId);
        for (const auto tab : record.tabs) model.tabs_[tab].pinnedPosition.reset();
        model.windows_[windowId].activeGroup = groupId;
        return success();
    });
}
OperationResult LayoutModel::moveTabToEdge(TabId tabId, Edge edge, bool pinned)
{
    return transact([&](LayoutModel& model) {
        auto source = model.groupForTab(tabId);
        if (source.isNull()) return failure(QCoreApplication::translate("WindowSystem", "The tab does not exist."));
        if (model.groups_[source].tabs.size() > 1) {
            const auto window = model.groups_[source].windowId;
            const auto isolated = model.createGroupUnchecked(window);
            const auto moved = model.moveTabUnchecked(tabId, isolated, Placement::Center, -1);
            if (!moved) return moved;
            source = isolated;
        }
        return model.moveGroupToEdge(source, edge, pinned);
    });
}
QVector<TabId> LayoutModel::autoHiddenTabs(WindowId windowId, Edge edge) const
{
    QVector<TabId> result;
    if (const auto* record = window(windowId)) for (const auto groupId : record->edgeGroups) {
        const auto* candidate = group(groupId);
        if (candidate && candidate->edge == edge && candidate->location == GroupLocation::AutoHide)
            result += candidate->tabs;
    }
    return result;
}
OperationResult LayoutModel::moveTabToEdgeBarUnchecked(TabId tabId, WindowId targetWindow, Edge edge, int insertionIndex)
{
    const auto sourceId = groupForTab(tabId);
    if (sourceId.isNull() || !window(targetWindow)) return failure(QCoreApplication::translate("WindowSystem", "The source tab or target window does not exist."));
    if (edge < Edge::Left || edge > Edge::Bottom || insertionIndex < -1)
        return failure(QCoreApplication::translate("WindowSystem", "The edge or insertion index is invalid."));
    auto visibleTabs = autoHiddenTabs(targetWindow, edge);
    visibleTabs.removeAll(tabId);
    const int index = insertionIndex < 0 ? int(visibleTabs.size())
        : std::clamp(insertionIndex, 0, int(visibleTabs.size()));
    GroupId destination;
    int groupIndex = 0;
    if (!visibleTabs.isEmpty()) {
        const auto adjacent = visibleTabs[index < visibleTabs.size() ? index : visibleTabs.size() - 1];
        destination = groupForTab(adjacent);
        groupIndex = groups_[destination].tabs.indexOf(adjacent) + (index == visibleTabs.size() ? 1 : 0);
        if (sourceId == destination && groups_[sourceId].tabs.indexOf(tabId) < groupIndex) --groupIndex;
    } else if (groups_[sourceId].windowId == targetWindow && groups_[sourceId].edge == edge
               && groups_[sourceId].location == GroupLocation::AutoHide) {
        destination = sourceId;
    } else {
        destination = QUuid::createUuid();
        GroupRecord record;
        record.id = destination; record.windowId = targetWindow; record.edge = edge;
        record.location = GroupLocation::AutoHide;
        record.edgeExtent = edge == Edge::Top || edge == Edge::Bottom ? 170 : 250;
        groups_.insert(destination, std::move(record));
        windows_[targetWindow].edgeGroups.append(destination);
    }
    // Reordering keeps a dormant pinned partition; moving to another side or
    // window establishes a new placement instead of retaining a stale origin.
    auto& saved = tabs_[tabId].pinnedPosition;
    if (saved && (saved->window != targetWindow || saved->edge != edge)) saved.reset();
    return moveTabUnchecked(tabId, destination, Placement::Center, groupIndex);
}
OperationResult LayoutModel::moveTabToEdgeBar(TabId tabId, WindowId targetWindow, Edge edge, int insertionIndex)
{
    return transact([&](LayoutModel& model) {
        auto result = model.moveTabToEdgeBarUnchecked(tabId, targetWindow, edge, insertionIndex);
        if (result) model.eraseEmptyFloatingWindows();
        return result;
    });
}
OperationResult LayoutModel::moveAllTabsToEdgeBar(WindowId sourceWindow, WindowId targetWindow, Edge edge, int insertionIndex)
{
    return transact([&](LayoutModel& model) {
        if (!model.window(sourceWindow) || !model.window(targetWindow) || sourceWindow == targetWindow)
            return failure(QCoreApplication::translate("WindowSystem", "Whole-window movement requires two existing, different windows."));
        const auto payload = model.orderedTabs(sourceWindow);
        if (payload.isEmpty()) return failure(QCoreApplication::translate("WindowSystem", "The source window has no tabs."));
        if (insertionIndex < -1) return failure(QCoreApplication::translate("WindowSystem", "The insertion index is invalid."));
        const int count = int(model.autoHiddenTabs(targetWindow, edge).size());
        int index = insertionIndex < 0 ? count : std::clamp(insertionIndex, 0, count);
        for (const auto tab : payload) {
            const auto result = model.moveTabToEdgeBarUnchecked(tab, targetWindow, edge, index++);
            if (!result) return result;
        }
        model.eraseEmptyFloatingWindows();
        return success();
    });
}
OperationResult LayoutModel::setGroupPinned(GroupId groupId, bool pinned)
{
    return transact([&](LayoutModel& model) {
        const auto* record = model.group(groupId);
        if (!record || record->location == GroupLocation::Central)
            return failure(QCoreApplication::translate("WindowSystem", "Only an edge group can change its pinned state."));
        if ((record->location == GroupLocation::Pinned) == pinned) return success();
        if (!pinned) model.rememberPinnedPositionsUnchecked(record->windowId, record->edge);
        if (!pinned) {
            model.groups_[groupId].location = GroupLocation::AutoHide;
            return success();
        }
        const auto& saved = model.tabs_[record->activeTab].pinnedPosition;
        if (!saved || saved->group != groupId || saved->window != record->windowId || saved->edge != record->edge) {
            model.pinGroupUnchecked(groupId);
            return success();
        }
        model.groups_[groupId].location = GroupLocation::Pinned;
        auto& order = model.windows_[record->windowId].edgeGroups;
        order.removeAll(groupId);
        order.insert(std::clamp(saved->groupIndex, 0, int(order.size())), groupId);
        model.restorePinnedLayoutUnchecked(record->windowId, record->edge, groupId);
        return success();
    });
}
GroupId LayoutModel::innermostPinnedGroup(WindowId windowId, Edge edge) const
{
    GroupId result;
    for (const auto id : window(windowId)->edgeGroups)
        if (const auto* other = group(id); other->edge == edge && other->location == GroupLocation::Pinned) result = id;
    return result;
}
void LayoutModel::pinGroupUnchecked(GroupId groupId)
{
    auto& source = groups_[groupId];
    if (const auto target = innermostPinnedGroup(source.windowId, source.edge); !target.isNull()) joinGroupsUnchecked(groupId, target, -1);
    else source.location = GroupLocation::Pinned;
}
void LayoutModel::placePinnedGroupOutermostUnchecked(GroupId groupId)
{
    const auto& group = groups_[groupId];
    auto& order = windows_[group.windowId].edgeGroups;
    order.removeAll(groupId);
    int index = int(order.size());
    for (int i = 0; i < order.size(); ++i) {
        const auto& other = groups_[order[i]];
        if (other.edge == group.edge && other.location == GroupLocation::Pinned) { index = i; break; }
    }
    order.insert(index, groupId);
}
void LayoutModel::rememberPinnedPositionsUnchecked(WindowId windowId, Edge edge)
{
    rememberPinnedLayoutUnchecked(windowId, edge);
    const auto order = windows_[windowId].edgeGroups;
    const bool rebase = std::none_of(order.cbegin(), order.cend(), [&](GroupId id) {
        const auto& group = groups_[id];
        return group.edge == edge && group.location == GroupLocation::AutoHide
            && std::any_of(group.tabs.cbegin(), group.tabs.cend(), [&](TabId tab) {
                const auto& saved = tabs_[tab].pinnedPosition;
                return saved && saved->window == windowId && saved->edge == edge;
            });
    });
    // Capture the entire side before its first removal, retaining ranks even
    // when earlier partitions disappear. Shared by group and tab operations.
    for (int groupIndex = 0; groupIndex < order.size(); ++groupIndex) {
        const auto& group = groups_[order[groupIndex]];
        if (group.edge != edge || group.location != GroupLocation::Pinned) continue;
        for (int i = 0; i < group.tabs.size(); ++i) {
            auto& saved = tabs_[group.tabs[i]].pinnedPosition;
            if (rebase || !saved || saved->window != windowId || saved->group != group.id)
                saved = TabRecord::PinnedPosition{windowId, group.id, edge, groupIndex, i, group.edgeExtent};
            else saved->extent = group.edgeExtent;
        }
    }
}
OperationResult LayoutModel::setTabPinnedUnchecked(TabId tabId, bool pinned)
{
    const auto sourceId = groupForTab(tabId);
    const auto* source = group(sourceId);
    if (!source || source->location == GroupLocation::Central)
        return failure(QCoreApplication::translate("WindowSystem", "Only an edge tab can change its pinned state."));
    if ((source->location == GroupLocation::Pinned) == pinned) return success();
    const auto windowId = source->windowId;
    const auto edge = source->edge;
    const auto extent = source->edgeExtent;
    GroupId targetId;
    bool restoreSavedSlot = false;
    int insertion = -1;
    if (!pinned) {
        rememberPinnedPositionsUnchecked(windowId, edge);
        targetId = createGroupUnchecked(windowId);
        unlinkGroupUnchecked(targetId);
        auto& target = groups_[targetId];
        target.location = GroupLocation::AutoHide;
        target.edge = edge;
        target.edgeExtent = extent;
        windows_[windowId].edgeGroups.append(targetId);
    } else {
        const auto saved = tabs_[tabId].pinnedPosition;
        if (saved && saved->window == windowId && saved->edge == edge) {
            restoreSavedSlot = true;
            const auto* previous = group(saved->group);
            if (previous && previous->windowId == windowId && previous->edge == edge
                && previous->location == GroupLocation::Pinned) targetId = saved->group;
            else if (!previous || (previous->id == sourceId && previous->tabs.size() == 1)) {
                if (previous) {
                    groups_[sourceId].location = GroupLocation::Pinned;
                    auto& order = windows_[windowId].edgeGroups;
                    order.removeAll(sourceId);
                    order.insert(std::clamp(saved->groupIndex, 0, int(order.size())), sourceId);
                    restorePinnedLayoutUnchecked(windowId, edge, sourceId);
                    return success();
                }
                targetId = saved->group;
                GroupRecord target;
                target.id = targetId; target.windowId = windowId;
                target.location = GroupLocation::Pinned; target.edge = edge;
                target.edgeExtent = saved->extent;
                groups_.insert(targetId, target);
                auto& order = windows_[windowId].edgeGroups;
                order.insert(std::clamp(saved->groupIndex, 0, int(order.size())), targetId);
            }
            if (!targetId.isNull()) {
                insertion = 0;
                for (const auto member : groups_[targetId].tabs) {
                    const auto& rank = tabs_[member].pinnedPosition;
                    if (!rank || rank->group != saved->group || rank->tabIndex < saved->tabIndex) ++insertion;
                }
            }
        }
        // A tab that was never pinned here goes to those that are.
        if (targetId.isNull()) targetId = innermostPinnedGroup(windowId, edge);
        if (targetId.isNull()) {
            if (source->tabs.size() == 1) {
                groups_[sourceId].location = GroupLocation::Pinned;
                return success();
            }
            targetId = createGroupUnchecked(windowId);
            unlinkGroupUnchecked(targetId);
            groups_[targetId].location = GroupLocation::Pinned;
            groups_[targetId].edge = edge;
            groups_[targetId].edgeExtent = extent;
            windows_[windowId].edgeGroups.append(targetId);
        }
    }
    const auto result = moveTabUnchecked(tabId, targetId, Placement::Center, insertion);
    if (result && pinned && restoreSavedSlot) restorePinnedLayoutUnchecked(windowId, edge, targetId);
    return result;
}
OperationResult LayoutModel::setTabPinned(TabId tabId, bool pinned)
{
    return transact([&](LayoutModel& model) { return model.setTabPinnedUnchecked(tabId, pinned); });
}
OperationResult LayoutModel::setEdgePinned(WindowId windowId, Edge edge, bool pinned)
{
    return transact([&](LayoutModel& model) {
        const auto* window = model.window(windowId);
        if (!window) return failure(QCoreApplication::translate("WindowSystem", "The window does not exist."));
        if (edge != Edge::Left && edge != Edge::Right && edge != Edge::Top && edge != Edge::Bottom)
            return failure(QCoreApplication::translate("WindowSystem", "The edge direction is invalid."));
        const auto active = model.group(window->activeGroup) ? model.group(window->activeGroup)->activeTab : TabId{};
        QVector<TabId> tabs;
        QVector<GroupId> untouched;
        for (const auto id : window->edgeGroups) {
            const auto& group = model.groups_[id];
            if (group.edge != edge || (group.location == GroupLocation::Pinned) == pinned) continue;
            const bool returns = std::any_of(group.tabs.cbegin(), group.tabs.cend(), [&](TabId tab) {
                const auto& saved = model.tabs_[tab].pinnedPosition;
                return saved && saved->window == windowId && saved->edge == edge;
            });
            if (pinned && !returns) untouched.append(id); else tabs += group.tabs;
        }
        // Those with a place of their own first: the others join them.
        for (const auto tab : tabs) {
            const auto result = model.setTabPinnedUnchecked(tab, pinned);
            if (!result) return result;
        }
        for (const auto id : untouched) model.pinGroupUnchecked(id);
        // Joining makes the tabs current one after the other.
        if (const auto group = model.groupForTab(active); !group.isNull()) {
            model.groups_[group].activeTab = active;
            model.windows_[windowId].activeGroup = group;
        }
        return success();
    });
}
OperationResult LayoutModel::setEdgeGroupExtent(GroupId groupId, int extent)
{
    return transact([&](LayoutModel& model) {
        const auto* group = model.group(groupId);
        if (!group || group->location == GroupLocation::Central || extent < 32 || extent > 32768)
            return failure(QCoreApplication::translate("WindowSystem", "Edge extents require an edge group and a size between 32 and 32768."));
        model.groups_[groupId].edgeExtent = extent;
        return success();
    });
}
PeekSizePolicy LayoutModel::peekSizePolicy(TabId tabId, Edge edge) const
{
    const auto* record = tab(tabId);
    if (!record) return {};
    const bool vertical = edge == Edge::Left || edge == Edge::Right;
    const auto& policy = vertical ? record->verticalPeekSize : record->horizontalPeekSize;
    return policy.value_or(PeekSizePolicy{});
}
OperationResult LayoutModel::setPeekSizePolicy(TabId tabId, Edge edge, PeekSizePolicy size)
{
    return transact([&](LayoutModel& model) {
        if (!model.tab(tabId)) return failure(QCoreApplication::translate("WindowSystem", "The tab does not exist."));
        if (edgeText(edge).isEmpty()) return failure(QCoreApplication::translate("WindowSystem", "The peek edge is invalid."));
        if (!validPeekPolicy(size)) return failure(QCoreApplication::translate("WindowSystem", "Directional peek dimensions are outside the supported range."));
        auto& record = model.tabs_[tabId];
        (edge == Edge::Left || edge == Edge::Right ? record.verticalPeekSize : record.horizontalPeekSize) = size;
        return success();
    });
}
OperationResult LayoutModel::moveGroupToCenter(GroupId groupId, GroupId targetGroup, Placement placement)
{
    return transact([&](LayoutModel& model) {
        if (!model.group(groupId)) return failure(QCoreApplication::translate("WindowSystem", "The source group does not exist."));
        const auto sourceWindow = model.groups_[groupId].windowId;
        auto target = targetGroup;
        if (target == groupId) return failure(QCoreApplication::translate("WindowSystem", "A group cannot be inserted into itself."));
        if (!target.isNull() && (!model.group(target) || model.groups_[target].location != GroupLocation::Central))
            return failure(QCoreApplication::translate("WindowSystem", "The target must be a central group."));
        if (target.isNull()) {
            auto central = model.centralGroups(sourceWindow);
            central.removeAll(groupId);
            if (!central.isEmpty()) target = central.first();
        }
        if (!target.isNull() && placement == Placement::Center) {
            // Merging two groups keeps the source group's folders.
            const auto copiedTabs = model.groups_[groupId].tabs;
            const auto records = model.groups_[groupId].folders;
            QHash<TabId, FolderId> folders;
            for (auto tabId : copiedTabs) folders.insert(tabId, model.folderOfTab(tabId));
            for (auto tabId : copiedTabs) {
                auto result = model.moveTabUnchecked(tabId, target, Placement::Center, -1);
                if (!result) return result;
            }
            model.carryFoldersUnchecked(folders, records, target);
            model.eraseEmptyFloatingWindows();
            return success();
        }
        model.unlinkGroupUnchecked(groupId);
        const auto targetWindow = target.isNull() ? sourceWindow : model.groups_[target].windowId;
        auto& record = model.groups_[groupId];
        record.windowId = targetWindow;
        record.location = GroupLocation::Central;
        auto& tree = model.windows_[targetWindow].central;
        if (target.isNull()) tree = leaf(groupId);
        else tree = replace(tree, target, split(findLeaf(tree, target), leaf(groupId), placement));
        model.windows_[targetWindow].activeGroup = groupId;
        model.eraseEmptyFloatingWindows();
        return success();
    });
}
OperationResult LayoutModel::moveAllTabsToEdge(WindowId sourceWindow, WindowId targetWindow, Edge edge, bool pinned)
{
    return transact([&](LayoutModel& model) {
        if (!model.window(sourceWindow) || !model.window(targetWindow) || sourceWindow == targetWindow)
            return failure(QCoreApplication::translate("WindowSystem", "Whole-window edge movement needs two existing, different windows."));
        if (model.orderedTabs(sourceWindow).isEmpty()) return failure(QCoreApplication::translate("WindowSystem", "The source window has no tabs."));
        // Create an isolated destination directly. No temporary window, family,
        // central target or transient merge with unrelated tabs is needed.
        const auto destination = model.createGroupUnchecked(targetWindow);
        const auto moved = model.moveAllTabsUnchecked(sourceWindow, destination, Placement::Center);
        if (!moved) return moved;
        return model.moveGroupToEdge(destination, edge, pinned);
    });
}

} // namespace window_system
