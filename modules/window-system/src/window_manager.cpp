#include "settings/setting_description.hpp"
#include "settings/shortcut_priority_settings.hpp"
#include "style/tab_appearance_p.hpp"
#include <QCoreApplication>
#include "window_manager_p.hpp"
#include "view_state_p.hpp"
#include <window_system/window_manager.hpp>
#include <window_system/interface_appearance.hpp>
#include "commands/command_dialogs.hpp"
#include <QEvent>
#include <QGuiApplication>
#include <QJsonArray>
#include <QKeyEvent>
#include <QPointer>
#include <QScopeGuard>
#include <QSet>
#include <QTimer>
#include <QWindow>
#include <algorithm>
#include <array>
#include <limits>

namespace window_system {
QVector<WindowManager::Private::BindingCandidate> WindowManager::Private::shortcutCandidates(QKeyCombination first)
{
    if (bindingIndexRevision != bindingsRevision) {
        bindingIndex.clear();
        for (const auto& command : commands.commands())
            for (const auto& binding : command.bindings) {
                std::optional<WhenExpression> when;
                if (!binding.when.isEmpty()) when = std::get<WhenExpression>(WhenExpression::parse(binding.when));
                bindingIndex[binding.sequence[0].toCombined()].append(
                    {command.id, binding.sequence, binding.args, command.enabled, std::move(when), binding.source});
            }
        for (auto& candidates : bindingIndex)
            std::stable_sort(candidates.begin(), candidates.end(), [](const BindingCandidate& left, const BindingCandidate& right) {
                return std::pair(left.source, left.when.has_value()) > std::pair(right.source, right.when.has_value());
            });
        bindingIndexRevision = bindingsRevision;
    }
    return bindingIndex.value(first.toCombined());
}
QList<QKeyCombination> WindowManager::Private::strokesWithPriority() const
{
    // Only those that can come next: alone, a later stroke of a sequence means nothing here.
    const int next = pendingKeys.count();
    QList<QKeyCombination> result;
    for (const auto& command : commands.commands())
        for (const auto& binding : command.bindings) {
            const auto& sequence = binding.sequence;
            if (sequence.count() <= next || (next > 0 && pendingKeys.matches(sequence) != QKeySequence::PartialMatch)) continue;
            if (globalHotkeys->has(sequence[next])) continue;
            if (hasPriority(settings, sequence, next) && !result.contains(sequence[next])) result.append(sequence[next]);
        }
    return result;
}
void WindowManager::refreshGlobalHotkeys()
{
    QList<QKeyCombination> strokes;
    for (const auto& command : d->commands.commands())
        if (command.global)
            for (const auto& binding : command.bindings)
                if (binding.sequence.count() == 1 && !strokes.contains(binding.sequence[0])) strokes.append(binding.sequence[0]);
    if (strokes == d->globalStrokes) return;
    d->globalStrokes = strokes;
    const auto refused = d->globalHotkeys->set(strokes);
    d->shortcutPriority.refresh();
    for (const auto stroke : refused)
        emit commandFailed(QCoreApplication::translate("WindowSystem", "%1 works only in this program: another program has it already.")
            .arg(QKeySequence(stroke).toString(QKeySequence::NativeText)));
}
void WindowManager::pressGlobalHotkey(QKeyCombination combination)
{
    // The window in front gets no key press for it.
    if (auto* focus = QGuiApplication::focusObject(); focus && focus->property("windowSystemKeyCapture").toBool()) {
        QKeyEvent press(QEvent::KeyPress, combination.key(), combination.keyboardModifiers());
        QCoreApplication::sendEvent(focus, &press);
        return;
    }
    for (const auto& candidate : d->shortcutCandidates(combination)) {
        if (candidate.sequence.count() != 1 || !d->commands.find(candidate.command)->global) continue;
        auto target = context();
        target.args = candidate.args;
        executeInContext(candidate.command, target);
        return;
    }
}
WindowManager::WindowManager(QObject* parent) : QObject(parent), d(std::make_unique<Private>())
{
    Q_ASSERT(qApp);
    d->globalHotkeys.emplace([this](QKeyCombination combination) { pressGlobalHotkey(combination); });
    declareWindowBehavior(d->settings);
    declareTabAppearance(d->settings);
    declareShortcutPriority(d->settings);
    setContentSymbol(QStringLiteral("window_system.settings"), QStringLiteral("settings"));
    setContentSymbol(QStringLiteral("window_system.shortcuts"), QStringLiteral("keyboard"));
    connect(&d->settings, &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        bool behavior = false, appearance = false;
        for (const auto& id : ids) {
            behavior |= id.startsWith("window.");
            appearance |= id.startsWith("tabs.");
            if (isShortcutPrioritySetting(id)) d->shortcutPriority.refresh();
            if (isSkipContentSetting(id)) d->refreshCommandsToSkipContent();
        }
        if (!behavior && !appearance) return;
        const auto before = d->behavior;
        if (appearance) readTabAppearance(d->settings, d->appearance);
        if (ids.contains("tabs.colors")) d->appearance.colors = tabColorsFromJson(d->settings.value("tabs.colors").toArray());
        if (behavior) {
            readWindowBehavior(d->settings, d->behavior);
            d->inputMethods.setScope(d->behavior.inputMethodScope);
            d->inputMethods.synchronize(d->model);
        }
        const QPointer<WindowManager> self(this);
        if (before.hideSingleTabWorkbench != d->behavior.hideSingleTabWorkbench
            || before.hideSingleTabFloating != d->behavior.hideSingleTabFloating) applyWindowViewStates();
        if (self && !d->refreshing && !d->destroying) emit layoutChanged();
    });
    // Later: the active window changes along with it.
    connect(this, &WindowManager::layoutChanged, this, &WindowManager::seePaneActivity, Qt::QueuedConnection);
    connect(qGuiApp, &QGuiApplication::focusWindowChanged, this, &WindowManager::seePaneActivity, Qt::QueuedConnection);
    d->keyTimer = new QTimer(this); d->keyTimer->setSingleShot(true);
    d->keyTimer->setObjectName(QStringLiteral("CommandChordTimer"));
    QObject::connect(d->keyTimer, &QTimer::timeout, this, &WindowManager::cancelPendingShortcut);
    const QPointer<WindowManager> owner(this);
    d->commands.setExecutionValidator([owner](const CommandContext& target) {
        return owner && owner->validCommandContext(target);
    });
    d->commands.setCompositeContextResolver([owner](const CommandContext& original) -> std::optional<CommandContext> {
        if (!owner || original.window.isNull() || !owner->d->model.window(original.window)) return {};
        return owner->context(original.window);
    });
    d->commands.setBindingsChangedHandler([owner] {
        if (!owner) return;
        ++owner->d->bindingsRevision;
        owner->d->shortcutPriority.refresh();
        owner->cancelPendingShortcut();
        emit owner->commandsChanged();
    });
    d->commands.setCatalogChangedHandler([owner] {
        if (!owner) return;
        ++owner->d->bindingsRevision;
        owner->d->shortcutPriority.refresh();
        owner->cancelPendingShortcut();
        if (owner->d->catalogRefreshPending) return;
        owner->d->catalogRefreshPending = true;
        QTimer::singleShot(0, owner, [owner] {
            if (!owner) return;
            owner->d->catalogRefreshPending = false;
            emit owner->commandsChanged();
        });
    });
    qApp->installEventFilter(this); registerWindowCommands();
    // Later: many change at once, and what goes wrong needs a window to be told in.
    connect(this, &WindowManager::commandsChanged, this, &WindowManager::refreshGlobalHotkeys, Qt::QueuedConnection);
    d->theme = scaledInterfaceTheme(d->authoredTheme);
    if (auto* appearance = InterfaceAppearanceController::applicationInstance())
        connect(appearance, &InterfaceAppearanceController::appearanceChanged, this, [this] { setTheme(d->authoredTheme); });
}
WindowManager::~WindowManager()
{
    d->destroying = true; qApp->removeEventFilter(this); d->drag->releaseForMutation();
}
WindowId WindowManager::createWindow(WindowKind kind, const WindowOptions& options, WindowId owner)
{
    QSet<QString> hidden;
    for (const auto& item : options.hiddenStatusItems) {
        if (!statusItemIds().contains(item) || hidden.contains(item)) return {};
        hidden.insert(item);
    }
    if (kind == WindowKind::Floating && owner.isNull() && !options.independent) {
        const auto ctx = context(); const auto* record = d->model.window(ctx.window);
        if (record) owner = d->model.familyRoot(record->familyId);
        if (owner.isNull()) return {};
    }
    const auto id = d->model.createWindow(kind, owner);
    if (id.isNull()) return {};
    auto resolved = options;
    if (options.inheritVisibilityProfile) {
        const auto bars = d->visibilityProfiles.value(kind);
        resolved.toolbarsVisible &= bars.toolbars; resolved.statusBarVisible &= bars.statusBar;
        resolved.tabBarsVisible &= bars.tabBars; resolved.sideBarsVisible &= bars.sideBars;
    }
    d->options.insert(id, resolved); d->visibilityKinds.insert(id, kind);
    d->windowVisibility[id].insert(kind, preferredBarVisibility(id));
    refresh(); return id;
}
TabId WindowManager::addTab(WindowId window, const TabOptions& options, GroupId group, int insertionIndex)
{
    const auto id = addTabRecord(window, options, group, insertionIndex);
    if (id.isNull()) return {};
    const QPointer<WindowManager> self(this);
    refresh();
    if (self && d->model.tab(id)) activateTab(id);
    return id;
}
TabOptions WindowManager::paneOptions(PaneId pane) const
{
    return d->restoring && d->restoring->contains(pane) ? d->restoring->value(pane) : d->descriptors.value(pane);
}
bool WindowManager::setPaneState(PaneId pane, const QVariantMap& state)
{
    const auto found = d->descriptors.find(pane);
    if (found == d->descriptors.end()) return false;
    if (found->state == state) return true;
    found->state = state;
    emit paneStateChanged(pane);
    return true;
}
void WindowManager::setPaneActivity(PaneId pane, const PaneActivity& activity)
{
    if (!d->descriptors.contains(pane) || paneActivity(pane) == activity) return;
    if (activity == PaneActivity{}) d->activities.remove(pane);
    else d->activities.insert(pane, activity);
    const QPointer<WindowManager> self(this);
    emit paneActivityChanged(pane);
    if (self) seePaneActivity();
}
PaneActivity WindowManager::paneActivity(PaneId pane) const { return d->activities.value(pane); }
void WindowManager::seePaneActivity()
{
    const auto pane = context().pane;
    auto activity = paneActivity(pane);
    if (!QGuiApplication::focusWindow() || !activity.needsUser()) return;
    if (activity.state == PaneActivity::State::Done || activity.state == PaneActivity::State::Error) {
        activity.state = PaneActivity::State::Idle;
        activity.message.clear();
    }
    activity.unread = 0;
    activity.notice.clear();
    const QPointer<WindowManager> self(this);
    setPaneActivity(pane, activity);
    if (self) emit paneActivitySeen(pane);
}
QVector<PaneId> WindowManager::panesNeedingUser() const
{
    QVector<PaneId> panes, result;
    if (std::ranges::none_of(d->activities, &PaneActivity::needsUser)) return result;
    for (const auto window : d->model.windowOrder())
        for (const auto tab : d->model.orderedTabs(window)) panes += d->model.panes(tab);
    const auto current = panes.indexOf(context().pane);
    for (qsizetype i = 1; i <= panes.size(); ++i) {
        const auto pane = panes[(current + i) % panes.size()];
        if (paneActivity(pane).needsUser()) result.append(pane);
    }
    std::ranges::stable_sort(result, [this](PaneId a, PaneId b) { return paneActivity(a).comesBefore(paneActivity(b)); });
    return result;
}
bool WindowManager::setPaneTitle(PaneId pane, const QString& title)
{
    const auto found = d->descriptors.find(pane);
    if (found == d->descriptors.end()) return false;
    found->title = title;
    const auto tab = d->model.tabForPane(pane);
    if (d->updateTitle(tab)) emit tabTitleChanged(tab);
    return true;
}
bool WindowManager::setPaneSymbol(PaneId pane, const QString& symbol)
{
    if (!d->descriptors.contains(pane)) return false;
    const auto tab = d->model.tabForPane(pane);
    const QString before = tabSymbol(tab);
    if (symbol.isEmpty()) d->paneSymbols.remove(pane);
    else d->paneSymbols.insert(pane, symbol);
    if (tabSymbol(tab) != before) emit tabSymbolChanged(tab);
    return true;
}
// Adds the tab to the model with its descriptor.
TabId WindowManager::addTabRecord(WindowId window, const TabOptions& options, GroupId group, int insertionIndex)
{
    if ((options.topBarSharing != PaneBarSharing::Shared && options.topBarSharing != PaneBarSharing::PerPane)
        || (options.bottomBarSharing != PaneBarSharing::Shared && options.bottomBarSharing != PaneBarSharing::PerPane)) return {};
    const auto* owner = d->model.window(window);
    if (!owner || insertionIndex < -1) return {};
    auto target = group.isNull() ? d->model.groupForNewTab(window) : group;
    FolderId folder = options.folder.isNull() ? std::exchange(d->newTabFolder, {}) : options.folder;
    if (!folder.isNull() && d->model.groupForFolder(folder).isNull()) folder = FolderId();
    if (!folder.isNull()) {
        target = d->model.groupForFolder(folder);
        const auto* in = d->model.group(target);
        if (!in || in->windowId != window) return {};
        insertionIndex = int(in->tabs.indexOf(d->model.folderTabs(folder).last())) + 1;
    }
    const auto* record = d->model.group(target);
    if (insertionIndex < 0) {
        if (record && (d->behavior.newTabPosition == NewTabPosition::AfterActive || d->behavior.newTabPosition == NewTabPosition::BeforeActive))
            if (const auto* active = d->model.tab(record->activeTab)) folder = active->folder;
        const int count = record ? int(record->tabs.size()) : 0;
        const int active = record ? int(record->tabs.indexOf(record->activeTab)) : -1;
        switch (d->behavior.newTabPosition) {
        case NewTabPosition::Beginning: insertionIndex = 0; break;
        case NewTabPosition::BeforeActive: insertionIndex = active < 0 ? count : active; break;
        case NewTabPosition::AfterActive: insertionIndex = active < 0 ? count : active + 1; break;
        case NewTabPosition::End: insertionIndex = count; break;
        }
    }
    const auto id = d->model.addTab(window, options.title, target, insertionIndex, folder);
    if (id.isNull()) return {};
    d->descriptors.insert(d->model.tab(id)->activePane, options);
    return id;
}
void WindowManager::setContentVisibilityHandler(
    std::function<void(const QVector<ContentVisibilityChange>&)> handler)
{
    d->contentVisibilityHandler = std::move(handler);
    emit contentVisibilityRequested(bool(d->contentVisibilityHandler));
}
void WindowManager::contentVisibilityChanged(const QVector<ContentVisibilityChange>& changes)
{
    if (d->destroying || !d->contentVisibilityHandler || changes.isEmpty()) return;
    const auto handler = d->contentVisibilityHandler;
    handler(changes);
}
TabId WindowManager::addTabToNewGroup(WindowId window, const TabOptions& options, GroupId reference, Placement placement)
{
    if ((options.topBarSharing != PaneBarSharing::Shared && options.topBarSharing != PaneBarSharing::PerPane)
        || (options.bottomBarSharing != PaneBarSharing::Shared && options.bottomBarSharing != PaneBarSharing::PerPane)) return {};
    const auto id = d->model.addTabToNewGroup(window, options.title, reference, placement);
    if (id.isNull()) return {};
    d->descriptors.insert(d->model.tab(id)->activePane, options);
    // The ID stays valid for the caller even if a layoutChanged listener
    // closes the tab or destroys the manager.
    const QPointer<WindowManager> self(this);
    refresh();
    if (self && d->model.tab(id)) activateTab(id);
    return id;
}
bool WindowManager::setTabCreationCommands(QString defaultCommand, QStringList choices)
{
    if (!defaultCommand.isEmpty() && !d->commands.find(defaultCommand)) return false;
    QSet<QString> seen;
    for (const auto& id : choices) {
        if (id.isEmpty()) continue;
        if (seen.contains(id) || !d->commands.find(id)) return false;
        seen.insert(id);
    }
    if (!defaultCommand.isEmpty() && !seen.contains(defaultCommand)) choices.prepend(defaultCommand);
    d->defaultTabCommand = std::move(defaultCommand);
    d->tabCreationCommands = std::move(choices);
    return true;
}
QStringList WindowManager::tabCreationCommands() const { return d->tabCreationCommands; }
QString WindowManager::defaultTabCommand() const { return d->defaultTabCommand; }
bool WindowManager::requestNewTab(WindowId window, GroupId group, QString command, QUuid folder)
{
    if (!d->model.window(window)) return false;
    auto ctx = context(window);
    if (!folder.isNull()) group = d->model.groupForFolder(folder);
    if (group.isNull()) group = ctx.group;
    const auto* target = d->model.group(group);
    if (!group.isNull() && (!target || target->windowId != window)) return false;
    if (command.isEmpty()) command = d->defaultTabCommand;
    if (command.isEmpty() || !d->tabCreationCommands.contains(command)) return false;
    ctx.group = group; ctx.tab = target ? target->activeTab : TabId{};
    const auto* tab = d->model.tab(ctx.tab);
    ctx.pane = tab ? tab->activePane : PaneId{};
    const auto previous = std::exchange(d->newTabFolder, folder);
    const QPointer<WindowManager> self(this);
    const bool result = executeResolved(command, ctx, true);
    if (self) d->newTabFolder = previous;
    return result;
}
void WindowManager::setCloseGuard(CloseGuard guard) { d->closeGuard = std::move(guard); }
bool WindowManager::setTabTopBarSharing(TabId tab, PaneBarSharing sharing) { return setTabBarSharing(tab, sharing, true); }
bool WindowManager::setTabBottomBarSharing(TabId tab, PaneBarSharing sharing) { return setTabBarSharing(tab, sharing, false); }
bool WindowManager::setTabBarSharing(TabId tab, PaneBarSharing sharing, bool top)
{
    if (!d->model.tab(tab) || (sharing != PaneBarSharing::Shared && sharing != PaneBarSharing::PerPane)) return false;
    for (const auto pane : d->model.panes(tab)) {
        auto& options = d->descriptors[pane];
        (top ? options.topBarSharing : options.bottomBarSharing) = sharing;
    }
    emit layoutChanged();
    return true;
}
bool WindowManager::setTabTextBar(TabId tab, bool top, const std::optional<TextBar>& bar)
{
    if (!d->model.tab(tab)) return false;
    emit textBarRequested(tab, false, top, bar);
    return true;
}

