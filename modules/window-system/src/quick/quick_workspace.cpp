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
#include "menu_bar_overflow.hpp"
#include "tab_drag.hpp"
#include "window_chrome_item.hpp"
#include "caption_buttons.hpp"
#include "command_strip_host_item.hpp"
#include "status_bar_item.hpp"
#include "command_panel.hpp"
#include "settings_page_model.hpp"
#include "path_item.hpp"
#include "platform/keyboard_cues.hpp"
#include "platform/window_placement.hpp"
#include "dialog_window.hpp"
#include "commands/command_dialogs.hpp"
#include "window_manager_p.hpp"
#ifdef Q_OS_WIN
#include "platform/windows/window_frame.hpp"
#endif

#include <QCoreApplication>
#include <QCursor>
#include <QElapsedTimer>
#include <QGuiApplication>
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
        chrome_ = new quick::WindowChromeItem(theme, contentItem());
        status_ = new quick::StatusBarItem(contentItem());
        status_->setTheme(theme);
        updateCaption();
        chrome_->maximizeRequested = [this] { windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen) ? showNormal() : showMaximized(); };
        chrome_->carriesTabs = [this] {
            const auto* record = manager_.model().window(id_);
            return record && record->kind == WindowKind::Floating;
        };
        chrome_->carryRequested = [this, &drag](QPoint press) { drag.beginWindow(id_, press); };
        dock = new quick::DockSurfaceItem(manager, host, bars, id, contentItem());
        dock->setTabDrag(&drag);
        frameLine_ = new quick::PathItem(contentItem());
        frameLine_->setZ(1);
        frameLine_->setFill(theme.border);
        toolbars_ = new quick::CommandStripHostItem(contentItem());
        toolbars_->maximizeRequested = chrome_->maximizeRequested;
        createCaptionButtons();
        chrome_->roomForTabsChanged = [this] { QMetaObject::invokeMethod(this, [this] { if (!released_) syncDock(); }, Qt::QueuedConnection); };
        chrome_->lineHeightChanged = [this] { toolbars_->setLineHeight(QStringLiteral("title"), chrome_->lineHeight()); };
        toolbars_->carriesTabs = chrome_->carriesTabs;
        toolbars_->carryRequested = chrome_->carryRequested;
        toolbars_->triggered = [owner = QPointer<WindowManager>(&manager), id](const QString& command, const QVariantMap& arguments) {
            if (owner) owner->execute(command, arguments, id);
        };
        auto* layout = new LayoutItem([this] {
            placeChildren();
            // This may resize the window, which must not happen amid a frame.
            QMetaObject::invokeMethod(this, [this] { applyMinimum(); }, Qt::QueuedConnection);
        }, contentItem());
        for (auto* bar : {static_cast<QQuickItem*>(toolbars_), toolbars_->bottomArea(), static_cast<QQuickItem*>(status_)})
            connect(bar, &QQuickItem::implicitHeightChanged, layout, &QQuickItem::polish);
        status_->triggered = [owner = QPointer<WindowManager>(&manager), id](const QString& item, const QString& command) {
            if (!owner || !owner->model().window(id)) return;
            // Only an item still defined with that command acts.
            const auto items = owner->statusItems();
            if (std::any_of(items.cbegin(), items.cend(), [&](const auto& entry) { return entry.id == item && entry.command == command; }))
                owner->execute(command, {}, id);
        };
        status_->menuRequested = [this](QPoint global) { dock->showMenu(statusMenu(), manager_.context(id_), global); };
        createMenus(theme, menuItems);
        // The header's menu: the toolbar area's, then the window's.
        chrome_->menuRequested = [this](QPoint global) {
            auto items = describeToolbarAreaMenu(*toolbars_);
            const auto context = manager_.context(id_);
            const auto window = describeContextMenu(CommandMenuSurface::Window, &manager_, context);
            if (!window.isEmpty()) {
                MenuItemDescription separator;
                separator.kind = MenuItemDescription::Kind::Separator;
                items.append(std::move(separator));
                items += window;
            }
            dock->showMenu(items, context, global);
        };
        toolbars_->menuRequested = chrome_->menuRequested;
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
        toolbarKind_ = manager_.model().window(id_)->kind;
        const auto menuId = setMenuContent();
        if (buttonStyle_ != manager_.behavior().windowButtonStyle) createCaptionButtons();
        toolbars_->sync(descriptions, layout, manager_.interfaceTheme(), manager_.behavior().hideToolbarOptionsWhenLocked);
        menus_->setExcludedRoots(toolbars_->excludedItems(menuId));
        layoutChildren();
    }
    // Each window kind has its own toolbar layout; promoting or demoting the
    // window leaves the synced one stale until the next sync.
    [[nodiscard]] bool toolbarKindChanged() const
    {
        const auto* record = manager_.model().window(id_);
        return record && record->kind != toolbarKind_;
    }
    ToolbarEditor* toolbarEditor() const { return toolbars_; }
    void setToolbarCommit(std::function<void(const QJsonObject&, const QJsonObject&)> commit)
    {
        toolbars_->committed = std::move(commit);
    }

    // With a single tab bar at the top, that takes the place of the title.
    void syncDock()
    {
        const auto title = toolbars_->toolbarState(QStringLiteral("title"));
        const bool shown = manager_.windowViewState(id_).effective.toolbars && title && title->visible;
        dock->setTitlePlace(shown && chrome_->hasRoomForTabs() ? chrome_->tabPlace() : nullptr);
        dock->sync();
        if (!released_) chrome_->setTabsShown(dock->titleTaken());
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
    // The window is never smaller than its content, toolbars and status bar
    // need, nor than a minimum the host set, and grows when they need more.
    void applyMinimum()
    {
        const auto body = dock->minimumSize();
        const int tools = toolbars_->isVisible() ? qCeil(toolbars_->implicitHeight() + toolbars_->bottomArea()->implicitHeight()) : 0;
        const int status = status_->isVisible() ? qCeil(status_->implicitHeight()) : 0;
        const auto minimum = QSize(std::max(body.width(), toolbars_->isVisible() ? toolbars_->minimumWidth() : 0), body.height() + tools + status)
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
        chrome_->setTitle(record && record->kind == WindowKind::Floating ? title : manager_.windowOptions(id_).title);
        if (menus_) menus_->setPresentation(manager_.interfaceTheme());
        const auto* tab = manager_.model().tab(manager_.context(id_).tab);
        status_->setWorkspace(tab ? tab->title : QString(), int(manager_.model().orderedTabs(id_).size()));
    }

    // A theme the host set since the last sync, including one that changes
    // only metrics, which the menus' presentation does not report.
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
        // Floating windows keep their compact chrome, without a status bar.
        const auto* record = manager_.model().window(id_);
        const bool status = state.effective.statusBar && record && record->kind == WindowKind::Workbench;
        const bool changed = toolbars_->isVisible() != state.effective.toolbars || status_->isVisible() != status;
        toolbars_->setVisible(state.effective.toolbars);
        toolbars_->bottomArea()->setVisible(state.effective.toolbars);
        status_->setVisible(status);
        if (changed) layoutChildren();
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
        // Qt posts font and DPR changes to QWindows. Invalidate header and
        // status bar metrics at that boundary, without filtering every
        // application input event.
        if (event->type() == QEvent::ApplicationFontChange || event->type() == QEvent::DevicePixelRatioChange) {
            QCoreApplication::sendEvent(chrome_, event);
            QCoreApplication::sendEvent(status_, event);
        }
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
        // As Windows menus: access keys show while Alt is held, and in a menu
        // opened with it (keyboardCuesAlwaysShown() shows them always).
        if ((event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)
            && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Alt && !static_cast<QKeyEvent*>(event)->isAutoRepeat()) {
            altHeld_ = event->type() == QEvent::KeyPress;
            if (altHeld_) keyboardMenu_ = true;
            updateMnemonics();
        }
        switch (event->type()) {
        case QEvent::KeyPress: case QEvent::KeyRelease: case QEvent::ShortcutOverride:
        case QEvent::MouseButtonPress: case QEvent::WindowDeactivate: case QEvent::Hide: {
            const QPointer<WorkspaceQuickWindow> self(this);
            const bool handled = menus_ && menus_->overflow()->handleWindowEvent(event);
            if (!self || released_ || handled) return true;
            break;
        }
        default: break;
        }
        if (event->type() == QEvent::WindowDeactivate) {
            altHeld_ = false;
            if (!menus_ || !menus_->isOpen()) keyboardMenu_ = false;
            updateMnemonics();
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
    void createCaptionButtons()
    {
        buttonStyle_ = manager_.behavior().windowButtonStyle;
        captionButtons_ = quick::CaptionButtons::create(buttonStyle_, manager_.interfaceTheme(), toolbars_);
        captionButtons_->setExpanded(windowStates() & (Qt::WindowMaximized | Qt::WindowFullScreen));
        connect(captionButtons_, &quick::CaptionButtons::minimizeRequested, this, [this] { showMinimized(); });
        connect(captionButtons_, &quick::CaptionButtons::maximizeRequested, this, [this] { chrome_->maximizeRequested(); });
        connect(captionButtons_, &quick::CaptionButtons::closeRequested, this, [this] { close(); });
        toolbars_->setCaptionButtons(captionButtons_);
    }
    void createMenus(const Theme& theme, const QVector<MenuItemDescription>& menuItems)
    {
        menus_ = new quick::PopupMenu(theme, this);
        menuBar_ = menus_->createMenuBar(contentItem(), menuItems);
        connect(menus_->overflow(), &quick::MenuBarOverflow::keyboardModeChanged, this, [this] { updateMnemonics(); });
        setMenuContent();
        toolbars_->setContent(QStringLiteral("title"), QCoreApplication::translate("WindowSystem", "Window title"),
            chrome_, {true, true, 96, true}, StripSizing::Elastic);
        const QPointer<WindowManager> owner(&manager_);
        menus_->setRefreshHandler([owner, id = id_] { return windowMenus(owner, id); });
        connect(&manager_, &WindowManager::commandsChanged, menus_, &quick::PopupMenu::requestCatalogRefresh);
        connect(&manager_, &WindowManager::layoutChanged, menus_, &quick::PopupMenu::requestRefresh);
        // The menus follow the interface font on their own and may still hold
        // the theme from before a zoom; the window takes the manager's.
        connect(menus_, &quick::PopupMenu::presentationChanged, chrome_, [this] { applyTheme(manager_.interfaceTheme()); }, Qt::QueuedConnection);
        // A menu opened from the keyboard underlines access keys until it closes.
        connect(menus_, &quick::PopupMenu::closed, this, [this] {
            keyboardMenu_ = false;
            altHeld_ = QGuiApplication::queryKeyboardModifiers() & Qt::AltModifier;
            updateMnemonics();
        });
        connect(menus_, &quick::PopupMenu::contextMenuRequested, dock, [this](QPoint global) {
            dock->showContextMenu(CommandMenuSurface::Group, manager_.context(id_), global);
        });
        connect(menus_, &quick::PopupMenu::triggered, menus_, [owner, id = id_](const MenuItemDescription& item) {
            if (!owner) return;
            auto context = owner->context(id);
            context.args = item.arguments;
            owner->executeInContext(item.commandId, context);
        });
    }

    // The menu strip's ID follows the window kind; its items are the roots.
    QString setMenuContent()
    {
        const auto* record = manager_.model().window(id_);
        Q_ASSERT(record);
        const auto menuId = record->kind == WindowKind::Floating ? QStringLiteral("floating-menu") : QStringLiteral("menu");
        toolbars_->setContent(menuId, QCoreApplication::translate("WindowSystem", "Menu"), menuBar_, {true, true, 24},
            StripSizing::Content, [menus = QPointer<quick::PopupMenu>(menus_)] { return menus ? menus->menuBarItems() : QVector<MenuItemDescription>{}; },
            true);
        return menuId;
    }

    void updateMnemonics()
    {
        if (!menus_) return;
        if (!altHeld_ && !menus_->isOpen()) keyboardMenu_ = false;
        menus_->setMnemonicsShown(keyboardCuesAlwaysShown() || altHeld_ || keyboardMenu_ || menus_->overflow()->keyboardItem());
    }

    // The column: toolbars, the dock, the bottom toolbars, then the status
    // bar along the window's bottom edge.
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
        const int top = toolbars_->isVisible() ? qCeil(toolbars_->implicitHeight()) : 0;
        const int bottom = toolbars_->bottomArea()->isVisible() ? qCeil(toolbars_->bottomArea()->implicitHeight()) : 0;
        const int status = status_->isVisible() ? qCeil(status_->implicitHeight()) : 0;
        toolbars_->setPosition({0, qreal(inset)});
        toolbars_->setSize({qreal(width()), qreal(top)});
        toolbars_->bottomArea()->setPosition({0, qreal(height() - status - bottom)});
        status_->setPosition({0, qreal(height() - status)});
        status_->setSize({qreal(width()), qreal(status)});
        dock->setPosition(QPointF(0, inset + top));
        dock->setSize(QSizeF(width(), std::max(0, height() - inset - top - bottom - status)));
    }

    // Each status entry with whether it shows.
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
        return result;
    }
    void applyTheme(const Theme& theme)
    {
        const QPointer<WorkspaceQuickWindow> self(this);
        setColor(theme.headerBackground);
        if (!self) return;
        chrome_->setTheme(theme);
        captionButtons_->setTheme(theme);
        status_->setTheme(theme);
        dock->setTheme(theme);
        frameLine_->setFill(theme.border);
        layoutChildren();
    }
    WindowManager& manager_;
    quick::ContentHost& host_;
    quick::TabDrag& drag_;
    quint64 themeRevision_ = 0;
    WindowId id_;
    quick::WindowChromeItem* chrome_;
    quick::CaptionButtons* captionButtons_;
    WindowButtonStyle buttonStyle_;
    quick::CommandStripHostItem* toolbars_;
    WindowKind toolbarKind_ = WindowKind::Workbench;
    quick::StatusBarItem* status_;
    quick::PathItem* frameLine_ = nullptr;
    bool altHeld_ = false;
    // The minimum the host set, and the one applyMinimum() last set.
    QSize hostMinimum_, appliedMinimum_;
    bool keyboardMenu_ = false;
    quick::PopupMenu* menus_ = nullptr;
    QPointer<QQuickItem> menuBar_;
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
    QHash<WindowId, QPointer<WorkspaceQuickWindow>> windows;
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
        auto* focus = window ? window->activeFocusItem() : nullptr;
        if (!focus) return {};
        QVariantMap keys{{QStringLiteral("textInputFocus"),
                          quick::textEditorFor(focus) == focus && !focus->property("readOnly").toBool()}};
        QVector<QVariantMap> declared; // From the focused item outwards.
        for (auto* item = focus; item; item = item->parentItem())
            if (const auto value = item->property("windowSystemContextKeys"); value.isValid()) declared.append(value.toMap());
        for (const auto& map : std::views::reverse(declared)) keys.insert(map);
        return keys;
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
        new quick::CommandPanel(d->windows.value(context.window), options, std::move(setup));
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
        auto* panel = new quick::CommandPanel(d->windows.value(source), options, std::move(setup));
        // Windows opened or closed meanwhile appear in the list.
        connect(&d->manager, &WindowManager::layoutChanged, panel, &quick::CommandPanel::refresh);
    });
    connect(&manager, &WindowManager::statusChanged, this, [this](WindowId changed) {
        for (auto it = d->windows.cbegin(); it != d->windows.cend(); ++it)
            if (it.value() && (changed.isNull() || it.key() == changed))
                it.value()->syncStatus(d->manager.d->statusMessages.value(it.key(), QCoreApplication::translate("WindowSystem", "Ready")),
                                       d->manager.d->transientStatus.value(it.key()));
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
            view->dock->showMenu(items, context, QCursor::pos());
        });
    connect(&manager, &WindowManager::contextMenuRequested, this,
        [this](CommandMenuSurface surface, const CommandContext& context, QPoint global, QObject* source) {
            if (const auto window = d->windows.value(context.window); window && d->manager.validCommandContext(context))
                window->dock->showContextMenu(surface, context, global, nullptr, qobject_cast<QQuickItem*>(source));
        });
    // Model changes often come from a strip's own input handler; rebuilding
    // there would replace the strip under it. One sync per event-loop turn.
    connect(&manager, &WindowManager::layoutChanged, this, &QuickWorkspace::requestSync);
    connect(&manager, &WindowManager::tabTitleChanged, this, &QuickWorkspace::requestSync);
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
    QQuickWindow* owner = this->window(window);
    if (!owner) return false;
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
    new quick::CommandPanel(owner, {}, std::move(setup));
    return true;
}
QQuickWindow* QuickWorkspace::window(WindowId window) const { return d->windows.value(window); }
QQuickItem* QuickWorkspace::content(PaneId pane) const { return d->host.item(pane); }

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
            connect(window->dock, &quick::DockSurfaceItem::paneMenuRequested, this,
                [this](TabId tab, PaneId pane, QPoint global, QQuickItem* source) { d->manager.showPaneMenu(tab, pane, global, source); });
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
            window->syncToolbars(toolbars, d->manager.toolbarLayout(id));
            if (!self) return;
            window->syncStatus(d->manager.d->statusMessages.value(id, QCoreApplication::translate("WindowSystem", "Ready")),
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
            // Opening the panel activates its tab again, which asks to
            // reveal it again. Left pending, a later sync would reopen the
            // panel after something else closed it.
            if (d->revealing == tab) d->revealing = TabId();
        }
    }
    finishProjection();
    const auto pane = d->manager.context().pane;
    const auto content = d->host.item(pane);
    if (!content || !content->window() || !content->isVisible()) return;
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
