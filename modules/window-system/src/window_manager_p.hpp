#pragma once
#include <window_system/window_manager.hpp>
#include "commands/when_expression.hpp"
#include "docking/drag_transaction.hpp"
#include "input_method_scopes.hpp"
#include "platform/global_hotkeys.hpp"
#include "platform/shortcut_priority.hpp"
#include <QPointer>
#include <QTimer>
#include <QSet>
#include <QJsonArray>

namespace window_system {
// The drag the manager asks about while no presentation carries one.
class NoDrag final : public DragTransaction {
public:
    [[nodiscard]] bool isActive() const override { return false; }
    [[nodiscard]] bool hasStableLayout() const override { return false; }
    [[nodiscard]] QJsonObject stableLayout() const override { return {}; }
    void cancel() override {}
    void selectTarget() override {}
    void releaseForMutation() override {}
};

struct WindowManager::Private {
    LayoutModel model;
    QHash<WindowId, WindowOptions> options;
    QHash<WindowId, WindowViewState> viewStates;
    // Updated only by committed chrome edits. Saving an older window must not
    // replace the most recently edited default for its window kind.
    QHash<WindowKind, QJsonObject> toolbarProfiles;
    QHash<WindowKind, BarVisibility> visibilityProfiles;
    QJsonObject shortcutsTable;
    QHash<WindowId, QHash<WindowKind, BarVisibility>> windowVisibility;
    QHash<WindowId, WindowKind> visibilityKinds;
    QHash<PaneId, TabOptions> descriptors;
    QHash<QString, QString> contentSymbols;
    QHash<PaneId, QString> paneSymbols;
    // While content is made for a layout that has not replaced this one yet.
    const QHash<PaneId, TabOptions>* restoring = nullptr;
    // Folder is an insertion hint. Compare only fields saved for the pane.
    bool matchesDescriptor(PaneId pane, const TabOptions& saved) const
    {
        const auto live = descriptors.constFind(pane);
        return live != descriptors.cend() && live->title == saved.title && live->contentType == saved.contentType
            && live->name == saved.name && live->topBarSharing == saved.topBarSharing
            && live->bottomBarSharing == saved.bottomBarSharing
            && QJsonObject::fromVariantMap(live->state) == QJsonObject::fromVariantMap(saved.state);
    }
    // The tab shows what the user calls it, or what its active content does.
    // False when it does already.
    bool updateTitle(TabId tab)
    {
        const auto* record = model.tab(tab);
        const auto title = descriptors.value(record->activePane).shownTitle();
        return record->title != title && model.renameTab(tab, title);
    }
    QVariantMap contextKeys;
    QHash<PaneId, QVariantMap> paneContextKeys;
    QHash<PaneId, PaneActivity> activities; // Without those of idle panes.
    // The presentation's drag, or none.
    NoDrag noDrag;
    DragTransaction* drag = &noDrag;
    CommandRegistry commands;
    SettingsRegistry settings;
    CloseGuard closeGuard;
    PendingClose pendingClose; // While the guard runs.
    WindowBehavior behavior;
    InputMethodScopes inputMethods;
    QString defaultTabCommand;
    // The tab folder a tab opened by requestNewTab joins, while it runs.
    QUuid newTabFolder;
    QStringList tabCreationCommands;
    Theme theme = defaultTheme();
    Theme authoredTheme = defaultTheme();
    // Incremented by setTheme(); views built for an older theme are rebuilt.
    quint64 themeRevision = 0;
    TabAppearance appearance;
    QVector<CommandToolbar> customToolbars;
    QVector<StatusItem> customStatusItems;
    WindowId activeWindow;
    WindowPresenter* presenter = nullptr;
    // Each window's saved toolbar layout per window kind, as the
    // presentation committed it, and the presentation's editor of a window.
    QHash<WindowId, QHash<WindowKind, QJsonObject>> toolbarLayouts;
    std::function<ToolbarEditor*(WindowId)> toolbarEditors;
    // Lets the user name a tab or tab folder where it is shown, if it is.
    std::function<bool(WindowId, QUuid)> nameInPlace;
    // The presentation's dialogs; the open ones by ID with what makes them
    // close as the layout changes.
    DialogPresenter* dialogPresenter = nullptr;
    QHash<quint64, std::function<bool()>> openDialogs;
    quint64 nextDialog = 0;
    bool watchingDialogs = false;
    // Each window's status message and transient message.
    QHash<WindowId, QString> statusMessages;
    quint64 messagesSaid = 0;
    QHash<WindowId, QString> transientStatus;
    bool refreshing = false;
    bool destroying = false;
    QSet<TabId> guardedTabs;
    QSet<WindowId> closeRequests;
    bool closeAllPending = false;
    // A different presenter or a committed restore invalidates prior approval,
    // even when the model and saved descriptors look the same.
    quint64 restoredContent = 0;
    QKeySequence pendingKeys;
    // Set while a command runs from a shortcut; sticky tab protection tells
    // the close-tab shortcut from a menu or palette this way.
    bool dispatchingShortcut = false;
    WindowId keyWindow;
    QPointer<QObject> keyFocus;
    CommandContext keyContext;
    quint64 bindingsRevision = 0;
    // Keyboard dispatch reads candidates by first stroke instead of copying the
    // whole catalog per key event, the ones that win first. Rebuilt lazily
    // after binding/catalog edits.
    struct BindingCandidate {
        QString command;
        QKeySequence sequence;
        QVariantMap args;
        std::function<bool(const CommandContext&)> enabled;
        std::optional<WhenExpression> when;
        BindingSource source;
    };
    QHash<int, QVector<BindingCandidate>> bindingIndex;
    std::optional<quint64> bindingIndexRevision;
    QVector<BindingCandidate> shortcutCandidates(QKeyCombination first);
    // Those of all bindings.
    QList<QKeyCombination> strokesWithPriority() const;
    QList<QKeyCombination> globalStrokes; // Those wanted; the system may refuse some.
    std::optional<GlobalHotkeys> globalHotkeys;
    ShortcutPriority shortcutPriority{[this] { return strokesWithPriority(); }};
    QSet<QString> defaultCommandsToSkipContent;
    QSet<QString> commandsToSkipContent;
    void refreshCommandsToSkipContent();
    bool catalogRefreshPending = false;
    QTimer* keyTimer = nullptr;
    struct NavigationAnchor {
        WindowId window;
        TabId tab;
        bool panes = false;
        Qt::Orientation axis = Qt::Horizontal;
        int coordinate = 0;
    };
    std::optional<NavigationAnchor> navigationAnchor;
    // From the presentation, in global coordinates.
    QHash<GroupId, QRect> groupRects(WindowId window) const;
    QHash<PaneId, QRect> paneRects(TabId tab) const;
    bool directionalNavigation = false;
    std::function<void(const QVector<ContentVisibilityChange>&)> contentVisibilityHandler;
};

} // namespace window_system
