#pragma once

#include <window_system/command_registry.hpp>
#include <window_system/content_options.hpp>
#include <window_system/theme.hpp>
#include <window_system/toolbar_layout.hpp>
#include <window_system/custom_chrome.hpp>
#include <window_system/dialog_request.hpp>
#include <window_system/view_state.hpp>
#include <window_system/floating_panel.hpp>
#include <window_system/tab_appearance.hpp>
#include <QJsonObject>
#include <QObject>
#include <QSize>
#include <memory>
#include <optional>

class QKeyEvent;
class QWidget;
class QMenu;
class QWindow;

namespace window_system {

enum class CommandMenuSurface;
class ToolbarEditor;

struct WindowOptions {
    QString title = QStringLiteral("WindowSystem");
    QSize size = QSize(1280, 800);
    bool tabBarsVisible = true; // Central groups only; sidebar controls stay visible.
    bool sideBarsVisible = true; // Auto-hide rails only; pinned groups stay visible.
    bool toolbarsVisible = true;
    bool statusBarVisible = true;
    QStringList hiddenStatusItems;
    // False lets an embedding host opt out of the last edited kind defaults.
    bool inheritVisibilityProfile = true;
};

enum class NewTabPosition { Beginning, BeforeActive, AfterActive, End };

// Windows: minimize, maximize, close, aligned to the strip's trailing edge.
// Reversed (close, maximize, minimize) and MacOS (close, minimize, maximize)
// align to the leading edge, so the controls can sit in the top-left corner.
enum class CaptionButtonOrder { Windows, Reversed, MacOS };

struct WindowBehavior {
    InputMethodScope inputMethodScope = InputMethodScope::Tab;
    WindowKind dragOutsideKind = WindowKind::Floating;
    bool closeEmptyWorkbench = false;
    bool revealDuringDrag = true;
    int revealDelayMs = 500;
    NewTabPosition newTabPosition = NewTabPosition::AfterActive;
    bool hideSingleTabWorkbench = false;
    bool hideSingleTabFloating = true;
    bool hideToolbarOptionsWhenLocked = false;
    CaptionButtonOrder captionButtonOrder = CaptionButtonOrder::Windows;
    ViewMode zenFullscreenMode = ViewMode::WindowFullscreen;
};

// A line of plain text above or below a tab or pane, for scripts and hosts
// without a bar of their own. Each presentation draws it as a label.
struct TextBar {
    QString text;
    QString toolTip;
};

// The windows of a Presentation::External view, as the manager's window
// requests reach them; the Quick workspace registers itself.
class WindowPresenter {
public:
    virtual ~WindowPresenter() = default;
    // Shows the window, restoring it when minimized, in front and active.
    virtual void showWindow(WindowId window) = 0;
    [[nodiscard]] virtual bool isWindowMinimized(WindowId window) const = 0;
    // The rectangle the window has when neither maximized nor full screen,
    // and whether it is maximized; an invalid rectangle when it has none.
    [[nodiscard]] virtual QRect normalGeometry(WindowId window) const = 0;
    [[nodiscard]] virtual bool isWindowMaximized(WindowId window) const = 0;
    // A restored window's place; the window may not exist yet.
    virtual void restorePlacement(WindowId window, QRect normal, bool maximized) = 0;
    // Moves the window's frame to `position`, or sets its content size.
    virtual bool moveWindow(WindowId window, QPoint position) = 0;
    virtual bool resizeWindow(WindowId window, QSize size) = 0;
    // Minimizes, maximizes or restores (Qt::WindowNoState) the window.
    virtual bool setWindowState(WindowId window, Qt::WindowState state) = 0;
    // Global rectangles of the window's visible groups and of the tab's
    // visible panes, which directional navigation picks neighbours from.
    [[nodiscard]] virtual QHash<GroupId, QRect> groupRects(WindowId window) const = 0;
    [[nodiscard]] virtual QHash<PaneId, QRect> paneRects(TabId tab) const = 0;
    // An explicit activation shows the tab: a sidebar tab opens its panel.
    virtual void revealTab(TabId tab) = 0;
    // Restoring a layout replaces every pane's content and bars, as a
    // whole: content for each restored pane is made before the model
    // changes, and a failure leaves the current layout and content alone.
    // Commit swaps the prepared content in once the model has changed.
    [[nodiscard]] virtual bool prepareRestoredContent(const QHash<PaneId, TabOptions>& panes) = 0;
    virtual void commitRestoredContent() = 0;
};

class WorkspaceWindow;
class DragController;
class DockSurface;
class TabContent;

// All UI methods are called on the application's GUI thread. A successful add
// adopts the widget. Failed calls leave caller ownership unchanged. IDs survive
// movement and window-kind changes; view widgets never enter the layout snapshot.
class WindowManager final : public QObject {
    Q_OBJECT
public:
    using ContentFactory = std::function<QWidget*(const TabOptions&, PaneId)>;
    using CloseGuard = std::function<bool(const QVector<TabId>&)>;
    // Widgets builds the manager's own windows. External builds no views:
    // the model, commands and notifications work as usual, and a separate
    // presentation (the Quick workspace) builds windows from layoutChanged.
    enum class Presentation { Widgets, External };