bool WindowManager::setPaneTextBar(PaneId pane, bool top, const std::optional<TextBar>& bar)
{
    if (d->model.tabForPane(pane).isNull()) return false;
    emit textBarRequested(pane, true, top, bar);
    return true;
}

WindowOptions WindowManager::windowOptions(WindowId window) const { return d->options.value(window); }

void WindowManager::setContentSymbol(const QString& contentType, const QString& symbol) { d->contentSymbols.insert(contentType, symbol); }
QString WindowManager::tabSymbol(TabId tab) const
{
    const auto* record = d->model.tab(tab);
    if (!record) return QStringLiteral("window");
    if (const auto own = d->paneSymbols.value(record->activePane); !own.isEmpty()) return own;
    return d->contentSymbols.value(d->descriptors.value(record->activePane).contentType, QStringLiteral("window"));
}
TabOptions WindowManager::tabOptions(TabId tab) const
{
    const auto* record = d->model.tab(tab);
    if (!record) return {};
    auto options = d->descriptors.value(record->activePane); options.title = record->title;
    return options;
}
PaneId WindowManager::splitPane(TabId tab, PaneId pane, Placement placement)
{
    return splitPane(tab, pane, placement, paneOptions(pane));
}
PaneId WindowManager::splitPane(TabId tab, PaneId pane, Placement placement, const TabOptions& options)
{
    const auto id = d->model.splitPane(tab, pane, placement);
    if (id.isNull()) return {};
    d->descriptors.insert(id, options);
    // A layoutChanged listener may close the pane or destroy the manager.
    const QPointer<WindowManager> self(this);
    refresh();
    if (self) focusPane(tab, id);
    return id;
}
bool WindowManager::closeTab(TabId tab)
{
    if (d->closeAllPending) return false;
    if (!d->model.tab(tab)) return false;
    if (!approveClose({tab}, [this, tab] { closeTab(tab); })) return false;
    d->drag->releaseForMutation(); return applyResult(d->model.removeTab(tab));
}
bool WindowManager::closePane(TabId tab, PaneId pane)
{
    if (d->closeAllPending) return false;
    if (!d->model.panes(tab).contains(pane)) return false;
    if (d->model.panes(tab).size() == 1) return closeTab(tab);
    if (!approveClose({tab}, [this, tab, pane] { closePane(tab, pane); }, {pane})) return false;
    return applyResult(d->model.removePane(tab, pane));
}
bool WindowManager::closeTabs(const QVector<TabId>& tabs)
{
    if (d->closeAllPending) return false;
    if (tabs.isEmpty() || QSet<TabId>(tabs.cbegin(), tabs.cend()).size() != tabs.size()) return false;
    if (!approveClose(tabs, [this, tabs] { closeTabs(tabs); })) return false;
    d->drag->releaseForMutation();
    auto candidate = d->model;
    for (const auto tab : tabs) if (!candidate.removeTab(tab)) return false;
    d->model = std::move(candidate); refresh(); return true;
}
bool WindowManager::requestCloseWindow(WindowId window)
{
    if (d->closeAllPending) return false;
    const auto* record = d->model.window(window); if (!record) return false;
    if (d->closeRequests.contains(window)) return false;
    // The last workbench takes the independent windows with it.
    if (auto others = d->model.withoutIndependentWindows(); others.windows().size() < d->model.windows().size()
        && others.closeWindow(window) && others.windows().isEmpty()) return requestCloseAllWindows();
    const auto kind = record->kind;
    const auto family = record->familyId;
    QPointer<WindowManager> self(this);
    d->closeRequests.insert(window);
    const auto releaseRequest = qScopeGuard([self, window] {
        if (self) self->d->closeRequests.remove(window);
    });
    auto windowScope = [this, window, kind, family] {
        QSet<WindowId> scope{window};
        if (kind == WindowKind::Workbench)
            for (const auto id : d->model.windowOrder())
                if (d->model.window(id)->familyId == family) scope.insert(id);
        return scope;
    };
    auto collectTabs = [this](const QSet<WindowId>& scope) {
        QVector<TabId> result;
        for (const auto id : d->model.windowOrder())
            if (scope.contains(id)) result += d->model.orderedTabs(id);
        return result;
    };
    const auto originalScope = windowScope();
    const auto affected = collectTabs(originalScope);
    if (!approveClose(affected, [this, window] { requestCloseWindow(window); }) || !self) return false;
    record = d->model.window(window);
    if (!record || record->kind != kind || record->familyId != family || windowScope() != originalScope) return false;
    const auto currentTabs = collectTabs(originalScope);
    if (QSet<TabId>(affected.cbegin(), affected.cend()) != QSet<TabId>(currentTabs.cbegin(), currentTabs.cend())) return false;
    d->drag->releaseForMutation();
    auto candidate = d->model;
    const auto result = candidate.closeWindow(window);
    if (!result) return false;
    if (candidate.windows().isEmpty()) {
        const auto revision = d->model.revision();
        emit lastWindowAboutToClose();
        if (!self || d->model.revision() != revision) return false;
    }
    d->model = std::move(candidate); refresh(); return true;
}
std::function<bool()> WindowManager::closeContextUnchanged() const
{
    // A confirmation can outlive this call. Activating an already active
    // tab can change the state ID without changing what the user approved.
    return [self = QPointer<const WindowManager>(this), model = d->model, view = saveViewLayout(),
            generation = d->restoredContent] {
        if (!self || self->d->restoredContent != generation) return false;
        const auto& current = self->d->model;
        if (current.stateId() != model.stateId() && current.toJson() != model.toJson()) return false;
        return self->saveViewLayout() == view;
    };
}
bool WindowManager::requestCloseAllWindows()
{
    if (d->closeAllPending || !d->closeRequests.isEmpty() || !d->guardedTabs.isEmpty()
        || d->model.windows().isEmpty()) return false;
    // A callback during preparation/finalization must not close half of a
    // drag transaction. A fully active drag can first restore its stable view.
    if (d->drag->hasStableLayout() && !d->drag->isActive()) return false;
    QPointer<WindowManager> self(this);
    d->closeAllPending = true;
    const auto releaseRequest = qScopeGuard([self] {
        if (self) self->d->closeAllPending = false;
    });
    d->drag->cancel();
    if (!self) return false;

    const auto unchanged = closeContextUnchanged();
    QVector<TabId> affected;
    for (const auto id : d->model.windowOrder()) affected += d->model.orderedTabs(id);
    if (!approveClose(affected, [this] { requestCloseAllWindows(); }) || !self || !unchanged()) return false;

    auto candidate = d->model;
    for (const auto id : d->model.windowOrder())
        if (candidate.window(id) && !candidate.closeWindow(id)) return false;
    if (!candidate.windows().isEmpty()) return false;
    const auto revision = d->model.revision();
    emit lastWindowAboutToClose();
    if (!self || d->model.revision() != revision || !unchanged()) return false;
    d->model = std::move(candidate);
    refresh();
    return true;
}
WindowManager::PendingClose WindowManager::pendingClose() const { return d->pendingClose; }
bool WindowManager::approveClose(const QVector<TabId>& tabs, std::function<void()> repeat, QVector<PaneId> closing)
{
    for (const auto tab : tabs)
        if (!d->model.tab(tab) || d->guardedTabs.contains(tab)) return false;
    if (!d->closeGuard) return true;
    QHash<TabId, QSet<PaneId>> paneIds;
    for (const auto tab : tabs) {
        const auto panes = d->model.panes(tab);
        paneIds.insert(tab, QSet<PaneId>(panes.cbegin(), panes.cend()));
    }
    QPointer<WindowManager> self(this);
    for (const auto tab : tabs) d->guardedTabs.insert(tab);
    // A guard may start another close, of other tabs, which then asks as well.
    if (closing.isEmpty()) for (const auto tab : tabs) closing += d->model.panes(tab);
    const auto outer = std::exchange(d->pendingClose,
        PendingClose{std::move(closing), [self, repeat = std::move(repeat)] { if (self) repeat(); }});
    const auto releaseGuard = qScopeGuard([self, tabs, outer] {
        if (!self) return;
        for (const auto tab : tabs) self->d->guardedTabs.remove(tab);
        self->d->pendingClose = outer;
    });
    const auto guard = d->closeGuard;
    if (!guard(tabs) || !self) return false;
    // A host confirmation can enter a nested event loop. Only the exact content
    // approved before it opened may be closed when that confirmation returns.
    for (const auto tab : tabs) {
        if (!d->model.tab(tab)) return false;
        const auto panes = d->model.panes(tab);
        if (QSet<PaneId>(panes.cbegin(), panes.cend()) != paneIds.value(tab)) return false;
    }
    return true;
}
bool WindowManager::moveTab(TabId tab, GroupId group, Placement placement, int index, std::optional<bool> sticky,
                            std::optional<FolderId> folder)
{ return applyResult(d->model.moveTab(tab, group, placement, index, sticky, folder)); }
WindowId WindowManager::detachTab(TabId tab, WindowKind kind)
{
    const auto* group = d->model.group(d->model.groupForTab(tab));
    const auto source = group ? group->windowId : WindowId{};
    return adoptDetachedWindow(d->model.detachTab(tab, kind), source, kind, tab);
}
WindowId WindowManager::adoptDetachedWindow(WindowId id, WindowId sourceWindow, WindowKind kind, TabId tab)
{
    if (id.isNull()) return {};
    kind = d->model.window(id)->kind; // From an independent window it is always a workbench.
    const auto source = context(sourceWindow);
    auto options = d->options.value(source.window); options.size = QSize(880, 560);
    const auto bars = d->visibilityProfiles.value(kind);
    options.toolbarsVisible = bars.toolbars; options.statusBarVisible = bars.statusBar;
    options.tabBarsVisible = bars.tabBars; options.sideBarsVisible = bars.sideBars;
    d->options.insert(id, options); d->visibilityKinds.insert(id, kind); d->windowVisibility[id].insert(kind, bars);
    return presentDetachedWindow(id, tab);
}
WindowId WindowManager::presentDetachedWindow(WindowId id, TabId tab)
{
    const QPointer<WindowManager> self(this);
    const auto stillHere = [&] {
        if (!self) return false;
        const auto* group = d->model.group(d->model.groupForTab(tab));
        return group && group->windowId == id;
    };
    refresh();
    if (!stillHere()) return {};
    showWindow(id);
    if (!stillHere()) return {};
    activateTab(tab);
    return stillHere() ? id : WindowId{};
}
bool WindowManager::moveAllTabs(WindowId source, GroupId target, Placement placement, int insertionIndex, FolderId asFolder)
{ return applyResult(d->model.moveAllTabs(source, target, placement, insertionIndex, {}, asFolder)); }
bool WindowManager::moveTabToEdge(TabId tab, Edge edge, bool pinned)
{
    return applyResult(d->model.moveTabToEdge(tab, edge, pinned));
}
bool WindowManager::moveTabToEdgeBar(TabId tab, WindowId target, Edge edge, int insertionIndex)
{ return applyResult(d->model.moveTabToEdgeBar(tab, target, edge, insertionIndex)); }
bool WindowManager::moveAllTabsToEdgeBar(WindowId source, WindowId target, Edge edge, int insertionIndex)
{ return applyResult(d->model.moveAllTabsToEdgeBar(source, target, edge, insertionIndex)); }
bool WindowManager::moveAllTabsToEdge(WindowId source, WindowId target, Edge edge, bool pinned)
{ return applyResult(d->model.moveAllTabsToEdge(source, target, edge, pinned)); }
bool WindowManager::pinGroup(GroupId group, bool pinned) { return applyResult(d->model.setGroupPinned(group, pinned)); }
bool WindowManager::pinTab(TabId tab, bool pinned) { return applyResult(d->model.setTabPinned(tab, pinned)); }
bool WindowManager::pinEdge(WindowId window, Edge edge, bool pinned) { return applyResult(d->model.setEdgePinned(window, edge, pinned)); }
QSize WindowManager::peekSize(TabId tab, Edge edge) const
{
    if (!d->model.tab(tab) || (edge != Edge::Left && edge != Edge::Right
        && edge != Edge::Top && edge != Edge::Bottom)) return {};
    const auto policy = peekSizePolicy(tab, edge);
    const bool upright = edge == Edge::Left || edge == Edge::Right;
    return QSize(policy.width.value_or(upright ? 270 : 460), policy.height.value_or(upright ? 380 : 240));
}
PeekSizePolicy WindowManager::peekSizePolicy(TabId tab, Edge edge) const
{
    return d->model.peekSizePolicy(tab, edge);
}
bool WindowManager::setPeekSize(TabId tab, Edge edge, QSize size)
{
    return setPeekSizePolicy(tab, edge, {size.width(), size.height()});
}
bool WindowManager::setPeekSizePolicy(TabId tab, Edge edge, const PeekSizePolicy& size)
{
    const auto* record = d->model.tab(tab);
    if (!record || (edge != Edge::Left && edge != Edge::Right && edge != Edge::Top && edge != Edge::Bottom)) return false;
    const auto& existing = edge == Edge::Left || edge == Edge::Right
        ? record->verticalPeekSize : record->horizontalPeekSize;
    if (existing == size) return true;
    const auto result = d->model.setPeekSizePolicy(tab, edge, size);
    if (!result) return false;
    emit layoutChanged();
    return true;
}
bool WindowManager::resetPeekSize(TabId tab, Edge edge)
{
    return setPeekSizePolicy(tab, edge, {});
}
bool WindowManager::moveGroupToCenter(GroupId group) { return applyResult(d->model.moveGroupToCenter(group)); }
bool WindowManager::promoteWindow(WindowId window) { d->drag->releaseForMutation(); return applyResult(d->model.promoteWindow(window)); }
bool WindowManager::demoteWindow(WindowId window, WindowId target) { d->drag->releaseForMutation(); return applyResult(d->model.demoteWindow(window, target)); }
bool WindowManager::reassignFamily(WindowId window, WindowId target) { return applyResult(d->model.reassignFamily(window, target)); }
TabId WindowManager::extractPane(TabId tab, PaneId pane, WindowKind kind)
{
    if (!d->model.panes(tab).contains(pane)) return {};
    if (d->model.panes(tab).size() == 1) { detachTab(tab, kind); return tab; }
    if (d->model.isIndependent(d->model.group(d->model.groupForTab(tab))->windowId)) kind = WindowKind::Workbench;
    auto candidate = d->model;
    const auto sourceWindow = candidate.group(candidate.groupForTab(tab))->windowId;
    const auto root = candidate.familyRoot(candidate.window(sourceWindow)->familyId);
    const auto newWindow = candidate.createWindow(WindowKind::Workbench);
    const auto placeholder = candidate.addTab(newWindow, QCoreApplication::translate("WindowSystem", "Temporary"));
    const auto targetGroup = candidate.groupForTab(placeholder);
    const auto extracted = candidate.extractPane(tab, pane, targetGroup);
    if (extracted.isNull()) return {};
    candidate.removeTab(placeholder);
    if (kind == WindowKind::Floating && !candidate.demoteWindow(newWindow, root)) return {};
    d->model = std::move(candidate);
    auto options = d->options.value(sourceWindow);
    const auto bars = d->visibilityProfiles.value(kind);
    options.toolbarsVisible = bars.toolbars; options.statusBarVisible = bars.statusBar;
    options.tabBarsVisible = bars.tabBars; options.sideBarsVisible = bars.sideBars;
    d->options.insert(newWindow, options); d->visibilityKinds.insert(newWindow, kind); d->windowVisibility[newWindow].insert(kind, bars);
    return presentDetachedWindow(newWindow, extracted).isNull() ? TabId{} : extracted;
}
void WindowManager::setPresenter(WindowPresenter* presenter)
{
    if (d->presenter != presenter) ++d->restoredContent;
    d->presenter = presenter;
    emit contentVisibilityRequested(presenter && bool(d->contentVisibilityHandler));
}
void WindowManager::showWindow(WindowId window)
{
    if (!d->model.window(window)) return;
    d->activeWindow = window;
    if (d->presenter) d->presenter->showWindow(window);
}
bool WindowManager::moveWindow(WindowId window, QPoint position)
{
    return d->model.window(window) && d->presenter && d->presenter->moveWindow(window, position);
}

