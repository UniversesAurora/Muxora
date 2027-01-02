// SPDX-License-Identifier: MIT
#include <ranges>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include "button_item.hpp"
#include "content_host.hpp"
#include "content_bars.hpp"
#include "text_bar_item.hpp"
#include "text_edit_menu.hpp"
#include "dock_surface_item.hpp"
#include "tab_content_item.hpp"
#include "popup_menu.hpp"
#include "qml_scene_component.hpp"
#include "tab_drag.hpp"
#include "main_menu.hpp"
#include "chrome/strip_layout.hpp"
#include "caption_buttons.hpp"
#include "strip_host_item.hpp"
#include "status_strip_model.hpp"
#include "command_panel.hpp"
#include "settings_page_model.hpp"
#include "path_item.hpp"
#include "platform/keyboard_cues.hpp"
#include "platform/taskbar_progress.hpp"
#include "platform/window_placement.hpp"
#include "dialog_window.hpp"
#include "commands/command_dialogs.hpp"
#include "window_manager_p.hpp"
#include <glass_ui/context_menu.hpp>
#ifdef Q_OS_WIN
#include "platform/windows/window_frame.hpp"
#endif

#include <QCoreApplication>
#include <QCursor>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPointer>
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QtMath>
#include <algorithm>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace window_system {
namespace {

QVector<MenuItemDescription> windowMenus(WindowManager* manager, WindowId id)
{
    if (!manager) return {};
    const auto* record = manager->model().window(id);
    if (!record) return {};
    return describeApplicationMenu(record->kind == WindowKind::Floating
        ? CommandMenuSurface::FloatingApplication : CommandMenuSurface::Application, manager, id);
}

// Lays the parts of a window out in the frame in which a bar gets another
// height, so that what is below moves along with it.
class LayoutItem final : public QQuickItem {
public:
    LayoutItem(std::function<void()> lay, QQuickItem* parent) : QQuickItem(parent), lay_(std::move(lay)) {}

protected:
    void updatePolish() override { lay_(); }

private:
    std::function<void()> lay_;
};

// A workspace window: the header row above the dock, in a native frame
// without the system caption. Closing asks the manager, which may refuse.
class WorkspaceQuickWindow final : public QQuickWindow {
public:
    WorkspaceQuickWindow(WindowManager& manager, quick::ContentHost& host, quick::ContentBars& bars,
                         quick::TabDrag& drag, WindowId id, const QVector<MenuItemDescription>& menuItems)
        : manager_(manager), host_(host), drag_(drag), id_(id)
    {
        const auto options = manager.windowOptions(id);
        placementTimer_.setSingleShot(true);
        connect(&placementTimer_, &QTimer::timeout, this, [this] { notifyPlacementChanged(); });
        heldRequest_.setSingleShot(true);
        connect(&heldRequest_, &QTimer::timeout, this, [this] {
            releaseUpdateRequests(this);
            requestUpdate();
        });
        connect(this, &QQuickWindow::afterAnimating, this, [this] { resizeDrawn_ = resized_.isValid(); });
        const auto theme = manager.interfaceTheme();
        setFlags(Qt::Window | Qt::WindowMinMaxButtonsHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
        // Joined tab shapes and shoulders meet edges in cusps; they are drawn
        // aliased and rely on multisampling, which is fixed at creation.
        auto surfaceFormat = format();
        surfaceFormat.setSamples(4);
        setFormat(surfaceFormat);
        // The manager's shortcut dispatch finds the window by this.
        setProperty("windowId", id);
        setColor(theme.headerBackground);
        resize(options.size);
        status_ = new quick::StatusStripModel(this);
        dock = new quick::DockSurfaceItem(manager, host, bars, id, contentItem());
        dock->setTabDrag(&drag);
        frameLine_ = new quick::PathItem(contentItem());
        frameLine_->setZ(1);
        frameLine_->setFill(theme.border);
        toolbars_ = new quick::StripHostItem(contentItem());
        toolbars_->setGround(theme.headerBackground);
        toolbars_->setPanels(ToolbarArea::Top, *dock->edgeBar(Edge::Top));
        toolbars_->setPanels(ToolbarArea::Bottom, *dock->edgeBar(Edge::Bottom));
        // Their own menu is that of the panel; these are for where they lie.
        dock->stripItems = [this](Edge edge) -> QVector<MenuItemDescription> {
            if (edge == Edge::Left || edge == Edge::Right) return {};
            MenuItemDescription strip;
            strip.kind = MenuItemDescription::Kind::Submenu;
            strip.id = QStringLiteral("PanelStripMenu");
            strip.action.title = QCoreApplication::translate("WindowSystem", "Toolbar");
            strip.children = describeToolbarMenu(*toolbars_, panelStrip(edge == Edge::Top ? ToolbarArea::Top : ToolbarArea::Bottom), {}, false);
            return {menuSeparator(), strip};
        };
        toolbars_->maximizeRequested = [this] { toggleMaximized(); };
        createCaptionButtons();
        toolbars_->carriesTabs = [this] {
            const auto* record = manager_.model().window(id_);
            return record && record->kind == WindowKind::Floating;
        };
        toolbars_->carryRequested = [this, &drag](QPoint press) { drag.beginWindow(id_, press); };
        toolbars_->triggered = [owner = QPointer<WindowManager>(&manager), id](const QString& command, const QVariantMap& arguments) {
            if (owner) owner->execute(command, arguments, id);
        };
        auto* layout = new LayoutItem([this] {
            placeChildren();
            // This may resize the window, which must not happen amid a frame.
            QMetaObject::invokeMethod(this, [this] { applyMinimum(); }, Qt::QueuedConnection);
        }, contentItem());
        connect(toolbars_, &quick::StripHostItem::insetsChanged, layout, &QQuickItem::polish);
        connect(toolbars_, &quick::StripHostItem::tabsFitChanged, this, [this] { syncDock(); }, Qt::QueuedConnection);
        toolbars_->statusItems = [this] { return statusMenu(); };
        createMenu(menuItems);
        updateCaption();
        toolbars_->windowItems = [this] { return describeContextMenu(CommandMenuSurface::Window, &manager_, manager_.context(id_)); };
        // Beside the strips: what they have in common, then the window's.
        toolbars_->menuRequested = [this](QPoint global, QRect anchor) {
            auto items = describeToolbarAreaMenu(*toolbars_);
            if (const auto window = toolbars_->windowItems(); !window.isEmpty()) items += QVector{menuSeparator()} + window;
            if (!anchor.isEmpty()) dock->showMenu(items, manager_.context(id_), anchor);
            else dock->showMenu(items, manager_.context(id_), global);
        };
        // A minimum the host sets stays a floor under the content's.
        const auto hostMinimum = [this] {
            if (minimumSize() == appliedMinimum_) return;
            hostMinimum_ = minimumSize();
            applyMinimum();
        };
        connect(this, &QWindow::minimumWidthChanged, this, hostMinimum);
        connect(this, &QWindow::minimumHeightChanged, this, hostMinimum);
        // The window the user turns to becomes the manager's current one.
        connect(this, &QWindow::activeChanged, this, [this] {
            if (!isActive() || manager_.context().window == id_) return;
            if (const auto tab = manager_.context(id_).tab; !tab.isNull()) manager_.activateTab(tab);
        });
        connect(this, &QWindow::windowStateChanged, this, [this](Qt::WindowState state) {
            captionButtons_->setExpanded(state == Qt::WindowMaximized || state == Qt::WindowFullScreen);
#ifdef Q_OS_WIN
            // Maximized and full screen have square corners and no border;
            // Qt's emulated full screen is a normal window to Windows.
            applyNativeFrame(this);
#endif
            layoutChildren();
            // Leaving full screen some other way ends the view mode. A change before the view mode began, such as
            // maximizing just before it, ends nothing.
            if (applyingViewState_ || state == Qt::WindowFullScreen || state == Qt::WindowMinimized
                || manager_.viewMode(id_) == ViewMode::Normal) return;
            QTimer::singleShot(0, this, [this] {
                if (manager_.viewMode(id_) != ViewMode::Normal && !(windowStates() & (Qt::WindowFullScreen | Qt::WindowMinimized)))
                    manager_.setViewMode(id_, ViewMode::Normal);
            });
        });
#ifdef Q_OS_WIN
        NativeFrameClient client;
        // Only maximizing (restoring) is a native hit, for the Snap flyout of
        // Windows 11. On the others Windows would show its own tool tips.
        client.captionButtonAt = [this](QPointF position) -> QObject* {
            auto* button = captionButtons_->maximizeButton();
            return button->isVisible() && button->contains(button->mapFromScene(position)) ? button : nullptr;
        };
        client.setCaptionHovered = [this](QObject*, bool hovered, QPointF) { captionButtons_->hoverMaximize(hovered); };
        client.setCaptionPressed = [this](QObject*, std::optional<QPointF> position) {
            if (position) captionButtons_->holdMaximize(*position); else captionButtons_->releaseMaximize();
        };
        client.activateCaption = [this](QObject*) { captionButtons_->clickMaximize(); };
        client.fixedTop = manager.model().isIndependent(id);
        setNativeFrameClient(this, std::move(client));
        applyNativeFrame(this);
#endif
        layoutChildren();
    }
    quick::DockSurfaceItem* dock = nullptr;

    void syncToolbars(const QVector<CommandToolbarDescription>& descriptions, const QJsonObject& layout)
    {
        noteToolbarKind();
        const auto menuId = nameMenu();
        if (buttonStyle_ != manager_.behavior().windowButtonStyle) createCaptionButtons();
        // Floating windows keep their compact chrome, without a status bar.
        toolbars_->setStatus(toolbarKind_ == WindowKind::Workbench ? status_ : nullptr);
        auto hosted = strips_;
        for (auto& strip : hosted) strip.shown = strip.shown && toolbarKind_ == WindowKind::Workbench;
        toolbars_->setHosted(hosted);
        toolbars_->sync(descriptions, layout);
        showStatus();
        menu_->setExcluded(toolbars_->excludedItems(menuId));
        layoutChildren();
    }
    void showStatus()
    {
        toolbars_->showStatus(toolbarKind_ == WindowKind::Workbench && manager_.windowViewState(id_).effective.statusBar);
    }
    void setStrips(const QVector<quick::StripHostItem::HostedStrip>& strips) { strips_ = strips; }
    // Each window kind has its own toolbar layout; promoting or demoting the
    // window leaves the synced one stale until the next sync.
    [[nodiscard]] bool toolbarKindChanged() const
    {
        const auto* record = manager_.model().window(id_);
        return record && record->kind != toolbarKind_;
    }
    void noteToolbarKind() { toolbarKind_ = manager_.model().window(id_)->kind; }
    ToolbarEditor* toolbarEditor() const { return toolbars_; }
    [[nodiscard]] bool toolbarDragging() const { return toolbars_->dragging(); }
    [[nodiscard]] quick::PanelOrigin panelOrigin() const { return toolbars_->panelOrigin(); }
    [[nodiscard]] QRectF commandAnchor() const
    {
        if (const QRectF fromDock = dock->commandAnchor(); !fromDock.isEmpty()) return fromDock;
        if (menu_) if (const QRectF fromMenu = menu_->commandAnchor(); !fromMenu.isEmpty()) return fromMenu;
        if (const QRectF fromTools = toolbars_->commandAnchor(); !fromTools.isEmpty()) return fromTools;
        return glass_ui::keyboardAnchorRect(activeFocusItem(), dock);
    }
    [[nodiscard]] QQuickItem* focusItem() const
    {
        if (menu_ && menu_->hasFocusTarget()) return menu_->focusTarget();
        if (auto* panel = findChild<quick::CommandPanel*>({}, Qt::FindDirectChildrenOnly); panel && panel->holdsFocus())
            return panel->focusBefore();
        return activeFocusItem();
    }
    void setToolbarCommit(std::function<void(const QJsonObject&, const QJsonObject&)> commit)
    {
        toolbars_->committed = std::move(commit);
    }

    // A tab bar alone in the window, at the top or the bottom, is one of the
    // strips and takes the place of the title.
    void syncDock()
    {
        const auto appearance = manager_.tabAppearance();
        const bool joins = appearance.joinToolbars && manager_.windowViewState(id_).effective.toolbars && toolbars_->tabsFit();
        dock->setTitlePlace(joins ? toolbars_->tabPlace() : nullptr);
        dock->sync();
        if (!released_) toolbars_->setTabs(dock->titleTaken(),
            appearance.centralPlacement == TabBarPlacement::Bottom ? ToolbarArea::Bottom : ToolbarArea::Top);
    }

    // Applying the view state: any view mode is full screen, and the header row, which holds the toolbars there, follows
    // the toolbars' visibility.
    // The rectangle to save: the window's own while neither maximized nor
    // full screen, else the last one it had then.
    QRect normalGeometry() const
    {
        // Qt emulates full screen on Windows by moving a normal window, which
        // the system then records as its normal place.
        if (windowStates() & Qt::WindowFullScreen) return fullScreenNormal_;
        if (!(windowStates() & (Qt::WindowMaximized | Qt::WindowMinimized))) return geometry();
#ifdef Q_OS_WIN
        // A window placed and maximized at once is maximized before its
        // move and resize events arrive, so the cache can miss that place.
        if (const auto native = nativeNormalGeometry(this); native.isValid()) return native;
#endif
        return normalGeometry_;
    }
    bool normallyMaximized() const
    {
        return windowStates() & Qt::WindowFullScreen ? bool(normalStates_ & Qt::WindowMaximized)
            : windowStates() & Qt::WindowMinimized ? maximizedBeforeMinimized_ : bool(windowStates() & Qt::WindowMaximized);
    }
    // The window is never smaller than its content and toolbars need, nor than a minimum the host set, and grows when they need more.
    void applyMinimum()
    {
        const auto body = dock->minimumSize();
        const int tools = toolbars_->isVisible() ? toolbars_->topInset() + toolbars_->bottomInset() : 0;
        const auto minimum = QSize(std::max(body.width(), toolbars_->isVisible() ? toolbars_->minimumWidth() : 0), body.height() + tools)
            .expandedTo(hostMinimum_);
        appliedMinimum_ = minimum;
        setMinimumSize(minimum);
    }
    // A new workbench fits the screen it opens on.
    // Restored places were fitted to the whole desktop, and a floating
    // window follows the pointer that tore it off.
    void fitToScreen()
    {
        if (manager_.model().window(id_)->kind != WindowKind::Workbench || !screen()) return;
        const auto original = geometry();
        const auto fitted = normalizeWindowPlacement(original, {screen()->availableGeometry()}, minimumSize());
        if (fitted != original) setGeometry(fitted);
    }
    // Shows the window at a restored place.
    void place(QRect normal, bool maximized)
    {
        setGeometry(normal);
        normalGeometry_ = normal;
        if (maximized) showMaximized(); else showNormal();
        // The host asked for this placement; it needs no notification.
        notifiedPlacement_ = normalGeometry();
        notifiedMaximized_ = normallyMaximized();
    }

    // The active tab before the window's title, and
    // a floating window says so, also in its header.
    void updateCaption()
    {
        const auto* record = manager_.model().window(id_);
        const auto title = manager_.windowCaption(id_);
        if (this->title() != title) setTitle(title);
        toolbars_->setTitle(record && record->kind == WindowKind::Floating ? title : manager_.windowOptions(id_).title);
        const auto* tab = manager_.model().tab(manager_.context(id_).tab);
        status_->setWorkspace(tab ? tab->title : QString(), int(manager_.model().orderedTabs(id_).size()));
    }

    // A theme the host set since the last sync, or another scale or font.
    void followTheme(quint64 revision)
    {
        if (revision == themeRevision_) return;
        themeRevision_ = revision;
        applyTheme(manager_.interfaceTheme());
    }

    void syncStatus(const QString& message, const QString& transient)
    {
        status_->setMessage(message, transient);
        status_->setItems(manager_.statusItems(), manager_.windowOptions(id_).hiddenStatusItems);
    }

    void applyViewState()
    {
        const auto state = manager_.windowViewState(id_);
        toolbars_->showOnlyPanels(!state.effective.toolbars);
        showStatus();
        const bool fullscreen = state.mode != ViewMode::Normal;
        // Once: when it has left full screen some other way, its view mode ends
        // a moment later, and a sync before that must not bring it back.
        if (std::exchange(fullScreenApplied_, fullscreen) == fullscreen || fullscreen == bool(windowStates() & Qt::WindowFullScreen)) return;
        applyingViewState_ = true;
        if (fullscreen) {
            normalStates_ = windowStates() & Qt::WindowMaximized;
            fullScreenNormal_ = normalGeometry();
            showFullScreen();
        } else {
            setWindowStates(normalStates_);
        }
        applyingViewState_ = false;
    }

    // The workspace may go while this window handles an event, as when a
    // dragged divider saves its extent, or during a sync, as when content
    // resizes in a layout pass: Qt and the sync must finish first. Until
    // then the window does nothing.
    bool delivering() const { return delivering_ > 0 || dock->answering(); }
    // A menu that came out of the glass of this window holds on to its items
    // and may not be taken apart in the middle of them.
    ~WorkspaceQuickWindow() override
    {
        qDeleteAll(findChildren<quick::PopupMenu*>());
        qDeleteAll(findChildren<quick::CommandPanel*>());
        delete toolbars_; // It shows what belongs to the dock.
    }

    void release()
    {
        released_ = true;
        placementTimer_.stop();
        // Nothing may reach the manager from here on: neither this window
        // nor the items listening to it.
        disconnect();
        QCoreApplication::removePostedEvents(this, QEvent::MetaCall);
        dock->release();
        hide();
        deleteLater();
    }

protected:
    bool event(QEvent* event) override
    {
        // Its items may refer to the workspace that released it.
        if (released_) return QWindow::event(event);
        // Deletes this window: nothing below may touch it afterwards.
        if (event->type() == QEvent::DeferredDelete) return QQuickWindow::event(event);
        ++delivering_;
        const auto delivered = qScopeGuard([this] { --delivering_; });
        // Quitting closes every top-level window, also one whose window the
        // model already removed before the next sync deletes it.
        if (event->type() == QEvent::Close && manager_.model().window(id_)) {
            // If the manager agrees, the next sync deletes this window.
            event->ignore();
            manager_.requestCloseWindow(id_);
            return true;
        }
        if (event->type() == QEvent::DevicePixelRatioChange) resized_.invalidate();
        if (event->type() == QEvent::Resize) {
            resizeDrawn_ = false;
            resized_.start();
            // On Windows an expose event follows, which draws everything that
            // the layout changes now.
            if (isExposed() && holdUpdateRequests(this)) heldRequest_.start(0);
            layoutChildren();
        }
        if (event->type() == QEvent::FocusIn) followActivePane();
        if (menu_) {
            const QPointer<WorkspaceQuickWindow> self(this);
            const bool handled = menu_->handleWindowEvent(event);
            if (!self || released_ || handled) return true;
        }
        // Also before the first show: a window placed then maximized at
        // once gets no move or resize while it is normal and visible.
        if ((event->type() == QEvent::Resize || event->type() == QEvent::Move)
            && !(windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen | Qt::WindowMinimized)))
            normalGeometry_ = geometry();
        if (event->type() == QEvent::WindowStateChange && (windowStates() & Qt::WindowMinimized))
            maximizedBeforeMinimized_ = static_cast<QWindowStateChangeEvent*>(event)->oldState() & Qt::WindowMaximized;
        if (event->type() == QEvent::Resize || event->type() == QEvent::Move
            || event->type() == QEvent::WindowStateChange || event->type() == QEvent::Show)
            queuePlacementNotification();
        const bool plainEscape = event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape
            && static_cast<QKeyEvent*>(event)->modifiers() == Qt::NoModifier;
        if (plainEscape) {
            // Qt leaves KeyPress accepted when no item has focus; clear it so
            // unhandled Escape falls through to closing an open peek panel.
            event->ignore();
            const QPointer<WorkspaceQuickWindow> self(this);
            const bool handled = QQuickWindow::event(event);
            if (self && !released_ && !event->isAccepted() && dock && dock->closePeekOnEscape()) {
                event->accept();
                return true;
            }
            return handled;
        }
        return QQuickWindow::event(event);
    }
    // Qt draws in here and waits for the display to show it. That keeps the
    // content at the window's size, but each size should only take one frame.
    void exposeEvent(QExposeEvent* event) override
    {
        if (heldRequest_.isActive()) {
            heldRequest_.stop();
            releaseUpdateRequests(this);
        }
        // Windows asks again for what is on screen since the resize, right
        // after it. Any later event has another reason and draws.
        const bool again = resizeDrawn_ && resized_.isValid() && !resized_.hasExpired(100);
        if (resizeDrawn_) resized_.invalidate();
        resizeDrawn_ = false;
        if (again && isExposed()) return;
        QQuickWindow::exposeEvent(event);
    }
#ifdef Q_OS_WIN
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override
    {
        if (handleNativeFrame(this, message, result)) return true;
        return QQuickWindow::nativeEvent(type, message, result);
    }
#endif

private:
    // Coming forward, a window returns the keyboard to the page that had it.
    // Its active tab may have changed meanwhile; the page follows the model.
    void followActivePane()
    {
        auto* item = contentItem();
        while (item->isFocusScope() && item->scopedFocusItem()) item = item->scopedFocusItem();
        const auto focused = host_.paneForItem(item), active = manager_.context(id_).pane;
        if (!focused.isNull() && focused != active) host_.focus(active, Qt::ActiveWindowFocusReason);
    }
    int delivering_ = 0;
    QElapsedTimer resized_;    // Since the last resize, until Windows asked again.
    bool resizeDrawn_ = false; // A frame was drawn since then.
    QTimer heldRequest_;       // Lets update requests go if no expose event came.
    bool released_ = false;
    // Once a move, resize or state change has come to rest, tell the host if
    // the placement it saves changed. Everything that shows the layout listens
    // as well and would draw again for each step of a drag.
    void queuePlacementNotification()
    {
        if (isVisible()) placementTimer_.start(50);
    }
    void notifyPlacementChanged()
    {
        if (!isVisible() || !manager_.model().window(id_)) return;
        // A carried window may rest on its way; publish where it lands.
        if (drag_.isActive()) { placementTimer_.start(50); return; }
        const auto placement = normalGeometry();
        const bool maximized = normallyMaximized();
        if (placement == notifiedPlacement_ && maximized == notifiedMaximized_) return;
        notifiedPlacement_ = placement;
        notifiedMaximized_ = maximized;
        emit manager_.layoutChanged();
    }
    void toggleMaximized() { windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen) ? showNormal() : showMaximized(); }
    void createCaptionButtons()
    {
        buttonStyle_ = manager_.behavior().windowButtonStyle;
        captionButtons_ = quick::CaptionButtons::create(buttonStyle_, manager_.interfaceTheme(), toolbars_);
        captionButtons_->setExpanded(windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen));
        connect(captionButtons_, &quick::CaptionButtons::minimizeRequested, this, [this] { showMinimized(); });
        connect(captionButtons_, &quick::CaptionButtons::maximizeRequested, this, [this] { toggleMaximized(); });
        connect(captionButtons_, &quick::CaptionButtons::closeRequested, this, [this] { close(); });
        toolbars_->setCaptionButtons(captionButtons_);
    }
    void createMenu(const QVector<MenuItemDescription>& items)
    {
        const QPointer<WindowManager> owner(&manager_);
        menu_ = new quick::MainMenu(*this, [owner, id = id_] { return windowMenus(owner, id); });
        menu_->setItems(items);
        nameMenu();
        connect(&manager_, &WindowManager::commandsChanged, menu_, &quick::MainMenu::requestCatalogRefresh);
        connect(&manager_, &WindowManager::layoutChanged, menu_, &quick::MainMenu::requestRefresh);
        connect(menu_, &quick::MainMenu::triggered, menu_, [owner, id = id_](const MenuItemDescription& item) {
            if (!owner) return;
            auto context = owner->context(id);
            context.args = item.arguments;
            owner->executeInContext(item.commandId, context);
        });
    }

    // Each kind of window arranges its menu on its own.
    QString nameMenu()
    {
        const auto id = manager_.model().window(id_)->kind == WindowKind::Floating ? QStringLiteral("floating-menu") : QStringLiteral("menu");
        toolbars_->setMenu(id, *menu_);
        return id;
    }

    // The strips lie around the dock.
    void layoutChildren()
    {
        placeChildren();
        applyMinimum();
    }

    void placeChildren()
    {
        // Inside the native frame a normal window keeps a border line along
        // its top; an expanded or carried window has none.
        const bool framed = !(windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen))
            && manager_.viewMode(id_) == ViewMode::Normal;
        const int inset = framed ? 1 : 0;
        frameLine_->setVisible(framed);
        if (framed) {
            frameLine_->setSize(QSizeF(width(), inset));
            QPainterPath line;
            line.addRect(QRectF(0, 0, width(), inset));
            frameLine_->setPath(line);
        }
        toolbars_->setPosition({0, qreal(inset)});
        toolbars_->setSize({qreal(width()), std::max(0.0, qreal(height() - inset))});
        const int top = toolbars_->topInset(), bottom = toolbars_->bottomInset();
        dock->setPosition(QPointF(0, inset + top));
        dock->setSize(QSizeF(width(), std::max(0, height() - inset - top - bottom)));
    }

    // The status items in a submenu, each with whether it shows.
    QVector<MenuItemDescription> statusMenu() const
    {
        QVector<QPair<QString, QString>> entries{
            {QStringLiteral("message"), QCoreApplication::translate("WindowSystem", "Status message")},
            {QStringLiteral("workspace"), QCoreApplication::translate("WindowSystem", "Workspace information")}};
        for (const auto& item : manager_.statusItems()) {
            auto title = item.text;
            if (title.isEmpty() && !item.command.isEmpty())
                if (const auto* command = manager_.commands().find(item.command)) title = command->title;
            entries.append({item.id, title.isEmpty() ? item.id : title});
        }
        QVector<MenuItemDescription> result;
        for (const auto& [id, title] : entries) {
            const bool visible = manager_.statusItemVisible(id_, id);
            MenuItemDescription entry;
            entry.id = QStringLiteral("StatusItemToggle/") + id;
            entry.commandId = QStringLiteral("window.statusItem.setVisible");
            entry.action.title = title;
            entry.action.checkable = true;
            entry.action.checked = visible;
            entry.arguments = {{"item", id}, {"visible", !visible}};
            result.append(std::move(entry));
        }
        MenuItemDescription items;
        items.kind = MenuItemDescription::Kind::Submenu;
        items.id = QStringLiteral("StatusItemsMenu");
        items.action.title = QCoreApplication::translate("WindowSystem", "Items shown");
        items.children = std::move(result);
        return {items};
    }
    void applyTheme(const Theme& theme)
    {
        const QPointer<WorkspaceQuickWindow> self(this);
        setColor(theme.headerBackground);
        if (!self) return;
        toolbars_->setGround(theme.headerBackground);
        captionButtons_->setTheme(theme);
        dock->setTheme(theme);
        frameLine_->setFill(theme.border);
        layoutChildren();
    }
    WindowManager& manager_;
    quick::ContentHost& host_;
    quick::TabDrag& drag_;
    quint64 themeRevision_ = 0;
    WindowId id_;
    quick::CaptionButtons* captionButtons_;
    WindowButtonStyle buttonStyle_;
    quick::StripHostItem* toolbars_;
    WindowKind toolbarKind_ = WindowKind::Workbench;
    QVector<quick::StripHostItem::HostedStrip> strips_;
    quick::StatusStripModel* status_;
    quick::PathItem* frameLine_ = nullptr;
    // The minimum the host set, and the one applyMinimum() last set.
    QSize hostMinimum_, appliedMinimum_;
    quick::MainMenu* menu_ = nullptr;
    Qt::WindowStates normalStates_;
    bool applyingViewState_ = false;
    bool fullScreenApplied_ = false;
    QRect normalGeometry_;
    bool maximizedBeforeMinimized_ = false;
    QTimer placementTimer_;
    QRect notifiedPlacement_;
    // The normal place the window had when its view mode made it full screen.
    QRect fullScreenNormal_;
    bool notifiedMaximized_ = false;
};

} // namespace