    explicit WindowManager(QObject* parent = nullptr);
    explicit WindowManager(Presentation presentation, QObject* parent = nullptr);
    ~WindowManager() override;
    [[nodiscard]] Presentation presentation() const;
    // External only; null removes it.
    void setPresenter(WindowPresenter* presenter);
    // A window's system title: its active tab before its own title, and a
    // floating window says so. Empty for an unknown window.
    [[nodiscard]] QString windowCaption(WindowId window) const;
    // The behavior hides a window's central tab bars while it holds one tab.
    [[nodiscard]] bool singleTabHidesTabBar(WindowId window) const;

    WindowId createWindow(WindowKind kind = WindowKind::Workbench,
                          const WindowOptions& options = {}, WindowId owner = {});
    TabId addTab(WindowId window, QWidget* content, const TabOptions& options,
                 GroupId group = {}, int insertionIndex = -1);
    // External presentation only: the presentation creates the pane's
    // content from paneOptions(). Fails in the Widgets presentation.
    TabId addTab(WindowId window, const TabOptions& options, GroupId group = {}, int insertionIndex = -1);
    PaneId splitPane(TabId tab, PaneId pane, Placement placement);
    [[nodiscard]] TabOptions paneOptions(PaneId pane) const;
    // Creates the sibling group without activating a temporary tab in the
    // original group. Preparation failure returns null without adopting any
    // surviving content or changing the model. Once committed, the stable ID
    // is returned even if a synchronous callback closes it or destroys us.
    TabId addTabToNewGroup(WindowId window, QWidget* content, const TabOptions& options,
                          GroupId reference, Placement placement);
    // External presentation only: the presentation creates the content.
    TabId addTabToNewGroup(WindowId window, const TabOptions& options, GroupId reference, Placement placement);
    // Host command IDs define available content types. Creation always uses
    // the same command handlers as menus, keyboard and the command palette.
    bool setTabCreationCommands(QString defaultCommand, QStringList choices);
    [[nodiscard]] QStringList tabCreationCommands() const;
    // With `folder`, the tab the command opens joins that tab folder.
    bool requestNewTab(WindowId window, GroupId group = {}, QString command = {}, QUuid folder = {});
    void setContentFactory(ContentFactory factory);
    void setCloseGuard(CloseGuard guard);
    // A dialog over the window, shown without blocking; the request says what
    // accepting it does. Returns its ID, or 0 for an unknown window or when
    // the presentation shows no dialogs.
    quint64 openDialog(WindowId window, DialogRequest request);
    void closeDialog(quint64 dialog);
    // Brings an open dialog forward; false once it has closed.
    bool raiseDialog(quint64 dialog);
    // The current visibility of every live pane is reported when the handler
    // is installed. Later changes are coalesced once per event-loop turn.
    // Cross-window moves report affected panes as hidden before reparenting.
    void setContentVisibilityHandler(std::function<void(const QVector<ContentVisibilityChange>&)> handler);
    // The manager owns a bar it accepts. Replacing or clearing one hides the
    // previous bar and deletes it from the event loop, so a host may replace a
    // bar from that bar's own signal.
    bool setTabTopBar(TabId tab, QWidget* bar);
    bool setTabBottomBar(TabId tab, QWidget* bar);
    bool setPaneTopBar(PaneId pane, QWidget* bar);
    bool setPaneBottomBar(PaneId pane, QWidget* bar);
    // A text bar on one side of a tab or pane, replacing the bar there;
    // nullopt removes it. False when the owner does not exist.
    bool setTabTextBar(TabId tab, bool top, const std::optional<TextBar>& bar);
    bool setPaneTextBar(PaneId pane, bool top, const std::optional<TextBar>& bar);
    bool setTabTopBarSharing(TabId tab, PaneBarSharing sharing);
    bool setTabBottomBarSharing(TabId tab, PaneBarSharing sharing);
    // Central group headers only. Pinned panels, auto-hide rails and peek
    // headers retain their own controls and drop targets.
    bool setTabBarsVisible(WindowId window, bool visible);
    [[nodiscard]] bool tabBarsVisible(WindowId window) const;
    bool setSideBarsVisible(WindowId window, bool visible);
    [[nodiscard]] bool sideBarsVisible(WindowId window) const;
    bool setToolbarsVisible(WindowId window, bool visible);
    [[nodiscard]] bool toolbarsVisible(WindowId window) const;
    bool setStatusBarVisible(WindowId window, bool visible);
    [[nodiscard]] bool statusBarVisible(WindowId window) const;
    [[nodiscard]] BarVisibility preferredBarVisibility(WindowId window) const;
    [[nodiscard]] BarVisibility barVisibility(WindowId window) const;
    bool setViewMode(WindowId window, ViewMode mode);
    [[nodiscard]] ViewMode viewMode(WindowId window) const;
    bool setZenMode(WindowId window, bool enabled);
    [[nodiscard]] bool zenMode(WindowId window) const;
    [[nodiscard]] WindowViewState windowViewState(WindowId window) const;
    bool setTabIconVisible(TabId tab, bool visible);
    bool setTabColor(TabId tab, QString colorId);
    bool sortTabs(GroupId group, TabSortOrder order);
    // A sticky tab stays at the front of its group's tab bar and survives
    // closing other tabs. Auto-hide rails cannot hold sticky tabs.
    bool setTabSticky(TabId tab, bool sticky);
    [[nodiscard]] bool isTabSticky(TabId tab) const;
    // A vertical tab strip's width (0: the appearance default) and icon mode.
    bool setGroupTabStrip(GroupId group, int width, bool iconsOnly);
    // A name for a tab group (tab strip design 13); empty removes it.
    bool renameGroup(GroupId group, QString name);
    // The group's name, or "Tab group: <its active tab>" without one.
    [[nodiscard]] QString groupDisplayName(GroupId group) const;
    // Tab folders (tab strip design 12). A folder's tabs are adjacent in one
    // tab strip; an empty color ID picks a color automatically.
    FolderId createTabFolder(const QVector<TabId>& tabs, QString name = {}, QString colorId = {});
    bool addTabToFolder(TabId tab, FolderId folder);
    bool removeTabFromFolder(TabId tab);
    bool updateTabFolder(const TabFolderRecord& folder);
    bool ungroupTabFolder(FolderId folder);
    // Closes every tab of the folder, with the usual close approval.
    bool closeTabFolder(FolderId folder);
    // Moves the folder past `steps` items (tabs or folders) of its strip.
    bool moveTabFolder(FolderId folder, int steps);
    bool moveTabFolderToGroup(FolderId folder, GroupId group, int insertionIndex = -1);
    bool moveTabFolderToWindow(FolderId folder, WindowId window);
    WindowId detachTabFolder(FolderId folder, WindowKind kind = WindowKind::Floating);
    bool mergeTabFolders(FolderId source, FolderId target);
    GroupId convertTabFolderToGroup(FolderId folder, Placement placement = Placement::Right);
    // Every tab of `group` joins a new folder at the end of `target`.
    FolderId convertGroupToFolder(GroupId group, GroupId target);
    // The next or previous folder of the same strip, cycling; null alone.
    [[nodiscard]] FolderId adjacentTabFolder(FolderId folder, bool forward) const;
    // The folder's name, or "Tab folder: <its first tab> (N tabs)" without one.
    [[nodiscard]] QString tabFolderDisplayName(FolderId folder) const;
    bool swapGroups(GroupId first, GroupId second);
    bool swapGroupDirection(GroupId group, Placement direction);
    bool mergeGroups(GroupId source, GroupId target, int insertionIndex = -1);
    bool mergeGroupDirection(GroupId group, Placement direction);
    bool moveGroup(GroupId group, GroupId target, Placement placement);
    bool moveGroupToAdjacentGroup(GroupId group, Placement direction);
    bool moveGroupToWindow(GroupId group, WindowId target, Placement placement = Placement::Right);
    bool moveGroupToWindowCycle(GroupId group, bool forward);
    bool moveGroupToEdge(GroupId group, WindowId target, Edge edge, bool pinned);
    WindowId detachGroup(GroupId group, WindowKind kind = WindowKind::Floating);
    bool closeGroup(GroupId group);
    // Hierarchy conversions retain Pane IDs, live content and business objects.
    TabId convertGroupToTab(GroupId group, Placement placement = Placement::Right);
    bool moveGroupIntoTab(GroupId group, TabId targetTab, PaneId targetPane = {}, Placement placement = Placement::Right);
    bool moveTabIntoTab(TabId sourceTab, TabId targetTab, PaneId targetPane = {}, Placement placement = Placement::Right);
    GroupId convertTabToGroup(TabId tab, Placement placement = Placement::Right);
    TabId extractPaneToTab(TabId tab, PaneId pane);
    void showGroupMenu(GroupId group, QPoint globalPosition);
    void showTabFolderMenu(FolderId folder, QPoint globalPosition);
    [[nodiscard]] TabOptions tabOptions(TabId tab) const;
    // The title, size and bar choices a window was created or restored with.
    [[nodiscard]] WindowOptions windowOptions(WindowId window) const;
    PaneId splitPane(TabId tab, PaneId pane, QWidget* content, Placement placement);
    bool closeTab(TabId tab);
    bool renameTab(TabId tab, QString title);
    bool closePane(TabId tab, PaneId pane);
    bool closeTabs(const QVector<TabId>& tabs);
    bool requestCloseWindow(WindowId window);
    // Approve the complete workspace once, then close it atomically. The
    // final-save notification observes every original window and content ID.
    bool requestCloseAllWindows();
    bool moveTab(TabId tab, GroupId group, Placement placement = Placement::Center,
                 int insertionIndex = -1, std::optional<bool> sticky = {}, std::optional<FolderId> folder = {});
    bool moveTabToWindow(TabId tab, WindowId target,
                         Placement placement = Placement::Center);
    bool reorderTab(TabId tab, bool forward);
    bool moveTabToAdjacentGroup(TabId tab, Placement direction);
    bool moveTabToWindowCycle(TabId tab, bool forward);
    bool movePane(TabId sourceTab, PaneId pane, TabId targetTab,
                   PaneId targetPane = {}, Placement placement = Placement::Right);
    bool movePaneToAdjacentTab(TabId tab, PaneId pane, bool forward);
    bool movePaneToAdjacentGroup(TabId tab, PaneId pane, Placement direction);
    bool movePaneToWindow(TabId tab, PaneId pane, WindowId target,
                          Placement placement = Placement::Right);
    bool movePaneToWindowCycle(TabId tab, PaneId pane, bool forward);
    bool swapPanes(TabId tab, PaneId first, PaneId second);
    bool swapPaneDirection(TabId tab, PaneId pane, Placement direction);
    WindowId detachTab(TabId tab, WindowKind kind = WindowKind::Floating);
    bool moveAllTabs(WindowId source, GroupId group,
                     Placement placement = Placement::Center, int insertionIndex = -1, FolderId asFolder = {});
    bool moveTabToEdge(TabId tab, Edge edge, bool pinned = false);
    bool moveTabToEdgeBar(TabId tab, WindowId target, Edge edge, int insertionIndex = -1);
    bool moveAllTabsToEdgeBar(WindowId source, WindowId target, Edge edge, int insertionIndex = -1);
    bool moveAllTabsToEdge(WindowId source, WindowId target, Edge edge, bool pinned = false);
    bool pinGroup(GroupId group, bool pinned);
    bool pinTab(TabId tab, bool pinned);
    bool pinEdge(WindowId window, Edge edge, bool pinned);
    // Each auto-hide tab remembers separate left/right and top/bottom policies.
    // The edge is mandatory; resetting one orientation leaves the other intact.
    // A smaller viewport limits presentation without replacing this request.
    bool setPeekSize(TabId tab, Edge edge, QSize size);
    bool setPeekSizePolicy(TabId tab, Edge edge, const PeekSizePolicy& policy);
    bool resetPeekSize(TabId tab, Edge edge);
    [[nodiscard]] QSize peekSize(TabId tab, Edge edge) const;
    [[nodiscard]] PeekSizePolicy peekSizePolicy(TabId tab, Edge edge) const;
    bool moveGroupToCenter(GroupId group);
    bool promoteWindow(WindowId window);
    bool demoteWindow(WindowId window, WindowId targetWorkbench);
    bool reassignFamily(WindowId window, WindowId targetWorkbench);
    TabId extractPane(TabId tab, PaneId pane, WindowKind kind = WindowKind::Floating);

