// SPDX-License-Identifier: MIT
#include "tab_drag.hpp"
#include "popup_menu.hpp"
#include "dock_surface_item.hpp"
#include "group_item.hpp"
#include "rail_item.hpp"
#include "window_chrome_item.hpp"
#include "platform/window_order.hpp"
#ifdef Q_OS_WIN
#include "platform/windows/window_frame.hpp"
#endif
#include <window_system/window_manager.hpp>

#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QWheelEvent>
#include <QTimer>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace window_system::quick {

namespace {
// The real primary button, which only real input holds.
bool buttonHeld()
{
#ifdef Q_OS_WIN
    return GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000;
#else
    return false;
#endif
}

// Above every other window, without taking the focus.
void bringToFront(QWindow& window)
{
#ifdef Q_OS_WIN
    SetWindowPos(reinterpret_cast<HWND>(window.winId()), HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#else
    window.raise();
#endif
}
} // namespace

TabDrag::TabDrag(WindowManager& manager, SurfaceLookup surfaces, Realize realize, QObject* parent)
    : QObject(parent), manager_(manager), surfaces_(std::move(surfaces)), realize_(std::move(realize))
{
    // The target comes forward and the carried window stays above it.
    revealTimer_.setSingleShot(true);
    connect(&revealTimer_, &QTimer::timeout, this, [this] {
        auto* surface = surfaces_(revealCandidate_);
        auto* target = surface ? surface->window() : nullptr;
        if (!active_ || !target || target->visibility() == QWindow::Minimized) return;
        bringToFront(*target);
        revealedWindow_ = revealCandidate_;
        if (moving_) bringToFront(*moving_);
        update(lastGlobal_);
    });
}

TabDrag::~TabDrag() { if (active_) stop(); }

void TabDrag::beginTab(WindowId window, GroupId group, TabId tab, QPoint global)
{
    const auto* record = manager_.model().window(window);
    if (active_ || !record || !manager_.model().tab(tab)) return;
    // The only tab of a floating window takes that along.
    if (record->kind == WindowKind::Floating && !manager_.model().isIndependent(window) && manager_.model().orderedTabs(window).size() == 1)
        return beginWindow(window, global);
    tab_ = tab; folder_ = FolderId();
    sourceWindow_ = window; sourceGroup_ = group; sourceRail_.reset();
    detached_ = false; movingWindow_ = WindowId(); moving_ = nullptr;
    track(global);
}

void TabDrag::beginRailTab(WindowId window, Edge edge, TabId tab, const DragStart& start)
{
    auto* surface = surfaces_(window);
    auto* rail = surface ? surface->rail(edge) : nullptr;
    if (active_ || !rail || !manager_.model().tab(tab)) return;
    tab_ = tab; folder_ = FolderId();
    sourceWindow_ = window; sourceGroup_ = manager_.model().groupForTab(tab); sourceRail_ = edge;
    sourceIndex_ = int(manager_.model().autoHiddenTabs(window, edge).indexOf(tab));
    detached_ = false; movingWindow_ = WindowId(); moving_ = nullptr;
    grab_ = start.anchor;
    rail->setDraggedTab(tab);
    // Its own place stays open; otherwise the next button would slide into it
    // and count as passed.
    surface->showRailInsertion(edge, sourceIndex_, surface->railExtent(edge, {tab}));
    track(start.currentGlobal);
}

void TabDrag::beginFolder(WindowId window, GroupId group, FolderId folder, QPoint global)
{
    if (active_ || !manager_.model().folder(folder)) return;
    tab_ = TabId(); folder_ = folder;
    sourceWindow_ = window; sourceGroup_ = group; sourceRail_.reset();
    detached_ = false; movingWindow_ = WindowId(); moving_ = nullptr;
    track(global);
}

// The window keeps its place under the pointer, or a maximized one
// restores under it.
void TabDrag::beginWindow(WindowId window, QPoint pressGlobal)
{
    const auto* record = manager_.model().window(window);
    auto* surface = surfaces_(window);
    auto* quickWindow = surface ? surface->window() : nullptr;
    if (active_ || !record || record->kind != WindowKind::Floating || manager_.model().isIndependent(window) || !quickWindow) return;
    tab_ = TabId(); folder_ = FolderId();
    sourceWindow_ = window; sourceGroup_ = GroupId(); sourceIndex_ = -1; sourceRail_.reset();
    detached_ = true; movingWindow_ = window; moving_ = quickWindow;
    grab_ = {};
    originalPosition_ = quickWindow->position();
    originalMaximized_ = quickWindow->windowStates() & Qt::WindowMaximized;
    originalNormal_ = {};
#ifdef Q_OS_WIN
    if (originalMaximized_) originalNormal_ = nativeNormalGeometry(quickWindow);
#endif
    offset_ = pressGlobal - quickWindow->position();
    if (originalMaximized_) {
        quickWindow->showNormal();
        offset_ = QPoint(quickWindow->width() / 2, WindowChromeItem::rowHeight() / 2);
    }
    quickWindow->setMouseGrabEnabled(true);
    takeCarriedPicture();
    track(pressGlobal);
    queueSystemMove();
}

void TabDrag::track(QPoint global)
{
    active_ = true; target_ = {};
    realInput_ = buttonHeld();
    qApp->installEventFilter(this);
    QGuiApplication::setOverrideCursor(Qt::ClosedHandCursor);
    update(global);
}

// Entered on the next event-loop turn, outside the handler of the press or
// move that started it.
void TabDrag::queueSystemMove()
{
    QTimer::singleShot(0, this, [this, generation = moveGeneration_] {
        if (generation == moveGeneration_) enterSystemMove();
    });
}

void TabDrag::enterSystemMove()
{
    if (!active_ || !detached_ || !moving_ || systemMoving_ || leavingSystemMove_ || !realInput_ || !buttonHeld()) return;
    // The loop keeps the window where it is relative to the pointer, which
    // may have moved on since the last event.
    moving_->setPosition(QCursor::pos() - offset_);
    moving_->setMouseGrabEnabled(false);
    movingHandle_ = quintptr(moving_->winId());
    qApp->installNativeEventFilter(this);
    systemMoving_ = moving_->startSystemMove();
    if (systemMoving_) return;
    qApp->removeNativeEventFilter(this);
    moving_->setMouseGrabEnabled(true);
}

// The system checks for losing the capture after a message returns, so the loop ends by a release once it holds the capture.
// Windows enters the loop before it takes the capture, so the release is
// retried as the loop reports.
void TabDrag::leaveSystemMove()
{
    leavingSystemMove_ = true;
    releaseSystemMove();
}

void TabDrag::releaseSystemMove()
{
#ifdef Q_OS_WIN
    QTimer::singleShot(0, this, [this, generation = moveGeneration_] {
        if (generation == moveGeneration_ && leavingSystemMove_ && GetCapture() == reinterpret_cast<HWND>(movingHandle_))
            ReleaseCapture();
    });
#endif
}

void TabDrag::systemMoveEnded(quint64 generation)
{
    if (generation != moveGeneration_ || !active_) return;
    systemMoving_ = false;
    qApp->removeNativeEventFilter(this);
    const bool handingBack = std::exchange(leavingSystemMove_, false);
    if (!buttonHeld()) return finish(QCursor::pos());
    // Still held: over a strip the drag takes the mouse back; otherwise
    // Escape ended the loop.
    if (!handingBack) return cancel();
    if (moving_) moving_->setMouseGrabEnabled(true);
    update(QCursor::pos());
    // A move made while the capture changed hands reaches no window; read
    // the pointer again once it has settled.
    queueUpdate();
}

bool TabDrag::nativeEventFilter(const QByteArray&, void* message, qintptr*)
{
#ifdef Q_OS_WIN
    const auto* msg = static_cast<const MSG*>(message);
    if (!systemMoving_ || quintptr(msg->hwnd) != movingHandle_) return false;
    if (leavingSystemMove_) {
        if (msg->message == WM_ENTERSIZEMOVE || msg->message == WM_MOVING || msg->message == WM_MOVE) releaseSystemMove();
    }
    if (leavingSystemMove_ && msg->message != WM_EXITSIZEMOVE) return false;
    if (msg->message == WM_MOVING || msg->message == WM_MOVE) {
        // Targets and their presentation change outside the system's handler.
        queueUpdate();
    } else if (msg->message == WM_EXITSIZEMOVE) {
        QTimer::singleShot(0, this, [this, generation = moveGeneration_] { systemMoveEnded(generation); });
    }
#else
    Q_UNUSED(message);
#endif
    return false;
}

void TabDrag::layoutMoved(const QWindow* window)
{
    if (!active_ || window == moving_.data()) return;
    layoutMoved_ = true;
    queueUpdate();
}

void TabDrag::queueUpdate()
{
    if (std::exchange(updateQueued_, true)) return;
    QTimer::singleShot(0, this, [this, generation = moveGeneration_] {
        updateQueued_ = false;
        if (generation != moveGeneration_ || !active_) return;
        // Guides placed for the old layout no longer hold the pointer.
        if (std::exchange(layoutMoved_, false)) target_ = {};
        update(realInput_ ? QCursor::pos() : lastGlobal_);
    });
}

void TabDrag::selectTarget()
{
    if (!active_ || chooser_) return;
    // A tab still on its rail tears out first.
    const QPointer<TabDrag> self(this);
    if (!detached_ && !detach(lastGlobal_)) { if (self) cancel(); return; }
    QVector<MenuItemDescription> items;
    for (const auto id : manager_.model().windowOrder()) {
        if (id == movingWindow_) continue;
        MenuItemDescription item;
        item.id = item.commandId = id.toString(QUuid::WithoutBraces);
        item.action.title = manager_.windowCaption(id);
        items.append(std::move(item));
    }
    // The list opens from the source window, which outlives the carried
    // one: that window turns transparent and closes on a drop.
    auto* source = surfaces_(sourceWindow_);
    if (items.isEmpty() || !source) return;
    auto* menu = new PopupMenu(manager_.interfaceTheme(), this);
    chooser_ = menu;
    connect(menu, &PopupMenu::closed, menu, &QObject::deleteLater);
    connect(menu, &PopupMenu::triggered, this, [this](const MenuItemDescription& item) {
        if (!active_) return;
        forcedWindow_ = WindowId(item.id);
        manager_.showWindow(forcedWindow_);
        update(lastGlobal_);
    });
    if (!menu->open(source, lastGlobal_, items)) delete menu;
}

void TabDrag::cancel()
{
    if (!active_) return;
    const bool detached = detached_;
    const auto tab = tab_;
    auto undo = std::exchange(stable_.restore, {});
    stop();
    if (detached && carriesWindow()) {
        // A carried window goes back where it was.
        if (!moving_) return;
        // A maximized one keeps the normal place it had before the drag.
        if (!originalMaximized_) moving_->setPosition(originalPosition_);
        else {
            if (originalNormal_.isValid()) moving_->setGeometry(originalNormal_);
            moving_->showMaximized();
        }
        return;
    }
    if (!detached || !carriedExists() || !undo) return;
    // The layout from before the tear-out comes back
    // whole, an emptied group or window with its id and place included; the
    // pages follow their panes.
    const auto source = sourceWindow_;
    const QPointer<TabDrag> self(this);
    undo();
    if (!self) return;
    manager_.showWindow(source);
    if (!tab.isNull()) manager_.activateTab(tab);
}

void TabDrag::stop(bool restoreCarrier)
{
    active_ = false;
    ++moveGeneration_;
    updateQueued_ = layoutMoved_ = false;
    leavingSystemMove_ = false;
#ifdef Q_OS_WIN
    // A drag ended from elsewhere also ends the system's move loop.
    if (std::exchange(systemMoving_, false)) ReleaseCapture();
#endif
    revealTimer_.stop();
    revealCandidate_ = revealedWindow_ = WindowId();
    contentPicture_ = carriedPicture_ = {};
    ++pictureRequest_;
    qApp->removeNativeEventFilter(this);
    qApp->removeEventFilter(this);
    QGuiApplication::restoreOverrideCursor();
    for (const auto id : manager_.model().windowOrder())
        if (auto* surface = surfaces_(id)) {
            surface->clearDragPresentation();
            surface->setDragHover(QPoint(-100000, -100000));
        }
    if (moving_) moving_->setMouseGrabEnabled(false);
    forcedWindow_ = WindowId();
    // An open window list closes and then deletes itself.
    if (chooser_) chooser_->dismiss();
    // A window dropped into a bar stays hidden until it closes.
    if (restoreCarrier) showCarrier();
    target_ = {};
    stable_ = {};
}

void TabDrag::releaseForMutation()
{
    // The drag ends and the change applies to the layout as it is,
    // carried window included.
    // Only the first refresh belongs to detach. A listener can make
    // another change before detach returns.
    if (active_ && !std::exchange(expectingDetach_, false)) stop();
}

void TabDrag::showCarrier()
{
    if (moving_) moving_->setOpacity(1);
    if (!std::exchange(carrierHidden_, false)) return;
    contentPicture_ = {};
    if (active_) takeCarriedPicture();
}

// The target has the tabs, and shows the page as if it was there already.
void TabDrag::hideCarrier()
{
    if (std::exchange(carrierHidden_, true)) return;
    // Without a picture from this screen, as when the bar is reached before
    // the first frame of the window, it is taken now.
    const auto* carrier = surfaces_(movingWindow_);
    const bool ready = !carriedPicture_.isNull() && moving_ && carriedPicture_.devicePixelRatio() == moving_->effectiveDevicePixelRatio();
    contentPicture_ = ready ? std::exchange(carriedPicture_, {}) : carrier ? carrier->activeContentPicture() : QImage{};
    ++pictureRequest_;
    if (moving_) moving_->setOpacity(0);
}

// The tab or folder moves into a new floating window,
// which then follows the pointer by its title. Nothing else changes in the
// model. A folder still drops only into strips, and keeps its folder.
bool TabDrag::detach(QPoint global)
{
    if (auto* source = surfaces_(sourceWindow_)) source->clearDragPresentation();
    if (checkpoint_) stable_ = checkpoint_();
    // Its notification may take the workspace, and this drag, with it.
    const QPointer<TabDrag> self(this);
    expectingDetach_ = true;
    const auto id = folder_.isNull() ? manager_.detachTab(tab_, WindowKind::Floating)
                                     : manager_.detachTabFolder(folder_, WindowKind::Floating);
    if (!self) return false;
    expectingDetach_ = false;
    if (!active_ || id.isNull()) return false;
    auto* window = realize_(id);
    if (!self || !active_ || !window) return false;
    detached_ = true; movingWindow_ = id; moving_ = window;
    offset_ = QPoint(window->width() / 2, WindowChromeItem::rowHeight() / 2);
    window->setPosition(global - offset_);
    window->setMouseGrabEnabled(true);
    takeCarriedPicture();
    queueSystemMove();
    return true;
}

bool TabDrag::carriedExists() const
{
    if (!folder_.isNull()) return manager_.model().folder(folder_) != nullptr;
    return tab_.isNull() ? manager_.model().window(movingWindow_) != nullptr : manager_.model().tab(tab_) != nullptr;
}

WindowId TabDrag::windowAt(QPoint global) const
{
    // A window chosen with Tab stays the target.
    if (!forcedWindow_.isNull() && forcedWindow_ != movingWindow_ && surfaces_(forcedWindow_)) return forcedWindow_;
    // The moving window is under the pointer; the target is below it.
    const auto* moving = moving_.data();
    auto* top = stackedWindowAt(global, [this, moving](const QWindow* candidate) {
        return candidate != moving && surfaces_(candidate->property("windowId").toUuid());
    });
    return top ? top->property("windowId").toUuid() : WindowId{};
}

DropTarget TabDrag::hit(QPoint global) const
{
    const auto window = windowAt(global);
    const auto* surface = surfaces_(window);
    if (!surface) return {};
    DropQuery query;
    query.global = global;
    // The guides on screen keep the pointer while it stays within their cross.
    if (target_.window == window && !target_.toTabBar && !target_.toEdgeBar) query.shown = &target_;
    query.edgeThickness = manager_.interfaceTheme().metrics.edgeThickness;
    auto result = dropTargetAt(*surface, manager_.model(), query);
    if (!result.windowRect.isNull()) result.window = window;
    return result;
}

void TabDrag::update(QPoint global)
{
    lastGlobal_ = global;
    if (!carriedExists()) return cancel();
    const QPointer<TabDrag> self(this);
    auto* source = surfaces_(sourceWindow_);
    auto* sourceRail = source && sourceRail_ ? source->rail(*sourceRail_) : nullptr;
    if (detached_) {
        if (!moving_ || !manager_.model().window(movingWindow_)) return cancel();
        if (!systemMoving_) moving_->setPosition(global - offset_);
        target_ = hit(global);
    } else if (sourceRail_) {
        if (!sourceRail) return cancel();
        // The tab stays on its rail while over it.
        if (sourceRail->viewportRectGlobal().contains(global)) {
            target_ = {};
            target_.window = sourceWindow_; target_.accepted = true;
            target_.toEdge = target_.toEdgeBar = true; target_.edge = *sourceRail_;
            target_.windowRect = source->globalRect();
            // The gap follows the carried button's edges, as in a strip.
            target_.insertionIndex = sourceRail->insertionIndex(global, QRect(global - grab_.offset, grab_.sourceSize));
        } else {
            if (!detach(global)) return self ? cancel() : void();
            target_ = hit(global);
        }
    } else {
        if (!detach(global)) return self ? cancel() : void();
        target_ = hit(global);
    }
    const bool intoBar = target_.accepted && target_.toTabBar;
    const bool intoRail = target_.accepted && target_.toEdgeBar;
    const auto tabs = carriedTabs();
    // Over a bar or a rail the target has the tabs and the window hides where
    // it is, keeping the mouse; elsewhere the system moves it again.
    if (detached_ && (intoBar || intoRail)) hideCarrier();
    else showCarrier();
    const auto row = intoBar ? carriedRow(tabs) : TabRow{};
    for (const auto id : manager_.model().windowOrder()) {
        auto* surface = surfaces_(id);
        if (!surface) continue;
        const bool here = id == target_.window;
        const auto group = here && intoBar ? target_.group : GroupId{};
        surface->showGuest(group, row, global);
        surface->showContentPreview(group, contentPicture_);
        const auto rail = here && intoRail ? std::optional<Edge>(target_.edge) : std::nullopt;
        surface->showRailInsertion(rail, target_.insertionIndex, rail ? surface->railExtent(target_.edge, tabs) : 0);
        if (detached_ && rail) surface->showRailCarrier(rail, tabs, global);
        else surface->showRailCarrier({}, {}, {});
        if (rail) target_.preview = surface->railInsertionRectGlobal(target_.edge);
        surface->setDragHover(here ? global : QPoint(-100000, -100000));
        // No guides while the tabs have a place.
        if (here && !intoBar && !intoRail) surface->showGuides(target_, int(tabs.size()), carriesWindow());
        else surface->clearGuides();
    }
    if (manager_.behavior().revealDuringDrag && target_.window != revealCandidate_) {
        revealTimer_.stop(); revealCandidate_ = target_.window;
        if (!revealCandidate_.isNull() && revealCandidate_ != movingWindow_ && revealCandidate_ != revealedWindow_)
            revealTimer_.start(manager_.behavior().revealDelayMs);
    }
    if (carrierHidden_ && systemMoving_) leaveSystemMove();
    else if (!carrierHidden_ && detached_ && !systemMoving_) queueSystemMove();
}

void TabDrag::takeCarriedPicture()
{
    carriedPicture_ = {};
    const auto* carrier = surfaces_(movingWindow_);
    if (!carrier) return;
    carrier->takeActiveContentPicture([self = QPointer<TabDrag>(this), request = ++pictureRequest_](QImage picture) {
        if (self && self->pictureRequest_ == request) self->carriedPicture_ = std::move(picture);
    });
}

void TabDrag::finish(QPoint global)
{
    const QPointer<TabDrag> self(this);
    update(global);
    if (!self || !active_) return;
    const auto target = target_;
    const auto tab = tab_, folder = folder_;
    // Commands run in the window that holds the tab now.
    const auto source = detached_ ? movingWindow_ : sourceWindow_;
    const bool detached = detached_;
    // Reordering a rail opens nothing.
    const bool withinRail = !detached && sourceRail_.has_value();
    // A carrier hidden over the strip or rail stays hidden while its tabs
    // move out and the emptied window closes.
    const bool hidden = carrierHidden_;
    const auto picture = contentPicture_;
    // What the bar shows for them becomes one of the tabs, and stays where it
    // was dropped until it glides to its place.
    const bool intoBar = target.accepted && target.toTabBar;
    const auto tabs = carriedTabs();
    int index = target.insertionIndex;
    TabSpot spot;
    if (intoBar) {
        const auto* window = manager_.model().window(movingWindow_);
        const auto* active = window ? manager_.model().group(window->activeGroup) : nullptr;
        auto* surface = surfaces_(target.window);
        spot = surface->dropGuest(!folder.isNull() ? folder : !tab.isNull() ? tab : active ? active->activeTab : tabs.value(0));
        index = surface->indexOf(target.group, spot, tabs);
    }
    stop(!hidden);
    if (!target.accepted) {
        if (detached && !tab.isNull() && manager_.behavior().dragOutsideKind == WindowKind::Workbench) manager_.promoteWindow(source);
        return;
    }
    // Released where it was on its rail: nothing moves.
    if (withinRail && target.toEdgeBar && target.window == sourceWindow_ && target.edge == *sourceRail_
        && target.insertionIndex == sourceIndex_)
        return;
    bool success = false;
    if (!folder.isNull() && intoBar)
        success = manager_.moveTabFolderToGroup(folder, target.group, index);
    else if (tab.isNull()) {
        // A carried window, or a torn-out folder's: all its tabs go. A folder keeps its group by the guides; a rail
        // holds no folders and takes its tabs one by one.
        if (target.toEdgeBar) success = manager_.execute(QStringLiteral("window.moveAllToEdgeBar"),
            {{"source", source}, {"targetWindow", target.window}, {"edge", int(target.edge)}, {"index", target.insertionIndex}}, source);
        else if (target.toEdge) success = manager_.execute(QStringLiteral("window.moveAllToEdge"),
            {{"source", source}, {"targetWindow", target.window}, {"edge", int(target.edge)}, {"pinned", target.pinned}}, source);
        else {
            QVariantMap args{{"source", source}, {"targetWindow", target.window}, {"group", target.group},
                             {"placement", int(target.placement)}, {"index", index}};
            if (intoBar) args.insert("sticky", spot.pinned);
            success = manager_.execute(QStringLiteral("window.moveAllTabs"), args, source);
        }
    }
    else if (target.toEdgeBar)
        success = manager_.execute(QStringLiteral("workspace.moveTabToEdgeBar"),
            {{"tab", tab}, {"targetWindow", target.window}, {"edge", int(target.edge)}, {"index", target.insertionIndex}}, source);
    else if (target.toEdge)
        success = manager_.execute(QStringLiteral("workspace.moveTabToEdge"),
            {{"tab", tab}, {"targetWindow", target.window}, {"edge", int(target.edge)}, {"pinned", target.pinned}}, source);
    else if (target.group.isNull())
        success = manager_.execute(QStringLiteral("workspace.moveTabToWindow"),
            {{"tab", tab}, {"targetWindow", target.window}, {"placement", int(target.placement)}}, source);
    else success = manager_.moveTab(tab, target.group, target.placement, index,
        intoBar ? std::optional<bool>(spot.pinned) : std::nullopt,
        intoBar ? std::optional<FolderId>(spot.folder) : std::nullopt);
    if (!self) return;
    if (intoBar) if (auto* surface = surfaces_(target.window)) surface->syncTabs(target.group);
    if (hidden && (!success || manager_.model().window(source))) showCarrier();
    carrierHidden_ = false;
    if (!success || !manager_.model().window(target.window)) return;
    manager_.showWindow(target.window);
    if (!self || !manager_.model().window(target.window)) return;
    if (!tab.isNull() && !withinRail) {
        const auto* group = manager_.model().group(manager_.model().groupForTab(tab));
        if (!group || group->windowId != target.window || !manager_.activateTab(tab)) return;
        if (!self || !manager_.model().window(target.window)) return;
    }
    // The target keeps the picture until the real page
    // is there, which the queued sync of the workspace mounts.
    if (picture.isNull()) return;
    if (auto* surface = surfaces_(target.window)) surface->showContentPreview(target.group, picture);
    QMetaObject::invokeMethod(this, [this, window = target.window] {
        if (auto* surface = surfaces_(window)) surface->showContentPreview({}, {});
    }, Qt::QueuedConnection);
}

bool TabDrag::eventFilter(QObject* watched, QEvent* event)
{
    if (!active_ || !qobject_cast<QWindow*>(watched)) return QObject::eventFilter(watched, event);
    // While the window list is open, it takes the keys and the pointer.
    if (chooser_ && chooser_->isOpen()) return QObject::eventFilter(watched, event);
    switch (event->type()) {
    case QEvent::MouseMove:
        // Qt places a move through its window as the window is now. A
        // carried window has moved since, so real input reads the pointer.
        update(realInput_ ? QCursor::pos() : static_cast<QMouseEvent*>(event)->globalPosition().toPoint());
        return true;
    case QEvent::MouseButtonRelease: {
        // A surviving strip still sees the release and forgets its press.
        if (static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) return false;
        const QPointer<QObject> receiver(watched);
        finish(static_cast<QMouseEvent*>(event)->globalPosition().toPoint());
        return !receiver;
    }
    case QEvent::Wheel: {
        // The strip or rail under the pointer scrolls,
        // whichever window holds the mouse.
        const auto* wheel = static_cast<QWheelEvent*>(event);
        const auto global = wheel->globalPosition().toPoint();
        const auto delta = wheel->pixelDelta().isNull() ? wheel->angleDelta() / 3 : wheel->pixelDelta();
        auto* surface = surfaces_(windowAt(global));
        if (!surface || !surface->scrollStripAt(global, delta, wheel->pixelDelta().isNull())) return false;
        event->accept();
        if (active_) update(lastGlobal_);
        return true;
    }
    case QEvent::Move:
        if (surfaces_(watched->property("windowId").toUuid())) layoutMoved(static_cast<QWindow*>(watched));
        return QObject::eventFilter(watched, event);
    case QEvent::KeyPress:
        if (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Tab) selectTarget();
        else if (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) cancel();
        return true;
    default:
        return QObject::eventFilter(watched, event);
    }
}

TabRow TabDrag::carriedRow(const QVector<TabId>& tabs) const
{
    const auto* carrier = surfaces_(movingWindow_);
    const auto* window = manager_.model().window(movingWindow_);
    const auto* group = window && carrier ? carrier->group(window->activeGroup) : nullptr;
    if (!group) return {};
    const auto& rows = group->tabs()->rows();
    const auto found = std::ranges::find(rows, folder_.isNull() ? group->current() : folder_, &TabRow::id);
    auto row = found == rows.end() ? TabRow{} : *found;
    row.pinned = false;
    row.count = int(tabs.size());
    if (folder_.isNull()) row.folder = {};
    return row;
}

QVector<TabId> TabDrag::carriedTabs() const
{
    if (!folder_.isNull()) return manager_.model().folderTabs(folder_);
    return tab_.isNull() ? manager_.model().orderedTabs(movingWindow_) : QVector<TabId>{tab_};
}

} // namespace window_system::quick