struct QuickWorkspace::Private final : WindowPresenter {
    Private(QuickWorkspace& workspace, WindowManager& owner)
        : owner(workspace), manager(owner), drag(owner, [this](WindowId id) -> quick::DockSurfaceItem* {
              const auto window = windows.value(id);
              return window ? window->dock : nullptr;
          }, [&workspace](WindowId id) -> QQuickWindow* {
              const QPointer<QuickWorkspace> self(&workspace);
              workspace.sync();
              return self ? self->window(id) : nullptr;
          }) {}
    QuickWorkspace& owner;
    WindowManager& manager;
    quick::ContentHost host;
    quick::ContentBars bars;
    QVector<StripRequest> strips;
    QHash<WindowId, QPointer<WorkspaceQuickWindow>> windows;
    QPointer<quick::CommandPanel> showPanel(WindowId id, const FloatingPanelOptions& options, quick::CommandPanel::Setup setup)
    {
        const auto window = windows.value(id);
        if (!setup.fallbackFocus) {
            setup.fallbackFocus = [this, id] {
                if (auto* item = host.item(manager.context(id).pane); item && item->isVisible() && item->isEnabled())
                    item->forceActiveFocus(Qt::PopupFocusReason);
            };
        }
        QPointer panel = new quick::CommandPanel(window, options, std::move(setup), window ? window->panelOrigin() : quick::PanelOrigin{});
        panel->open();
        return panel;
    }
    // Includes windows awaiting deleteLater after removal from the model.
    QSet<WorkspaceQuickWindow*> ownedWindows;
    quick::TabDrag drag;
    QSet<PaneId> panes;
    bool syncPending = false;
    bool projecting = false;
    bool syncAfterProjection = false;
    PaneId focusedPane;
    QPointer<QQuickWindow> focusedWindow;
    std::unique_ptr<quick::QuickDialogs> dialogs;
    std::optional<quint64> lookRevision; // The theme the controls have.