    void showWindow(WindowId window);
    bool activateWindow(WindowId window);
    // A window's frame position and content size, in either presentation.
    bool moveWindow(WindowId window, QPoint position);
    bool resizeWindow(WindowId window, QSize size);
    [[nodiscard]] bool isWindowMinimized(WindowId window) const;
    [[nodiscard]] bool isWindowMaximized(WindowId window) const;
    bool setWindowTitle(WindowId window, QString title);
    bool activateTab(TabId tab);
    bool focusPane(TabId tab, PaneId pane);
    [[nodiscard]] QWidget* windowWidget(WindowId window) const;
    [[nodiscard]] QWidget* paneWidget(PaneId pane) const;
    [[nodiscard]] const LayoutModel& model() const;
    [[nodiscard]] CommandContext context(WindowId window = {}) const;
    [[nodiscard]] WindowBehavior behavior() const;
    void setBehavior(const WindowBehavior& behavior);
    void setTheme(const Theme& theme);
    [[nodiscard]] Theme theme() const;
    // Resolved sizes for drawing at the application interface zoom. The
    // authored theme above remains unchanged across zoom round trips.
    [[nodiscard]] Theme interfaceTheme() const;
    [[nodiscard]] TabAppearance tabAppearance() const;
    bool setTabAppearance(const TabAppearance& appearance);
    [[nodiscard]] std::optional<TabColorPreset> tabColorPreset(const QString& id) const;
    CommandRegistry& commands();
    bool execute(const QString& commandId, const QVariantMap& args = {}, WindowId window = {});
    bool executeInContext(const QString& commandId, const CommandContext& context);
    void showCommandPalette(WindowId window = {}, const FloatingPanelOptions& options = {});
    void showWindowSelector(WindowId window = {}, const FloatingPanelOptions& options = {});
    void showSettings(WindowId window = {});
    // Restore a chrome strip's natural width, preserving its position and the
    // width preferences of other strips. Sizing policy is unchanged.
    bool resetToolbarWidth(WindowId window, const QString& stripId);
    // Move an existing strip without replacing its content. Row is a saved
    // logical slot or the next slot after the last row; index -1 appends.
    bool moveToolbar(WindowId window, const QString& stripId, ToolbarArea area,
                     int row, int index = -1);
    // Dynamic definitions apply to existing and future windows. IDs must not
    // collide with built-in chrome. Removal releases presentations and their
    // saved preferences; preserve toolbarState explicitly across replacement.
    bool registerToolbar(CommandToolbar toolbar);
    bool updateToolbar(CommandToolbar toolbar); // Same ID; preserves each window's layout.
    bool removeToolbar(const QString& id);
    [[nodiscard]] QVector<CommandToolbar> toolbars() const;
    [[nodiscard]] std::optional<ToolbarState> toolbarState(WindowId window, const QString& id) const;
    bool setToolbarVisible(WindowId window, const QString& id, bool visible);
    bool setToolbarWidth(WindowId window, const QString& id, int width);
    bool setToolbarElastic(WindowId window, const QString& id, bool elastic);
    bool setToolbarItemVisible(WindowId window, const QString& id, const QString& item, bool visible);
    bool setToolbarsLocked(WindowId window, bool locked);
    [[nodiscard]] bool toolbarsLocked(WindowId window) const;
    // Floating windows retain their existing compact chrome policy (no global
    // status bar); status definitions survive conversion to a full window.
    bool registerStatusItem(StatusItem item);
    bool removeStatusItem(const QString& id);
    [[nodiscard]] QVector<StatusItem> statusItems() const;
    [[nodiscard]] QStringList statusItemIds() const;
    bool setStatusItemText(const QString& id, QString text, QString tooltip = {});
    [[nodiscard]] QJsonObject saveLayout() const;
    OperationResult restoreLayout(const QJsonObject& snapshot);
    void setStatus(WindowId window, const QString& text);
    bool setStatusItemVisible(WindowId window, const QString& item, bool visible);
    [[nodiscard]] bool statusItemVisible(WindowId window, const QString& item) const;

signals:
    // External presentations draw a requested text bar, or remove it.
    void textBarRequested(QUuid owner, bool pane, bool top, const std::optional<window_system::TextBar>& bar);
    void commandsChanged();
    void layoutChanged();
    void commandFailed(const QString& message);
    void allWindowsClosed();
    // Emitted before an approved close removes the final window. The layout
    // is still available for the host to persist synchronously.
    void lastWindowAboutToClose();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class QuickWorkspace;
    friend bool offerToolbarMoveChoices(WindowManager* manager, const CommandContext& context);
    [[nodiscard]] bool presented(WindowId window) const;
    friend class WorkspaceWindow;
    friend class DockSurface;
    friend class DragController;
    friend class TabContent;
    struct Private;
    std::unique_ptr<Private> d;
    void refresh(bool preserveDrag = false);
    void refreshModelState();
    void finishRefresh();
    bool activateWithoutViews(TabId tab, PaneId pane);
    void contentFocused(PaneId pane, QWindow* window, bool fromInput = true);
    void contentVisibilityChanged(const QVector<ContentVisibilityChange>& changes);
    Q_SIGNAL void contentVisibilityRequested(bool enabled);
    Q_SIGNAL void hierarchyBarsRequested(const QVector<QPair<TabId, PaneId>>& sources);
    Q_SIGNAL void contextMenuRequested(CommandMenuSurface surface, const CommandContext& context, QPoint global, QObject* source = nullptr);
    // A command run without its arguments, in a presentation without modal
    // pickers: each choice runs the same command in the same context with
    // its arguments added. Its path holds the submenu titles, then its own.
    using CommandChoices = QVector<QPair<QStringList, QVariantMap>>;
    void offerChoices(const CommandContext& context, const QString& command, const CommandChoices& choices);
    Q_SIGNAL void choicesOffered(const window_system::CommandContext& context, const QString& command, const window_system::WindowManager::CommandChoices& choices);
    // A window's status message, its transient message (a pending key chord)
    // or the status items changed; a null window means every window.
    Q_SIGNAL void statusChanged(WindowId window);
    // The command palette and window selector of other presentations.
    Q_SIGNAL void commandPaletteRequested(const window_system::CommandContext& context, const window_system::FloatingPanelOptions& options);
    Q_SIGNAL void windowSelectorRequested(window_system::WindowId window, const window_system::FloatingPanelOptions& options);
    void setTransientStatus(WindowId window, const QString& text);
    // The presentation's dialogs; none in an External presentation without them.
    DialogPresenter* dialogPresenter();
    TabId addTabRecord(WindowId window, const TabOptions& options, GroupId group, int insertionIndex);
    // saveLayout() without the model: window placement, options, toolbars,
    // pane descriptors and profiles of the live (not drag-stable) state.
    QJsonObject saveViewLayout() const;
    void registerWindowCommands();
    void registerTabGroupCommands();
    void registerTabFolderCommands();
    void registerHierarchyCommands();
    bool prepareHierarchyBars(const QVector<QPair<TabId, PaneId>>& tabs);
    void usePerPaneBars(TabId tab);
    void registerCustomChromeCommands();
    // The toolbar layout a window shows: its own for its current kind, or the
    // kind's profile, which the window keeps from then on (External).
    QJsonObject toolbarLayout(WindowId window);
    // A presentation's edit, as the layout before and after it.
    void commitToolbarLayout(WindowId window, const QJsonObject& before, const QJsonObject& after);
    [[nodiscard]] ToolbarEditor* toolbarEditor(WindowId window) const;
    bool applyResult(const OperationResult& result);
    TabContent* ensureTabView(TabId tab);
    void scheduleContentVisibilityNotification();
    void reportPanesHiddenBeforeReparent(const QVector<PaneId>& panes);
    bool approveClose(const QVector<TabId>& tabs);
    bool setPaneBar(PaneId pane, QWidget* bar, bool top);
    bool setTabBar(TabId tab, QWidget* bar, bool top);
    bool setTabBarSharing(TabId tab, PaneBarSharing sharing, bool top);
    QWidget* createContent(const TabOptions& options, PaneId pane);
    bool focusGroup(GroupId group);
    bool navigate(Placement direction, bool panes, const CommandContext& source);
    GroupId adjacentGroup(TabId tab, Placement direction, std::optional<int> anchor = {}) const;
    GroupId adjacentVisibleGroup(GroupId group, Placement direction, bool forMove = false) const;
    PaneId adjacentPane(TabId tab, PaneId pane, Placement direction, std::optional<int> anchor = {}) const;
    WindowId adjacentWindow(WindowId window, bool forward) const;
    void resizeActive(Placement direction, bool panes, const CommandContext& target);
    void focusWindowCycle(bool forward, const QString& scope);
    void cancelPendingShortcut();
    bool dispatchShortcutKey(QKeyEvent* key, WindowId window, QObject* receiver);
    void beginTabDrag(TabId tab, QPoint globalPosition);
    void beginTabFolderDrag(FolderId folder, QPoint globalPosition);
    WindowId detachTabImpl(TabId tab, WindowKind kind, const std::function<void(QWidget*)>& beforeShow, bool preserveDrag = false);
    WindowId detachFolderImpl(FolderId folder, WindowKind kind, const std::function<void(QWidget*)>& beforeShow, bool preserveDrag = false);
    // Gives a window just made from `source`'s tabs its options, then shows it.
    WindowId adoptDetachedWindow(WindowId created, WindowId source, WindowKind kind, TabId activate,
                                 const std::function<void(QWidget*)>& beforeShow, bool preserveDrag);
    void beginWindowDrag(WindowId window, QPoint globalPosition);
    void showTabMenu(TabId tab, QPoint globalPosition);
    void showPaneMenu(TabId tab, PaneId pane, QPoint globalPosition, QObject* content);
    void showWindowMenu(WindowId window, QPoint globalPosition);
    void updateActive(WindowId window, GroupId group, TabId tab);
    bool setBarVisible(WindowId window, WindowBar bar, bool visible);
    void applyWindowViewState(WindowId window);
    void applyWindowViewStates();
    void syncVisibilityKind(WindowId window);
    void reconcileWindowViewState(WindowId window);
    void leaveFocusScopeFor(TabId tab, PaneId pane);
    bool executeResolved(const QString& commandId, CommandContext context, bool requireGroup = false);
    bool validCommandContext(const CommandContext& context) const;
    QMenu* createTabCreationMenu(WindowId window, GroupId group, QWidget* parent);
};

} // namespace window_system
