// SPDX-License-Identifier: MIT
#include "window_manager_p.hpp"
#include <QScopeGuard>

namespace window_system {
// The presentation moves each source tab's bars to its pane.
bool WindowManager::prepareHierarchyBars(const QVector<QPair<TabId, PaneId>> &tabs) {
    const QPointer<WindowManager> self(this);
    emit hierarchyBarsRequested(tabs);
    return bool(self);
}

void WindowManager::takeOver(TabId tab, const QString &name) {
    usePerPaneBars(tab);
    for (const auto pane : d->model.panes(tab))
        d->descriptors[pane].name = name;
}

void WindowManager::usePerPaneBars(TabId tab) {
    for (const auto pane : d->model.panes(tab)) {
        auto &options = d->descriptors[pane];
        options.topBarSharing = PaneBarSharing::PerPane;
        options.bottomBarSharing = PaneBarSharing::PerPane;
    }
}

TabId WindowManager::convertGroupToTab(GroupId group, Placement placement) {
    const QPointer<WindowManager> self(this);
    d->drag->releaseForMutation();
    if (!self)
        return {};
    auto candidate = d->model;
    const auto result = candidate.convertGroupToTab(group, placement);
    if (result.isNull())
        return {};
    QVector<QPair<TabId, PaneId>> sources;
    for (const auto tab : d->model.group(group)->tabs)
        sources.append({tab, d->model.tab(tab)->activePane});
    // Publish one complete model before any view ownership callback can run.
    d->model = std::move(candidate);
    usePerPaneBars(result);
    if (!prepareHierarchyBars(sources) || !self)
        return {};
    refresh();
    return self && d->model.tab(result) ? result : TabId{};
}

bool WindowManager::moveTabIntoTab(TabId source, TabId target, PaneId targetPane, Placement placement) {
    const QPointer<WindowManager> self(this);
    d->drag->releaseForMutation();
    if (!self)
        return false;
    auto candidate = d->model;
    if (!candidate.moveTabIntoTab(source, target, targetPane, placement))
        return false;
    const auto active = d->model.tab(source)->activePane;
    const auto name = tabOptions(target).name;
    d->model = std::move(candidate);
    takeOver(target, name);
    if (!prepareHierarchyBars({{source, active}}) || !self)
        return false;
    refresh();
    return self && d->model.tab(target);
}

bool WindowManager::moveGroupIntoTab(GroupId source, TabId target, PaneId targetPane, Placement placement) {
    const QPointer<WindowManager> self(this);
    d->drag->releaseForMutation();
    if (!self)
        return false;
    auto candidate = d->model;
    if (!candidate.moveGroupIntoTab(source, target, targetPane, placement))
        return false;
    QVector<QPair<TabId, PaneId>> sources;
    for (const auto tab : d->model.group(source)->tabs)
        sources.append({tab, d->model.tab(tab)->activePane});
    const auto name = tabOptions(target).name;
    d->model = std::move(candidate);
    takeOver(target, name);
    if (!prepareHierarchyBars(sources) || !self)
        return false;
    refresh();
    return self && d->model.tab(target);
}

GroupId WindowManager::convertTabToGroup(TabId tab, Placement placement) {
    const QPointer<WindowManager> self(this);
    d->drag->releaseForMutation();
    if (!self)
        return {};
    auto candidate = d->model;
    const auto result = candidate.convertTabToGroup(tab, placement);
    if (result.isNull())
        return {};
    const auto tabs = candidate.group(result)->tabs;
    for (int index = 0; index < tabs.size(); ++index)
        if (tabs[index] != tab) {
            const auto pane = candidate.tab(tabs[index])->activePane;
            auto &options = d->descriptors[pane];
            const auto title = candidate.tab(tab)->title;
            if (options.shownTitle().isEmpty() || options.shownTitle() == title)
                (options.name.isEmpty() ? options.title : options.name) = title + QStringLiteral(" · %1").arg(index + 1);
        }
    d->model = std::move(candidate);
    for (const auto id : tabs)
        usePerPaneBars(id);
    refresh();
    return self && d->model.group(result) ? result : GroupId{};
}

TabId WindowManager::extractPaneToTab(TabId tab, PaneId pane) {
    const QPointer<WindowManager> self(this);
    d->drag->releaseForMutation();
    if (!self)
        return {};
    if (!d->model.panes(tab).contains(pane))
        return {};
    if (d->model.panes(tab).size() == 1)
        return tab;
    auto candidate = d->model;
    const auto result = candidate.extractPane(tab, pane, candidate.groupForTab(tab));
    if (result.isNull())
        return {};
    d->model = std::move(candidate);
    usePerPaneBars(result);
    refresh();
    return self && d->model.tab(result) ? result : TabId{};
}
} // namespace window_system