bool WindowManager::resizeWindow(WindowId window, QSize size)
{
    return d->model.window(window) && d->presenter && d->presenter->resizeWindow(window, size);
}

bool WindowManager::isWindowMinimized(WindowId window) const
{
    return d->presenter && d->presenter->isWindowMinimized(window);
}

bool WindowManager::isWindowMaximized(WindowId window) const
{
    return d->presenter && d->presenter->isWindowMaximized(window);
}

bool WindowManager::activateWindow(WindowId window)
{
    if (!d->model.window(window)) return false;
    showWindow(window);
    const auto ctx = context(window);
    return ctx.tab.isNull() || ctx.pane.isNull() || focusPane(ctx.tab, ctx.pane);
}
bool WindowManager::activateTab(TabId tab)
{
    if (!d->model.tab(tab)) return false;
    const QPointer<WindowManager> self(this);
    // The host may close the tab from the layout notice.
    if (!activate(tab, {}) || !self || !d->model.tab(tab)) return false;
    if (d->presenter) d->presenter->revealTab(tab);
    return true;
}
// The presentation focuses content itself after layoutChanged.
bool WindowManager::goToPane(PaneId pane)
{
    const auto tab = d->model.tabForPane(pane);
    return !tab.isNull() && activateWindow(d->model.group(d->model.groupForTab(tab))->windowId) && activateTab(tab) && focusPane(tab, pane);
}
bool WindowManager::activate(TabId tab, PaneId pane)
{
    const QPointer<WindowManager> self(this);
    leaveFocusScopeFor(tab, pane);
    if (!self) return false;
    if (pane.isNull() ? !d->model.activateTab(tab) : !d->model.activatePane(tab, pane)) return false;
    if (!d->directionalNavigation) d->navigationAnchor.reset();
    d->updateTitle(tab);
    d->activeWindow = d->model.group(d->model.groupForTab(tab))->windowId;
    emit layoutChanged();
    return true;
}
void WindowManager::contentFocused(PaneId pane, QWindow* window, bool fromInput)
{
    if (d->destroying || d->refreshing) return;
    const auto tab = d->model.tabForPane(pane);
    if (tab.isNull()) return; // A queued focus change can outlive its pane.
    const QPointer<WindowManager> self(this);
    if (context().pane != pane && (!focusPane(tab, pane) || !self)) return;
    if (fromInput) cancelPendingShortcut();
    d->inputMethods.focus(d->model, pane, window);
}
bool WindowManager::focusPane(TabId tab, PaneId pane)
{
    return d->model.panes(tab).contains(pane) && activate(tab, pane);
}
const LayoutModel& WindowManager::model() const { return d->model; }
CommandContext WindowManager::context(WindowId window) const
{
    if (window.isNull()) window = d->activeWindow;
    if (!d->model.window(window)) {
        const auto order = d->model.windowOrder(); if (order.isEmpty()) return {}; window = order.first();
    }
    CommandContext result; result.window = window;
    const auto* record = d->model.window(window); result.group = record->activeGroup;
    const auto* group = d->model.group(result.group);
    if (!group) { const auto groups = d->model.centralGroups(window); if (!groups.isEmpty()) result.group = groups.first(); group = d->model.group(result.group); }
    if (group) result.tab = group->activeTab;
    if (const auto* tab = d->model.tab(result.tab)) result.pane = tab->activePane;
    return result;
}
WindowBehavior WindowManager::behavior() const { return d->behavior; }
void WindowManager::setTheme(const Theme& theme)
{
    d->authoredTheme = theme;
    d->theme = scaledInterfaceTheme(theme);
    ++d->themeRevision;
    // The presentation's windows read the theme when they sync.
    emit layoutChanged();
}
Theme WindowManager::theme() const { return d->authoredTheme; }
Theme WindowManager::interfaceTheme() const { return d->theme; }
CommandRegistry& WindowManager::commands() { return d->commands; }
SettingsRegistry& WindowManager::settings() { return d->settings; }
bool WindowManager::execute(const QString& command, const QVariantMap& args, WindowId window)
{
    auto ctx = context(window); ctx.args = args;
    return executeResolved(command, ctx);
}
bool WindowManager::validCommandContext(const CommandContext& ctx) const
{
    if (!ctx.window.isNull() && !d->model.window(ctx.window)) return false;
    if (!ctx.group.isNull()) {
        const auto* group = d->model.group(ctx.group);
        if (!group || group->windowId != ctx.window) return false;
        if (!ctx.tab.isNull() && !group->tabs.contains(ctx.tab)) return false;
    }
    if (!ctx.tab.isNull()) {
        const auto* group = d->model.group(d->model.groupForTab(ctx.tab));
        if (!group || group->windowId != ctx.window) return false;
    }
    return ctx.pane.isNull() || d->model.panes(ctx.tab).contains(ctx.pane);
}
bool WindowManager::executeInContext(const QString& command, const CommandContext& ctx)
{
    return validCommandContext(ctx) && executeResolved(command, ctx, true);
}
bool WindowManager::executeResolved(const QString& command, const CommandContext& ctx, bool requireGroup)
{
    const QPointer<WindowManager> self(this);
    const quint64 said = d->messagesSaid;
    const bool executed = requireGroup ? d->commands.executeValidated(command, ctx)
                                      : d->commands.execute(command, ctx);
    if (!self) return false;
    if (executed) return true;
    if (d->messagesSaid != said) return false; // It has told the reason.
    emit commandFailed(QCoreApplication::translate("WindowSystem", "Command is unavailable: %1").arg(command)); return false;
}
void WindowManager::showCommandPalette(WindowId window, const FloatingPanelOptions& options)
{
    const auto ctx = context(window);
    emit commandPaletteRequested(ctx, options);
}
void WindowManager::showWindowSelector(WindowId window, const FloatingPanelOptions& options)
{
    const auto ctx = context(window);
    emit windowSelectorRequested(ctx.window, options);
}
void WindowManager::showSettings(WindowId window) { const auto ctx = context(window); openBehaviorSettings(this, ctx.window); }
void WindowManager::setStatus(WindowId window, const QString& text)
{
    if (!d->model.window(window)) return;
    d->statusMessages.insert(window, text);
    ++d->messagesSaid;
    emit statusChanged(window);
}
void WindowManager::setTransientStatus(WindowId window, const QString& text)
{
    if (window.isNull()) return;
    if (text.isEmpty()) d->transientStatus.remove(window); else d->transientStatus.insert(window, text);
    emit statusChanged(window);
}
bool WindowManager::setStatusItemVisible(WindowId window, const QString& item, bool visible)
{
    if (!d->model.window(window) || !statusItemIds().contains(item)) return false;
    auto options = d->options.value(window);
    if (visible) options.hiddenStatusItems.removeAll(item);
    else if (!options.hiddenStatusItems.contains(item)) options.hiddenStatusItems.append(item);
    if (options.hiddenStatusItems == d->options.value(window).hiddenStatusItems) return true;
    const QPointer<WindowManager> self(this);
    d->options.insert(window, options);
    emit statusChanged(window);
    if (!self) return false;
    emit layoutChanged(); return true;
}
bool WindowManager::statusItemVisible(WindowId window, const QString& item) const
{
    return d->model.window(window) && statusItemIds().contains(item)
        && !d->options.value(window).hiddenStatusItems.contains(item);
}
bool WindowManager::applyResult(const OperationResult& result)
{
    if (!result) { emit commandFailed(result.error); return false; }
    refresh(); return true;
}
// The presentation builds its views from the layoutChanged that follows.
void WindowManager::refresh()
{
    d->navigationAnchor.reset();
    if (d->refreshing || d->destroying) return;
    d->drag->releaseForMutation();
    d->refreshing = true;
    d->inputMethods.synchronize(d->model);
    QSet<PaneId> livePanes;
    for (auto it = d->model.tabs().cbegin(); it != d->model.tabs().cend(); ++it)
        for (const auto pane : d->model.panes(it.key())) livePanes.insert(pane);
    for (auto it = d->descriptors.begin(); it != d->descriptors.end();)
        it = livePanes.contains(it.key()) ? std::next(it) : d->descriptors.erase(it);
    for (const auto tab : d->model.tabs().keys()) d->updateTitle(tab);
    d->paneSymbols.removeIf([&](const auto& entry) { return !livePanes.contains(entry.key()); });
    d->activities.removeIf([&](const auto& entry) { return !livePanes.contains(entry.key()); });
    d->paneContextKeys.removeIf([&](const auto& entry) { return !livePanes.contains(entry.key()); });
    for (const auto id : d->options.keys()) if (!d->model.window(id)) {
        d->options.remove(id); d->viewStates.remove(id);
        d->windowVisibility.remove(id); d->visibilityKinds.remove(id);
    }
    for (const auto id : d->model.windowOrder()) { syncVisibilityKind(id); reconcileWindowViewState(id); }
    d->refreshing = false;
    const QPointer<WindowManager> self(this);
    const bool emptyAtNotification = d->model.windows().isEmpty();
    const auto notificationRevision = d->model.revision();
    emit layoutChanged();
    if (!self) return;
    // A direct layout listener may already close everything in a nested
    // refresh. That inner transaction owns its terminal notification.
    if (emptyAtNotification && d->model.windows().isEmpty()
        && d->model.revision() == notificationRevision) emit allWindowsClosed();
    if (!self) return;
    if (d->behavior.closeEmptyWorkbench) {
        QVector<WindowId> empty;
        for (const auto id : d->model.windowOrder()) {
            const auto* window = d->model.window(id);
            if (window->kind == WindowKind::Workbench && !d->model.familyHasTabs(window->familyId)) empty << id;
        }
        // Defer and revalidate; creation can add a tab before this turn completes.
        QTimer::singleShot(0, this, [this, empty] {
            for (const auto id : empty) if (const auto* record = d->model.window(id))
                if (!d->model.familyHasTabs(record->familyId)) requestCloseWindow(id);
        });
    }
}
bool WindowManager::focusGroup(GroupId group)
{
    const auto* record = d->model.group(group); if (!record) return false;
    return activateTab(record->activeTab);
}
void WindowManager::resizeActive(Placement direction, bool panes, const CommandContext& ctx)
{
    const auto* window = d->model.window(ctx.window); const auto* tab = d->model.tab(ctx.tab);
    const auto* group = d->model.group(ctx.group);
    const auto target = panes ? ctx.pane : ctx.group;
    const auto root = panes ? (tab ? tab->panes : LayoutTree{})
        : group && group->location == GroupLocation::Pinned ? d->model.pinnedLayout(ctx.window, group->edge)
        : (window ? window->central : LayoutTree{});
    const auto orientation = direction == Placement::Left || direction == Placement::Right ? Qt::Horizontal : Qt::Vertical;
    std::function<bool(LayoutTree)> adjust = [&](const LayoutTree& node) {
        if (!node || node->isLeaf()) return false;
        std::function<bool(LayoutTree)> contains = [&](const LayoutTree& child) { return child && (child->isLeaf() ? child->itemId == target : contains(child->first) || contains(child->second)); };
        if (adjust(contains(node->first) ? node->first : node->second)) return true;
        if (node->orientation != orientation) return false;
        const auto delta = direction == Placement::Left || direction == Placement::Top ? -0.05 : 0.05;
        return applyResult(d->model.setSplitRatio(node->id, qBound(0.1, node->ratio + delta, 0.9)));
    };
    adjust(root);
}
void WindowManager::focusWindowCycle(bool forward, const QString& scope)
{
    const auto ctx = context(); const auto* source = d->model.window(ctx.window); if (!source) return;
    QVector<WindowId> targets;
    for (const auto id : d->model.windowOrder()) {
        const auto* record = d->model.window(id);
        if (!d->presenter || d->presenter->isWindowMinimized(id) || d->model.isIndependent(id)) continue;
        if (scope == "family" && record->familyId != source->familyId) continue;
        if (scope == "workbenches" && record->kind != WindowKind::Workbench) continue;
        targets << id;
    }
    if (targets.isEmpty()) return;
    const auto next = (targets.indexOf(ctx.window) + (forward ? 1 : targets.size() - 1) + targets.size()) % targets.size();
    showWindow(targets[next]); activateTab(context(targets[next]).tab);
}
void WindowManager::clearPendingShortcut()
{
    const auto window = d->keyWindow;
    if (!d->pendingKeys.isEmpty()) d->shortcutPriority.refresh();
    d->pendingKeys = {}; d->keyWindow = WindowId{}; d->keyFocus.clear(); d->keyContext = {};
    d->keyTimer->stop();
    setTransientStatus(window, {});
}
void WindowManager::cancelPendingShortcut()
{
    const bool pending = !d->pendingKeys.isEmpty();
    clearPendingShortcut();
    if (pending) emit shortcutAbandoned();
}