    // A minimized window comes back in the state it had, maximized or full
    // screen.
    void showWindow(WindowId id) override
    {
        auto* window = windows.value(id).data();
        if (!window) return;
        if (window->windowStates() & Qt::WindowMinimized) window->setWindowStates(window->windowStates() & ~Qt::WindowMinimized);
        // Not show(), which is showNormal() and would restore a maximized
        // window.
        window->setVisible(true);
        window->raise();
        window->requestActivate();
    }
    bool isWindowMinimized(WindowId id) const override
    {
        const auto* window = windows.value(id).data();
        return !window || !window->isVisible() || (window->windowStates() & Qt::WindowMinimized);
    }
    // A restored window not built yet reports the placement it will get, so
    // that a save right after restoring keeps it.
    QRect normalGeometry(WindowId id) const override
    {
        const auto* window = windows.value(id).data();
        return window ? window->normalGeometry() : placements.value(id).first;
    }
    bool isWindowMaximized(WindowId id) const override
    {
        const auto* window = windows.value(id).data();
        return window ? window->normallyMaximized() : placements.value(id).second;
    }
    void restorePlacement(WindowId id, QRect normal, bool maximized) override
    {
        if (auto* window = windows.value(id).data()) window->place(normal, maximized);
        else placements.insert(id, {normal, maximized});
    }
    // As QWidget::move() and resize(): the frame's position, the content's size.
    bool moveWindow(WindowId id, QPoint position) override
    {
        auto* window = windows.value(id).data();
        if (window) window->setFramePosition(position);
        return window;
    }
    bool resizeWindow(WindowId id, QSize size) override
    {
        auto* window = windows.value(id).data();
        if (window) window->resize(size);
        return window;
    }
    bool setWindowState(WindowId id, Qt::WindowState state) override
    {
        auto* window = windows.value(id).data();
        if (!window) return false;
        if (state == Qt::WindowMinimized) window->showMinimized();
        else if (state == Qt::WindowMaximized) window->showMaximized();
        else window->showNormal();
        return true;
    }
    QVariantMap focusContextKeys(WindowId id) const override
    {
        const auto* window = windows.value(id).data();
        auto* focus = window ? window->focusItem() : nullptr;
        if (!focus) return {};
        QVariantMap keys{{QStringLiteral("textInputFocus"),
                          quick::textEditorFor(focus) == focus && !focus->property("readOnly").toBool()}};
        QVector<QVariantMap> declared; // From the focused item outwards.
        for (auto* item = focus; item; item = item->parentItem())
            if (const auto value = item->property("windowSystemContextKeys"); value.isValid()) declared.append(value.toMap());
        for (const auto& map : std::views::reverse(declared)) keys.insert(map);
        return keys;
    }
    bool capturesKey(WindowId id, const QKeyEvent& event) const override
    {
        const auto* window = windows.value(id).data();
        if (!window) return false;
        const bool plainEscape = event.key() == Qt::Key_Escape && event.modifiers() == Qt::NoModifier;
        if (plainEscape && (window->dock->takesEscape() || window->toolbarDragging())) return true;
        auto* focus = window->activeFocusItem();
        if (plainEscape && focus && focus->property("clearable").toBool()) return true;
        const QKeyCombination pressed(event.modifiers() & ~Qt::KeypadModifier, Qt::Key(event.key()));
        for (auto* item = focus; item; item = item->parentItem()) {
            const auto value = item->property("windowSystemKeyCapture");
            if (!value.isValid()) continue;
            if (value.metaType().id() == QMetaType::Bool) {
                if (value.toBool()) return true;
                continue;
            }
            for (const auto& text : value.toStringList()) {
                const QKeySequence sequence = QKeySequence::fromString(text, QKeySequence::PortableText);
                if (sequence.count() == 1 && sequence[0] == pressed) return true;
            }
        }
        return false;
    }
    QHash<GroupId, QRect> groupRects(WindowId id) const override
    {
        const auto* window = windows.value(id).data();
        return window ? window->dock->groupRects() : QHash<GroupId, QRect>{};
    }
    QHash<PaneId, QRect> paneRects(TabId tab) const override
    {
        const auto* group = manager.model().group(manager.model().groupForTab(tab));
        const auto* window = group ? windows.value(group->windowId).data() : nullptr;
        const auto* page = window ? window->dock->existingPage(tab) : nullptr;
        return page ? page->paneRects() : QHash<PaneId, QRect>{};
    }
    bool prepareRestoredContent(const QHash<PaneId, TabOptions>& restored) override
    {
        discardRestoredContent();
        // Without a factory no pane gets content, restored or not.
        if (!host.hasFactory()) return true;
        const QPointer<QuickWorkspace> self(&owner);
        const auto state = manager.model().stateId();
        for (auto it = restored.cbegin(); it != restored.cend(); ++it) {
            if (host.item(it.key()) && manager.d->matchesDescriptor(it.key(), it.value())) {
                retained.insert(it.key());
                continue;
            }
            const QPointer<QQuickItem> item = host.make(it.key(), it.value());
            // A factory that destroys the workspace fails the restore; the
            // destructor released what was prepared.
            if (!self) { delete item.data(); return false; }
            if (!item || item->property("windowSystemManaged").toBool()) { discardRestoredContent(); return false; }
            if (manager.model().stateId() != state) {
                discardRestoredContent();
                delete item.data();
                return false;
            }
            prepared.insert(it.key(), item);
        }
        return true;
    }
    void commitRestoredContent() override
    {
        const QPointer<QuickWorkspace> self(&owner);
        bars.clear();
        if (!self) return;
        const auto removed = panes - retained;
        panes = std::exchange(retained, {});
        for (const auto pane : removed) {
            host.remove(pane);
            if (!self) return;
        }
        for (auto it = prepared.cbegin(); it != prepared.cend(); ++it) {
            const auto& item = it.value();
            const bool adopted = item && host.adopt(it.key(), item);
            if (!self) return;
            if (adopted) panes.insert(it.key());
            else delete item.data();
        }
        prepared.clear();
        owner.requestSync();
    }
    void discardRestoredContent()
    {
        retained.clear();
        for (const auto& item : std::exchange(prepared, {})) delete item.data();
    }
    void revealTab(TabId tab) override
    {
        // Only a tab in the sidebar when activated; one moved there later
        // stays collapsed. The panel holds the tab's page, which the next
        // sync builds, so that sync opens it.
        const auto* group = manager.model().group(manager.model().groupForTab(tab));
        revealing = group && group->location == GroupLocation::AutoHide ? tab : TabId{};
        if (!revealing.isNull()) owner.requestSync();
    }
    void syncTaskbarProgress(WindowId id)
    {
        auto* window = windows.value(id).data();
        if (!window || manager.model().isIndependent(id)) return;
        QVector<PaneActivity> activities;
        for (const auto tab : manager.model().orderedTabs(id)) {
            for (const auto pane : manager.model().panes(tab))
                activities.append(manager.paneActivity(pane));
        }
        setWindowTaskbarProgress(window, combineTaskbarProgress(activities));
    }
    // Restored places of windows not built yet.
    QHash<WindowId, std::pair<QRect, bool>> placements;
    // Content made for a restore that has not committed yet.
    QHash<PaneId, QPointer<QQuickItem>> prepared;
    QSet<PaneId> retained;
    // A sidebar tab whose panel the next sync opens.
    TabId revealing;
};

QuickWorkspace::QuickWorkspace(WindowManager& manager, QObject* parent)
    : QObject(parent), d(std::make_unique<Private>(*this, manager))
{
    // The manager asks this drag about the layout.
    manager.d->drag = &d->drag;
    d->drag.setCheckpoint([this] {
        const auto& state = *d->manager.d;
        // A window the drag empties closes; it comes back where it was.
        QHash<WindowId, std::pair<QRect, bool>> places;
        for (const auto id : state.model.windowOrder()) places.insert(id, {d->normalGeometry(id), d->isWindowMaximized(id)});
        return quick::TabDrag::Snapshot{d->manager.saveLayout(),
            [this, owner = QPointer<WindowManager>(&d->manager), model = state.model, options = state.options,
             visibility = state.windowVisibility, kinds = state.visibilityKinds, places] {
                if (!owner) return;
                owner->d->model = model; owner->d->options = options;
                owner->d->windowVisibility = visibility; owner->d->visibilityKinds = kinds;
                for (auto it = places.cbegin(); it != places.cend(); ++it)
                    if (!d->windows.value(it.key()) && it->first.isValid()) d->restorePlacement(it.key(), it->first, it->second);
                owner->refresh();
            }};
    });
    connect(&d->host, &quick::ContentHost::paneFocused, this, [this](PaneId pane, QWindow* window) {
        // Reparenting a page can temporarily focus its old sibling. The
        // model's active pane remains authoritative during projection.
        if (!d->projecting) d->manager.contentFocused(pane, window);
    });
    const auto visibility = [this](bool enabled) {
        if (!enabled) { d->host.setVisibilityHandler({}); return; }
        d->host.setVisibilityHandler([this](const QVector<ContentVisibilityChange>& changes) {
            d->manager.contentVisibilityChanged(changes);
        });
    };
    connect(&manager, &WindowManager::contentVisibilityRequested, this, visibility);
    manager.setPresenter(d.get());
    connect(&manager, &WindowManager::commandPaletteRequested, this, [this](const CommandContext& context, const FloatingPanelOptions& options) {
        const QPointer<WindowManager> owner(&d->manager);
        quick::CommandPanel::Setup setup;
        setup.name = QStringLiteral("CommandPalette");
        setup.title = QCoreApplication::translate("WindowSystem", "Command palette");
        setup.placeholder = QCoreApplication::translate("WindowSystem", "Type a command name, category, or ID…");
        setup.emptyText = QCoreApplication::translate("WindowSystem", "No matching commands");
        setup.rows = [owner, context](const QString& query) { return owner ? commandPaletteRows(owner, context, query) : QVector<PanelRow>{}; };
        setup.acceptable = [owner, context](const QString& id) { return owner && canRunFromPalette(owner, id, context); };
        setup.accepted = [owner, context](const QString& id) {
            if (!owner) return;
            const bool executed = owner->executeInContext(id, context);
            if (!executed && owner && owner->model().window(context.window))
                owner->setStatus(context.window, QCoreApplication::translate("WindowSystem", "Command was not executed: %1").arg(id));
        };
        d->showPanel(context.window, options, std::move(setup));
    });
    connect(&manager, &WindowManager::windowSelectorRequested, this, [this](WindowId source, const FloatingPanelOptions& options) {
        const QPointer<WindowManager> owner(&d->manager);
        quick::CommandPanel::Setup setup;
        setup.name = QStringLiteral("WindowSelector");
        setup.title = QCoreApplication::translate("WindowSystem", "Switch window");
        setup.placeholder = QCoreApplication::translate("WindowSystem", "Search windows, owners, or window types…");
        setup.emptyText = QCoreApplication::translate("WindowSystem", "No matching windows");
        setup.initial = source.toString(QUuid::WithoutBraces);
        setup.rows = [owner](const QString& query) { return owner ? windowSelectorRows(owner, query) : QVector<PanelRow>{}; };
        setup.acceptable = [owner](const QString& id) { return owner && owner->model().window(WindowId(id)); };
        setup.accepted = [owner](const QString& id) { if (owner) owner->activateWindow(WindowId(id)); };
        const auto panel = d->showPanel(source, options, std::move(setup));
        if (!panel) return;
        // Windows opened or closed meanwhile appear in the list.
        connect(&d->manager, &WindowManager::layoutChanged, panel, &quick::CommandPanel::refresh);
    });
    connect(&manager, &WindowManager::statusChanged, this, [this](WindowId changed) {
        for (auto it = d->windows.cbegin(); it != d->windows.cend(); ++it)
            if (it.value() && (changed.isNull() || it.key() == changed))
                it.value()->syncStatus(d->manager.d->statusMessages.value(it.key()),
                                       d->manager.d->transientStatus.value(it.key()));
    });
    connect(&manager, &WindowManager::paneActivityChanged, this, [this](PaneId pane) {
        const auto& model = d->manager.model();
        if (const auto* group = model.group(model.groupForTab(model.tabForPane(pane)))) {
            d->syncTaskbarProgress(group->windowId);
            return;
        }
        for (const auto id : d->windows.keys())
            d->syncTaskbarProgress(id);
    });
    d->dialogs = std::make_unique<quick::QuickDialogs>(this, [this](WindowId window) -> QWindow* { return d->windows.value(window); });
    manager.d->dialogPresenter = d->dialogs.get();
    manager.d->nameInPlace = [this](WindowId window, QUuid item) {
        const auto view = d->windows.value(window);
        return view && view->dock->nameInPlace(item);
    };
    manager.d->toolbarEditors = [this](WindowId window) -> ToolbarEditor* {
        const auto view = d->windows.value(window);
        if (!view) return nullptr;
        // Switch layouts at once, so an edit right after promoting or
        // demoting lands in the new kind's layout. Describe the toolbars
        // again: only a workbench has the workspace strip.
        if (view->toolbarKindChanged()) {
            view->noteToolbarKind(); // First: commands ask for the state of toolbars while they are described.
            const auto toolbars = describeCommandToolbars(&d->manager, window);
            if (!view) return nullptr;
            view->syncToolbars(toolbars, d->manager.toolbarLayout(window));
        }
        return view->toolbarEditor();
    };
    // Choices for a command run without arguments: picking one runs it again
    // with the choice's arguments.
    connect(&manager, &WindowManager::choicesOffered, this,
        [this](const CommandContext& context, const QString& command, const WindowManager::CommandChoices& choices) {
            const auto view = d->windows.value(context.window);
            if (!view) return;
            QVector<MenuItemDescription> items;
            for (const auto& [path, arguments] : choices) {
                auto* level = &items;
                for (int depth = 0; depth + 1 < path.size(); ++depth) {
                    auto found = std::find_if(level->begin(), level->end(), [&](const auto& item) {
                        return item.kind == MenuItemDescription::Kind::Submenu && item.action.title == path.at(depth);
                    });
                    if (found == level->end()) {
                        MenuItemDescription submenu;
                        submenu.kind = MenuItemDescription::Kind::Submenu;
                        submenu.id = path.mid(0, depth + 1).join(QLatin1Char('/'));
                        submenu.action.title = path.at(depth);
                        level->append(std::move(submenu));
                        found = level->end() - 1;
                    }
                    level = &found->children;
                }
                MenuItemDescription item;
                item.id = path.join(QLatin1Char('/'));
                item.commandId = command;
                item.action.title = path.constLast();
                item.arguments = arguments;
                level->append(std::move(item));
            }
            const QRectF anchor = view->commandAnchor();
            if (!anchor.isEmpty()) view->dock->showMenu(items, context, anchor.toRect());
            else view->dock->showMenu(items, context, view->dock->globalRect().center());
        });
    connect(&manager, &WindowManager::contextMenuRequested, this,
        [this](CommandMenuSurface surface, const CommandContext& context, QPoint global, QObject* source, QRect anchor) {
            if (const auto window = d->windows.value(context.window); window && d->manager.validCommandContext(context))
                window->dock->showContextMenu(surface, context, global, nullptr, qobject_cast<QQuickItem*>(source), anchor);
        });
    // Model changes often come from a strip's own input handler; rebuilding
    // there would replace the strip under it. One sync per event-loop turn.
    connect(&manager, &WindowManager::layoutChanged, this, &QuickWorkspace::requestSync);
    connect(&manager, &WindowManager::tabTitleChanged, this, &QuickWorkspace::requestSync);
    connect(&manager, &WindowManager::tabSymbolChanged, this, &QuickWorkspace::requestSync);
    connect(&manager, &WindowManager::commandsChanged, this, &QuickWorkspace::requestSync);
    connect(&d->bars, &quick::ContentBars::changed, this, &QuickWorkspace::requestSync);
    connect(&d->host, &quick::ContentHost::minimumChanged, this, &QuickWorkspace::requestSync);
    connect(&manager, &WindowManager::hierarchyBarsRequested, this, [this](const QVector<QPair<TabId, PaneId>>& sources) {
        const QPointer<QuickWorkspace> self(this);
        const bool outerProjection = std::exchange(d->projecting, true);
        d->bars.transferToPanes(sources);
        if (self && !outerProjection) finishProjection();
    });
    connect(&manager, &WindowManager::textBarRequested, this,
        [this](QUuid owner, bool pane, bool top, const std::optional<TextBar>& bar) {
            auto* item = bar ? new quick::TextBarItem(*bar, d->manager.interfaceTheme()) : nullptr;
            if (!(pane ? setPaneBar(owner, item, top) : setTabBar(owner, item, top))) delete item;
        });
    // Text bars follow theme and interface font changes, which the manager
    // publishes with its layouts.
    connect(&manager, &WindowManager::layoutChanged, this, [this] {
        for (auto* item : d->bars.findChildren<quick::TextBarItem*>()) item->setTheme(d->manager.interfaceTheme());
    });
    sync();
}