void WindowManager::Private::refreshCommandsToSkipContent()
{
    commandsToSkipContent = effectiveCommandsToSkipContent(settings, defaultCommandsToSkipContent);
}

void WindowManager::setCommandsToSkipContent(const QStringList& ids)
{
    d->defaultCommandsToSkipContent.clear();
    addCommandsToSkipContent(ids);
}
void WindowManager::addCommandsToSkipContent(const QStringList& ids)
{
    for (const auto& id : ids)
        if (!id.isEmpty()) d->defaultCommandsToSkipContent.insert(id);
    d->refreshCommandsToSkipContent();
}
QStringList WindowManager::commandsToSkipContent() const
{
    auto ids = d->commandsToSkipContent.values();
    ids.sort();
    return ids;
}

bool WindowManager::eventFilter(QObject* watched, QEvent* event)
{
    if (d->destroying || d->refreshing) return false;
    auto* window = qobject_cast<QWindow*>(watched);
    if (!d->pendingKeys.isEmpty()
        && (event->type() == QEvent::ApplicationDeactivate || event->type() == QEvent::MouseButtonPress
            || event->type() == QEvent::InputMethod
            || (event->type() == QEvent::WindowDeactivate && window
                && window->property("windowId").toUuid() == d->keyWindow))) cancelPendingShortcut();
    // Directional navigation keeps its anchor only while the window keeps
    // its place and the keyboard drives focus. A Quick window gets no focus
    // event for a click on content it already focused, so any press counts.
    if (window && d->navigationAnchor
        && (event->type() == QEvent::MouseButtonPress
            || ((event->type() == QEvent::Move || event->type() == QEvent::Resize)
                && window->property("windowId").toUuid() == d->navigationAnchor->window)))
        d->navigationAnchor.reset();
    if (!window || (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride) || d->drag->isActive())
        return false;
    // A window sees its keys before the focused item does; a key recorder
    // keeps them.
    if (auto* focus = window->focusObject(); focus && focus->property("windowSystemKeyCapture").toBool()) {
        cancelPendingShortcut(); return false;
    }
    const WindowId windowId = window->property("windowId").toUuid();
    if (windowId.isNull()) { cancelPendingShortcut(); return false; } // Dialogs retain their native input handling.
    return dispatchShortcutKey(static_cast<QKeyEvent*>(event), windowId, window);
}