QQmlEngine& QuickWorkspace::engine() { return quick::sceneEngine(); }

QuickWorkspace::~QuickWorkspace()
{
    d->manager.d->toolbarEditors = {};
    d->manager.d->nameInPlace = {};
    d->manager.d->dialogPresenter = nullptr;
    d->dialogs.reset();
    d->host.setVisibilityHandler({});
    d->manager.setPresenter(nullptr);
    d->discardRestoredContent();
    d->drag.cancel();
    d->manager.d->drag = &d->manager.d->noDrag;
    const auto windows = std::exchange(d->ownedWindows, {});
    for (auto* window : windows) {
        if (window->delivering() || d->projecting) window->release();
        else delete window;
    }
}

void QuickWorkspace::setContentFactory(ContentFactory factory)
{
    d->host.setFactory([this, factory = std::move(factory)](const TabOptions& options, PaneId pane) -> QQuickItem* {
        if (isInternalSettingsContentType(options.contentType)) return quick::createSettingsContent(d->manager, options, pane);
        return factory ? factory(options, pane) : nullptr;
    });
}

void QuickWorkspace::addStrip(StripRequest strip)
{
    Q_ASSERT(d->windows.isEmpty());
    d->strips.append(std::move(strip));
}

bool QuickWorkspace::setTabBar(TabId tab, QQuickItem* bar, bool top)
{
    if (!d->manager.model().tab(tab)) return false;
    return d->bars.setTab(tab, bar, top);
}