bool WindowManager::dispatchShortcutKey(QKeyEvent* key, WindowId windowId, QObject* receiver)
{
    const auto cancelChord = [this] { cancelPendingShortcut(); };
    if (!d->pendingKeys.isEmpty() && d->keyWindow != windowId) cancelChord();
    if (key->key() == Qt::Key_Control || key->key() == Qt::Key_Shift || key->key() == Qt::Key_Alt
        || key->key() == Qt::Key_Meta || key->key() == Qt::Key_AltGr) return false;
    // What the key may stand for, the likeliest first.
    QVector<QKeyCombination> strokes;
    if (key->key() && key->key() != Qt::Key_unknown) strokes.append(key->keyCombination());
#ifdef Q_OS_WIN
    // A layout without Latin letters gives another character for the key of a
    // letter, or none; the virtual key still names the letter. Ctrl and Alt
    // together are AltGr, which types.
    if (const auto letter = key->nativeVirtualKey(); letter >= 'A' && letter <= 'Z'
        && key->modifiers().testFlag(Qt::ControlModifier) != key->modifiers().testFlag(Qt::AltModifier))
        if (const QKeyCombination latin(key->modifiers(), Qt::Key(letter)); !strokes.contains(latin)) strokes.append(latin);
#endif
    if (const auto pressed = key->modifiers(); !strokes.isEmpty()) {
        Qt::KeyboardModifiers others = pressed & ~Qt::KeypadModifier;
#ifdef Q_OS_WIN
        // Where AltGr types the character, it is no part of the shortcut.
        if (pressed.testFlags(Qt::ControlModifier | Qt::AltModifier) && !key->text().isEmpty() && key->text().front().isPrint())
            others &= ~(Qt::ControlModifier | Qt::AltModifier);
#endif
        if (others != pressed) strokes.append(QKeyCombination(others, Qt::Key(key->key())));
    }
    if (strokes.isEmpty()) return false;
    if (!d->pendingKeys.isEmpty() && key->key() == Qt::Key_Escape) {
        key->accept();
        if (key->type() == QEvent::KeyPress) cancelChord();
        return true;
    }
    if (!d->pendingKeys.isEmpty() && key->isAutoRepeat()) { key->accept(); return true; }
    if (d->pendingKeys.count() == 4) { cancelChord(); key->accept(); return true; }
    const auto withPending = [this](QKeyCombination stroke) {
        std::array<QKeyCombination, 4> keys;
        keys.fill(QKeyCombination::fromCombined(0));
        for (int i = 0; i < d->pendingKeys.count(); ++i) keys[i] = d->pendingKeys[i];
        keys[d->pendingKeys.count()] = stroke;
        return QKeySequence(keys[0], keys[1], keys[2], keys[3]);
    };
    const bool continuing = !d->pendingKeys.isEmpty();
    if (!continuing && d->presenter && d->presenter->capturesKey(windowId, *key)) return false;
    const auto ctx = continuing ? d->keyContext : context(windowId);
    // Looked up at most once per stroke, and only for a key that has bindings.
    std::optional<QVariantMap> keys;
    const auto lookup = [&](const QString& name) {
        if (!keys) keys = contextKeys(ctx);
        return keys->value(name);
    };
    const QPointer<WindowManager> self(this);
    const QPointer<QObject> alive(receiver);
    const auto bindingRevision = d->bindingsRevision;
    QString exact;
    QVariantMap exactArgs;
    bool partial = false, contentCaptures = false;
    QKeySequence sequence;
    for (const auto stroke : strokes) {
        sequence = withPending(stroke);
        // Only bindings sharing the first stroke can match. The retained copy keeps
        // enabled callbacks alive even if one of them changes the registry.
        const auto candidates = d->shortcutCandidates(sequence[0]);
        contentCaptures = !candidates.isEmpty() && lookup(QStringLiteral("contentCapturesKeys")).toBool();
        for (const auto& candidate : candidates) {
            const auto match = sequence.matches(candidate.sequence);
            if (match == QKeySequence::NoMatch) continue;
            if (contentCaptures && !d->commandsToSkipContent.contains(candidate.command)
                && !d->commands.find(candidate.command)->global) continue;
            if (candidate.when && !candidate.when->evaluate(lookup)) continue;
            auto target = ctx; target.args = candidate.args;
            const bool enabled = !candidate.enabled || candidate.enabled(target);
            if (!self || !alive) return true;
            if (bindingRevision != d->bindingsRevision) { key->accept(); return true; }
            if (!enabled) continue;
            if (key->type() == QEvent::ShortcutOverride) { key->accept(); return true; }
            if (match == QKeySequence::ExactMatch) {
                exact = candidate.command; exactArgs = candidate.args; break;
            }
            partial = true;
        }
        if (!exact.isEmpty() || partial) break;
    }
    // Content that takes the keyboard while a chord waits gets its keys.
    if (continuing && contentCaptures && exact.isEmpty() && !partial) { cancelChord(); return false; }
    // Override events reserve only the input. Advancing the chord here would
    // process the same physical stroke twice when KeyPress follows it.
    if (key->type() == QEvent::ShortcutOverride) {
        if (continuing) { key->accept(); return true; }
        return false;
    }
    if (!exact.isEmpty()) {
        clearPendingShortcut(); key->accept();
        auto target = ctx; target.args = exactArgs;
        // The command may destroy this manager; the flag lives in its state.
        d->dispatchingShortcut = true;
        executeInContext(exact, target);
        if (self) d->dispatchingShortcut = false;
        return true;
    }
    if (partial && validCommandContext(ctx)) {
        d->shortcutPriority.refresh();
        d->pendingKeys = sequence; d->keyWindow = windowId; d->keyFocus = receiver; d->keyContext = ctx;
        d->keyTimer->start(1500); key->accept();
        setTransientStatus(windowId, QCoreApplication::translate("WindowSystem", "Waiting for next key: %1").arg(sequence.toString()));
        return true;
    }
    if (continuing) { cancelChord(); key->accept(); return true; }
    return false;
}

} // namespace window_system