bool QuickWorkspace::setPaneBar(PaneId pane, QQuickItem* bar, bool top)
{
    if (d->manager.model().tabForPane(pane).isNull()) return false;
    return d->bars.setPane(pane, bar, top);
}

bool QuickWorkspace::pick(WindowId window, PickRequest request)
{
    if (!this->window(window)) return false;
    quick::CommandPanel::Setup setup;
    setup.name = std::move(request.name);
    setup.title = setup.heading = std::move(request.title);
    setup.placeholder = std::move(request.placeholder);
    setup.emptyText = QCoreApplication::translate("WindowSystem", "No matches");
    setup.bestFirst = bool(request.typed);
    setup.rows = [items = std::move(request.items), typed = std::move(request.typed)](const QString& query) {
        const auto row = [](const PickRequest::Item& item) { return PanelRow{item.id, item.title, item.detail, {}, {}, true, item.symbol}; };
        QVector<PanelRow> rows;
        for (const auto& item : items)
            if (matchesPanelSearch(item.title + QLatin1Char(' ') + item.detail, query)) rows.append(row(item));
        if (const auto own = typed ? typed(query) : std::nullopt) {
            rows.removeIf([&](const PanelRow& other) { return other.id == own->item.id; });
            rows.insert(own->first ? 0 : rows.size(), row(own->item));
        }
        return rows;
    };
    setup.accepted = std::move(request.picked);
    emit d->manager.userAsked(setup.title);
    d->showPanel(window, {}, std::move(setup));
    return true;
}

ContentSettingsPage QuickWorkspace::createContentSettingsPage(PaneId pane, ContentSettingsOptions options)
{
    return quick::createContentSettingsContent(d->manager, pane, std::move(options));
}
QQuickWindow* QuickWorkspace::window(WindowId window) const { return d->windows.value(window); }
void QuickWorkspace::letThrough(QQuickWindow& window)
{
    const auto apply = [&window] {
        auto format = window.requestedFormat();
        if (format.hasAlpha()) return;
        format.setAlphaBufferSize(8);
        const bool visible = window.isVisible(), active = window.isActive();
        const auto states = window.windowStates();
        window.destroy(); // Windows settles this when it makes the window.
        window.setFormat(format);
        if (!visible) return;
        window.setWindowStates(states);
        window.setVisible(true);
        if (active) window.requestActivate();
    };
    // Its items may be in the middle of something that came from the window.
    if (window.isVisible()) QMetaObject::invokeMethod(&window, apply, Qt::QueuedConnection);
    else apply();
}

QQuickItem* QuickWorkspace::content(PaneId pane) const { return d->host.item(pane); }

std::optional<bool> QuickWorkspace::canEditFocusedText(WindowId window, const QString& action) const
{
    const auto* view = d->windows.value(window).data();
    auto* editor = quick::textEditorFor(view ? view->focusItem() : nullptr);
    if (!editor) return std::nullopt;
    for (const auto& item : quick::describeTextEditMenu(editor))
        if (item.kind == MenuItemDescription::Kind::TextEdit && item.commandId == action)
            return item.action.enabled;
    return false;
}

bool QuickWorkspace::editFocusedText(WindowId window, const QString& action)
{
    const auto* view = d->windows.value(window).data();
    auto* editor = quick::textEditorFor(view ? view->focusItem() : nullptr);
    if (!editor || !canEditFocusedText(window, action).value_or(false)) return false;
    quick::executeTextEditAction(editor, action);
    return true;
}

void QuickWorkspace::requestSync()
{
    if (d->projecting) { d->syncAfterProjection = true; return; }
    if (std::exchange(d->syncPending, true)) return;
    QMetaObject::invokeMethod(this, &QuickWorkspace::sync, Qt::QueuedConnection);
}

void QuickWorkspace::finishProjection()
{
    d->projecting = false;
    if (std::exchange(d->syncAfterProjection, false)) requestSync();
}

void QuickWorkspace::sync()
{
    d->syncPending = false;
    if (d->projecting) { d->syncAfterProjection = true; return; }
    if (std::exchange(d->lookRevision, d->manager.d->themeRevision) != d->manager.d->themeRevision)
        quick::setControlLook(d->manager.interfaceTheme());
    const QPointer<QuickWorkspace> self(this);
    d->projecting = true;
    const auto previous = d->host.item(d->manager.context().pane);
    const bool hadContentFocus = previous && previous->window()
        && !d->host.paneForItem(previous->window()->activeFocusItem()).isNull();
    const QPointer<QQuickItem> transferredFocus(d->bars.takeTransferredFocus());
    const QPointer<QQuickItem> previousBarFocus(transferredFocus ? transferredFocus.data()
        : qobject_cast<QQuickItem*>(QGuiApplication::focusObject()));
    const auto previousBarPane = d->bars.paneForItem(d->manager.model(), previousBarFocus);
    const auto& model = d->manager.model();
    d->bars.prune(model);
    if (!self) return;
    // Content first, so groups mount it when they build their pages.
    QSet<PaneId> live;
    for (auto it = model.tabs().cbegin(); it != model.tabs().cend(); ++it)
        for (const auto pane : model.panes(it.key())) {
            live.insert(pane);
            if (!d->panes.contains(pane)) {
                const bool created = d->host.create(pane, d->manager.paneOptions(pane));
                if (!self) return;
                if (created) d->panes.insert(pane);
            }
        }
    // Park cross-window content before either surface detaches its old page.
    // Otherwise mount() sees an already windowless item and misses the hidden
    // notification that must precede transferring the native input context.
    for (const auto pane : std::as_const(d->panes)) {
        const auto content = d->host.item(pane);
        const auto* group = model.group(model.groupForTab(model.tabForPane(pane)));
        if (content && content->window() && group && content->window() != d->windows.value(group->windowId)) {
            d->host.unmount(pane);
            if (!self) return; // A host may release the workspace in this notification.
        }
    }
    for (auto it = d->windows.begin(); it != d->windows.end();) {
        if (model.window(it.key())) { ++it; continue; }
        // A drag can empty a window while that window delivers its event.
        if (it.value()) { it.value()->hide(); it.value()->deleteLater(); }
        it = d->windows.erase(it);
    }
    for (const auto id : model.windowOrder()) {
        const auto toolbars = describeCommandToolbars(&d->manager, id);
        if (!self) return;
        if (!model.window(id)) continue;
        auto& window = d->windows[id];
        const bool creating = !window;
        if (!window) {
            // Queries can call host code. Resolve before constructing a native
            // window, then recheck the workspace and model before using them.
            const auto menus = windowMenus(&d->manager, id);
            if (!self) return;
            if (!model.window(id)) continue;
            window = new WorkspaceQuickWindow(d->manager, d->host, d->bars, d->drag, id, menus);
            connect(window->dock, &quick::DockSurfaceItem::kindsClosed, this, &QuickWorkspace::requestSync);
            connect(window->dock, &quick::DockSurfaceItem::paneMenuRequested, this,
                [this](TabId tab, PaneId pane, QPoint global, QQuickItem* source, QRect anchor) {
                    d->manager.showPaneMenu(tab, pane, global, source, anchor);
                });
            d->ownedWindows.insert(window);
            connect(window, &QObject::destroyed, this, [this, retired = window.data()] { d->ownedWindows.remove(retired); });
            connect(window, &QQuickWindow::activeFocusItemChanged, this, [this, observed = QPointer<QQuickWindow>(window)] {
                if (d->projecting || !observed) return;
                const auto pane = d->bars.paneForItem(d->manager.model(), observed->activeFocusItem());
                if (!pane.isNull()) d->manager.contentFocused(pane, observed);
            });
            window->setToolbarCommit([this, id](const QJsonObject& before, const QJsonObject& after) {
                d->manager.commitToolbarLayout(id, before, after);
            });
            QVector<quick::StripHostItem::HostedStrip> strips;
            for (const auto& strip : std::as_const(d->strips)) strips.append({strip.id, strip.title, strip.area, [create = strip.create, id] { return create(id); }, strip.shown});
            window->setStrips(strips);
            window->syncToolbars(toolbars, d->manager.toolbarLayout(id));
            if (!self) return;
            window->syncStatus(d->manager.d->statusMessages.value(id),
                               d->manager.d->transientStatus.value(id));
            if (!model.window(id)) continue;
        }
        if (!creating) window->syncToolbars(toolbars, d->manager.toolbarLayout(id));
        if (!self) return;
        const auto placement = creating ? d->placements.take(id) : std::pair<QRect, bool>{};
        window->syncDock();
        if (!self) return; // Content resized in the layout may release the workspace.
        window->followTheme(d->manager.d->themeRevision);
        if (!self) return;
        window->applyMinimum();
        if (!self) return;
        // With its minimum known, and before the view state: a window full
        // screen from the start returns to the fitted rectangle.
        if (creating && !placement.first.isValid()) window->fitToScreen();
        window->updateCaption();
        window->applyViewState();
        // A new window shows once its groups are laid out, as a widget window
        // shows its laid-out children. Showing renders the first frame at once
        // on some platforms; before the groups exist it would be a layout in
        // progress, which later changes would then animate away from.
        if (creating && window) {
            if (placement.first.isValid()) window->place(placement.first, placement.second);
            // Not show(), which is showNormal(): a view mode may have made
            // the window full screen already.
            else if (!model.isIndependent(id)) window->setVisible(true);
        }
        d->syncTaskbarProgress(id);
    }
    for (auto it = d->panes.begin(); it != d->panes.end();) {
        if (live.contains(*it)) { ++it; continue; }
        d->host.remove(*it);
        it = d->panes.erase(it);
    }
    if (const auto tab = std::exchange(d->revealing, {}); !tab.isNull()) {
        const auto* group = model.group(model.groupForTab(tab));
        const auto window = group && group->location == GroupLocation::AutoHide ? d->windows.value(group->windowId) : nullptr;
        if (window && window->dock->peekTab() != tab) {
            window->dock->showPeek(group->id, tab);
            if (!self) return;
        }
    }
    finishProjection();
    const auto pane = d->manager.context().pane;
    const auto content = d->host.item(pane);
    if (!content || !content->window() || !content->isVisible()) return;
    // A press on the "+" may also close a panel: the menu has the keys, and
    // the pane gets them after it.
    if (const auto view = d->windows.value(d->manager.context().window); view && view->dock->showsKinds()) return;
    const QPointer<QQuickWindow> window(content->window());
    // Commands select a pane; plain layout updates keep a toolbar/menu's
    // focus. A cross-window move restores the pane's surviving editor.
    const bool restoreBar = previousBarFocus && previousBarPane == pane && previousBarFocus->isVisible()
        && previousBarFocus->window() == window;
    // A tab bar that had the focus may be gone, which leaves it nowhere.
    const bool lost = !window->contentItem()->scopedFocusItem();
    if (pane != d->focusedPane || window != d->focusedWindow || hadContentFocus || !previousBarPane.isNull() || lost) {
        d->focusedPane = pane;
        d->focusedWindow = window;
        if (restoreBar) previousBarFocus->forceActiveFocus(); else d->host.focus(pane);
        if (!self || !window) return;
    }
    auto focused = d->host.paneForItem(window->activeFocusItem());
    if (focused.isNull()) focused = d->bars.paneForItem(model, window->activeFocusItem());
    if (focused == pane) d->manager.contentFocused(focused, window, false);
}

} // namespace window_system
