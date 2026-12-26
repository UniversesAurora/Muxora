// SPDX-License-Identifier: MIT
// The cases that need the real pointer, gathered here because they run on the
// user's desktop: hover tips ask Windows where the pointer is, and a window
// dragged by its title or torn out of a strip moves in the system's modal
// loop, which follows only the real pointer. Glass is here as well: only the
// user's screen, when it is on, has a picture for it. Anything a message can drive belongs in the
// other suites, see native_input.hpp.
#include "quick/button_item.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/popup_menu.hpp"
#include "quick/window_chrome_item.hpp"
#include "quick_tabs.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QStyleHints>
#include <QTest>
#include "support/test_main.hpp"
#include <QTimer>
#include <functional>
#include <qt_windows.h>

using namespace window_system;

namespace {

TabOptions named(const QString& title) { return {title, QStringLiteral("test"), {}}; }

bool inSystemMove()
{
    GUITHREADINFO info{}; info.cbSize = sizeof(info);
    return GetGUIThreadInfo(GetCurrentThreadId(), &info) && (info.flags & GUI_INMOVESIZE);
}

// The left button as every query in this process sees it. Windows counts an
// injected press as the user's and lights up a display that is off; a posted
// press together with these states drives the same code, the system's move
// loop included.
bool leftHeld = false;
decltype(&GetAsyncKeyState) systemKey = nullptr; // Called by name it would lead back to heldKey.

SHORT WINAPI heldKey(int key)
{
    if (key == (GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON)) return leftHeld ? SHORT(0x8000) : SHORT(0);
    return systemKey(key);
}

// Sends a module's calls of GetAsyncKeyState to heldKey.
bool replaceKeyQuery(HMODULE module)
{
    const auto base = reinterpret_cast<char*>(module);
    const auto* headers = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto& imports = headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT];
    systemKey = reinterpret_cast<decltype(systemKey)>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetAsyncKeyState"));
    auto* slot = reinterpret_cast<void**>(base + imports.VirtualAddress);
    for (const auto* end = slot + imports.Size / sizeof(void*); slot < end; ++slot) {
        if (*slot != reinterpret_cast<void*>(systemKey)) continue;
        DWORD access = 0;
        if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &access)) return false;
        *slot = reinterpret_cast<void*>(heldKey);
        return VirtualProtect(slot, sizeof(void*), access, &access);
    }
    return false;
}

// Presses or releases only over this test's own windows. A release is still
// allowed after an assertion failed, so that nothing leaves it held.
void leftButton(bool pressed)
{
    if (pressed && QTest::currentTestFailed()) return;
    POINT point{}; QVERIFY(GetCursorPos(&point));
    const HWND receiver = GetCapture() ? GetCapture() : WindowFromPoint(point);
    DWORD process = 0;
    QVERIFY2(receiver && GetWindowThreadProcessId(receiver, &process) && process == GetCurrentProcessId(),
        "No window of this test lies under the pointer");
    leftHeld = pressed;
    BYTE keys[256]{};
    QVERIFY(GetKeyboardState(keys));
    keys[VK_LBUTTON] = pressed ? 0x80 : 0;
    QVERIFY(SetKeyboardState(keys));
    if (pressed) QCOMPARE(SendMessageW(receiver, WM_NCHITTEST, 0, MAKELPARAM(point.x, point.y)), LRESULT(HTCLIENT));
    QVERIFY(ScreenToClient(receiver, &point));
    QVERIFY(PostMessageW(receiver, pressed ? WM_LBUTTONDOWN : WM_LBUTTONUP, pressed ? MK_LBUTTON : 0, MAKELPARAM(point.x, point.y)));
}

// Moves the pointer to a point given in Qt's global coordinates.
void pointer(QWindow* window, QPointF global)
{
    if (QTest::currentTestFailed()) return;
    const QPointF client = window->mapFromGlobal(global) * window->devicePixelRatio();
    POINT point{qRound(client.x()), qRound(client.y())};
    QVERIFY(ClientToScreen(reinterpret_cast<HWND>(window->winId()), &point));
    // Qt takes the first move that brings the pointer into its windows only
    // as an entry and drops it, and Windows merges moves not received yet. A
    // hovering pointer arrives from the point beside once that move is here.
    if (!leftHeld) {
        QVERIFY2(SetCursorPos(point.x - 1, point.y), "The session is locked");
        QTest::qWait(20);
    }
    QVERIFY(SetCursorPos(point.x, point.y));
}

// On the user's desktop other programs have windows too, and Windows does not
// let a program in the background raise its own over them. Making it topmost
// for a moment does. Nor may it take the foreground, except for a thread that
// shares its input with the one that has it. Qt calls the window active also
// without, but Windows then gives its move loop no moves of the pointer.
bool activateOnTop(QWindow* window)
{
    const HWND native = HWND(window->winId());
    for (const HWND place : {HWND_TOPMOST, HWND_NOTOPMOST})
        SetWindowPos(native, place, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    const DWORD self = GetCurrentThreadId();
    const DWORD holder = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    const bool shared = holder && holder != self && AttachThreadInput(self, holder, TRUE);
    window->requestActivate();
    SetForegroundWindow(native);
    if (shared) AttachThreadInput(self, holder, FALSE);
    return QTest::qWaitForWindowActive(window)
        && QTest::qWaitFor([&] { return GetForegroundWindow() == native; });
}

// A point just inside a tab's leading edge, in global coordinates.
QPoint tabLead(const quick::GroupItem* group, TabId tab)
{
    auto* item = test::tabItem(group, tab);
    return item ? item->mapToGlobal(QPointF(8, item->height() / 2)).toPoint() : QPoint();
}

// The title row's middle, where a torn-out window is held.
QPoint titlePoint(const QQuickWindow* window)
{
    return window->mapToGlobal(QPoint(window->width() / 2, quick::WindowChromeItem::rowHeight() / 2));
}

// Each step acts once its condition holds. The steps run from a timer,
// which Windows keeps firing inside its move loop.
struct Step {
    QString name;
    std::function<bool()> ready;
    std::function<void()> act;
};

QString drive(const QVector<Step>& steps)
{
    int index = 0;
    QString error;
    bool held = false;
    QTimer timer;
    timer.setInterval(10);
    QElapsedTimer clock; clock.start();
    const auto release = [&] { if (std::exchange(held, false)) leftButton(false); };
    const auto cleanup = qScopeGuard(release);
    QObject::connect(&timer, &QTimer::timeout, [&] {
        if (index == steps.size() || !error.isEmpty()) return;
        if (clock.elapsed() > 6000) { error = QStringLiteral("Timed out before \"%1\"").arg(steps.at(index).name); release(); return; }
        if (!steps.at(index).ready()) return;
        steps.at(index).act();
        if (index == 0) held = true;
        if (++index == steps.size()) held = false;
    });
    timer.start();
    (void)QTest::qWaitFor([&] { return index == steps.size() || !error.isEmpty(); }, 8000);
    if (index < steps.size() && error.isEmpty()) error = QStringLiteral("Stopped before \"%1\"").arg(steps.at(index).name);
    return error;
}

} // namespace

class NativePointerTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        qApp->setQuitOnLastWindowClosed(false);
        // The product is linked into this program; Qt asks from its plugin.
        QVERIFY(replaceKeyQuery(GetModuleHandleW(nullptr)));
        const auto plugin = GetModuleHandleW(L"qwindows.dll") ? GetModuleHandleW(L"qwindows.dll") : GetModuleHandleW(L"qwindowsd.dll");
        QVERIFY(plugin && replaceKeyQuery(plugin));
    }

    // Hover tips: a button's, a tab's title, and none once the pointer leaves.
    void hoverTipsFollowThePointer()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow();
        manager.addTab(window, {QStringLiteral("First tab")});
        // A tab shows a hover tip when its full title cannot fit on the bar.
        const auto secondTitle = QStringLiteral("Second tab — a title too long to fit in full on this tab bar without truncation");
        const auto renamedTitle = QStringLiteral("Renamed tab — a title too long to fit in full on this tab bar without truncation");
        const auto second = manager.addTab(window, {secondTitle});
        const auto group = manager.model().groupForTab(second);
        QTRY_VERIFY(workspace.window(window));
        const QPointer<QQuickWindow> view(workspace.window(window));
        view->resize(720, 500);
        QVERIFY(activateOnTop(view));
        const auto shownTip = [&]() -> QString {
            QString found;
            QSet<const QObject*> seen;
            const auto walk = [&](const auto& self, QObject* object) -> void {
                if (!found.isEmpty() || !object || seen.contains(object)) return;
                seen.insert(object);
                if (object->inherits("QQuickToolTip") && object->property("opened").toBool()) {
                    auto* content = object->property("contentItem").value<QQuickItem*>();
                    if (content && content->isVisible()) {
                        found = object->property("text").toString();
                        return;
                    }
                }
                for (auto* child : object->children()) self(self, child);
                if (auto* item = qobject_cast<QQuickItem*>(object))
                    for (auto* child : item->childItems()) self(self, child);
            };
            walk(walk, view->contentItem());
            return found;
        };
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(dock && test::tabReady(dock->group(group), second));
        QQuickItem* create = nullptr;
        QTRY_VERIFY((create = view->contentItem()->findChild<QQuickItem*>(QStringLiteral("NewTabButton"))) && create->isVisible());
        pointer(view, create->mapToGlobal(create->boundingRect().center()).toPoint());
        QTRY_COMPARE(shownTip(), QStringLiteral("New tab"));
        pointer(view, test::tabPoint(dock->group(group), second));
        QTRY_COMPARE(shownTip(), secondTitle);
        // A tab's content has no tip.
        auto* content = workspace.content(manager.model().tab(second)->activePane);
        QVERIFY(content);
        pointer(view, content->mapToGlobal(content->boundingRect().center()).toPoint());
        QTRY_VERIFY(shownTip().isEmpty());
        // The maximize button lies in the frame, where Windows sends other messages.
        QQuickItem* maximize = nullptr;
        for (auto* item : view->contentItem()->findChildren<QQuickItem*>())
            if (item->property("role").toString() == QStringLiteral("maximize")) maximize = item;
        QVERIFY(maximize);
        pointer(view, maximize->mapToGlobal(maximize->boundingRect().center()).toPoint());
        QTRY_COMPARE(shownTip(), static_cast<quick::ButtonItem*>(maximize)->toolTip());

        // A renamed tab's tip follows.
        QVERIFY(manager.renameTab(second, renamedTitle));
        QTRY_COMPARE(test::tabItem(dock->group(group), second)->property("title").toString(), renamedTitle);
        pointer(view, test::tabPoint(dock->group(group), second));
        QTRY_COMPARE(shownTip(), renamedTitle);
    }
    // The time the menu waits for the picture of the screen used to run on
    // after the picture had come, and then took it away again.
    void theGlassOfAMenuStays()
    {
        QQuickWindow window;
        window.setGeometry(QRect(window.screen()->availableGeometry().topLeft() + QPoint(100, 100), QSize(600, 400)));
        window.show();
        QVERIFY(activateOnTop(&window));
        quick::PopupMenu menu(defaultTheme());
        MenuItemDescription row;
        row.id = QStringLiteral("row"); row.action.title = row.id;
        QVERIFY(menu.open(window.contentItem(), window.mapToGlobal(QPoint(30, 40)), {row}));
        const auto picture = [&]() -> QString {
            for (auto* candidate : QGuiApplication::topLevelWindows()) {
                auto* view = qobject_cast<QQuickWindow*>(candidate);
                if (!view || view == &window || !view->isVisible()) continue;
                QList<QQuickItem*> items{view->contentItem()};
                while (!items.isEmpty()) {
                    auto* item = items.takeFirst();
                    if (item->inherits("glass_ui::BehindWindow")) return item->property("picture").toString();
                    items += item->childItems();
                }
            }
            return {};
        };
        QTRY_COMPARE(picture(), QStringLiteral("Present"));
        // Longer than it waits; that nothing happens can only be waited for.
        QTest::qWait(500);
        QCOMPARE(picture(), QStringLiteral("Present"));
    }

    void aWindowDraggedByItsTitleDropsIntoAStrip()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto available = qApp->primaryScreen()->availableGeometry();
        const auto window = manager.createWindow(WindowKind::Workbench,
            {QStringLiteral("Native drag"), QSize(std::min(900, available.width() - 24), std::min(560, available.height() - 24))});
        const auto floated = manager.addTab(window, named(QStringLiteral("Floated")));
        manager.addTab(window, named(QStringLiteral("Stays")));
        const auto kept = manager.addTab(window, named(QStringLiteral("Kept")));
        const auto left = manager.model().groupForTab(floated);
        QVERIFY(manager.moveTab(kept, left, Placement::Right));
        const auto right = manager.model().groupForTab(kept);
        QTRY_VERIFY(workspace.window(window));
        auto* host = workspace.window(window);
        host->setPosition(available.topLeft() + QPoint(12, 12));
        QVERIFY(activateOnTop(host));
        auto* dock = host->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(dock && dock->group(left) && dock->group(right) && dock->group(left)->tabs()->rowCount() == 2
            && test::tabReady(dock->group(right), kept));

        // The window moves in the system's loop until the strip welcomes the guest.
        const auto floating = manager.detachTab(floated, WindowKind::Floating);
        QTRY_VERIFY(workspace.window(floating));
        auto* carried = workspace.window(floating);
        carried->setPosition(host->position() + QPoint(80, 220));
        QVERIFY(QTest::qWaitForWindowExposed(carried));
        QTRY_VERIFY(dock->group(right) && dock->group(right)->tabs()->rowCount() == 1 && test::tabReady(dock->group(right), kept));
        auto* title = carried->contentItem()->findChild<quick::WindowChromeItem*>(); QVERIFY(title);
        const auto grip = title->mapToGlobal(title->boundingRect().center()).toPoint();
        const auto error = drive({
            {"press", [] { return true; }, [&] { pointer(carried, grip); leftButton(true); }},
            {"carry", [] { return QGuiApplication::mouseButtons().testFlag(Qt::LeftButton); },
             [&] { pointer(carried, grip + QPoint(0, 40)); }},
            {"system loop", [] { return inSystemMove(); },
             [&] { pointer(host, test::tabPoint(dock->group(right), kept) + QPoint(30, 0)); }},
            {"guest", [&] { return !inSystemMove() && dock->group(right)->tabs()->guest().has_value(); },
             [&] { leftButton(false); }},
        });
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QTRY_COMPARE(manager.model().group(right)->tabs, (QVector<TabId>{kept, floated}));
        QTRY_VERIFY(!manager.model().window(floating));
        QVERIFY(!inSystemMove());
    }

    // A target strip of several rows with its sticky tabs on a row of their
    // own: each time the torn-out tab comes back from the system's loop,
    // the gap opens and follows the pointer along the regular tabs, and the
    // tab drops there as a regular one with its page.
    void theGapFollowsThePointerEachTimeTheTabComesBack()
    {
        WindowManager manager;
        auto appearance = manager.tabAppearance();
        appearance.multiline = true;
        appearance.stickyTabsOnSeparateRow = true; appearance.showNewTabButton = false;
        QVERIFY(manager.setTabAppearance(appearance));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto available = qApp->primaryScreen()->availableGeometry();
        const auto window = manager.createWindow(WindowKind::Workbench,
            {QStringLiteral("Native rows"), QSize(std::min(1100, available.width() - 24), std::min(600, available.height() - 24))});
        const auto moving = manager.addTab(window, named(QStringLiteral("Moving tab")));
        const auto source = manager.model().groupForTab(moving);
        manager.addTab(window, named(QStringLiteral("Source")));
        const auto first = manager.addTabToNewGroup(window, named(QStringLiteral("Target tab 0")), source, Placement::Right);
        const auto target = manager.model().groupForTab(first);
        QVERIFY(manager.setTabSticky(first, true));
        QVector<TabId> targetTabs{first};
        for (int i = 1; i < 8; ++i) {
            const auto tab = manager.addTab(window, named(QStringLiteral("Target tab %1").arg(i)), target);
            targetTabs << tab;
            if (i < 3) QVERIFY(manager.setTabSticky(tab, true));
        }
        const auto pane = manager.model().tab(moving)->activePane;
        QTRY_VERIFY(workspace.window(window));
        auto* host = workspace.window(window);
        host->setPosition(available.topLeft() + QPoint(12, 12));
        QVERIFY(activateOnTop(host));
        auto* dock = host->contentItem()->findChild<quick::DockSurfaceItem*>();
        QTRY_VERIFY(dock && test::tabReady(dock->group(source), moving) && dock->group(target)
            && dock->group(target)->tabs()->rowCount() == 8 && test::tabReady(dock->group(target), targetTabs[3])
            && test::tabReady(dock->group(target), targetTabs[7]));
        QTRY_VERIFY(workspace.content(pane));
        const QPointer<QQuickItem> page = workspace.content(pane);
        const auto windowOf = [&](TabId tab) { return manager.model().group(manager.model().groupForTab(tab))->windowId; };

        const auto start = test::tabPoint(dock->group(source), moving);
        const auto outside = dock->groupContentRect(source).center() + QPoint(0, 120);
        const auto atFirst = [&] { return tabLead(dock->group(target), targetTabs[3]); };
        const auto atLast = [&] { return test::tabPoint(dock->group(target), targetTabs[7]); };
        const auto guestRect = [&]() -> QRect {
            const auto& guest = dock->group(target)->tabs()->guest();
            auto* item = guest ? test::tabItem(dock->group(target), guest->id) : nullptr;
            return item && item->isVisible() ? QRectF(item->mapToGlobal(QPointF()), item->size()).toRect() : QRect();
        };
        QQuickWindow* carrier = nullptr;
        QRect firstGuest;
        const auto overStrip = [&] {
            const auto rect = guestRect();
            return !inSystemMove() && carrier && carrier->opacity() == 0.0 && !rect.isEmpty() && rect.contains(QCursor::pos());
        };
        const auto inLoop = [&] {
            return inSystemMove() && carrier && carrier->opacity() == 1.0 && !dock->group(target)->tabs()->guest().has_value();
        };
        const auto error = drive({
            {"press", [] { return true; }, [&] { pointer(host, start); leftButton(true); }},
            {"lift", [] { return QGuiApplication::mouseButtons().testFlag(Qt::LeftButton); },
             [&] { pointer(host, start + QPoint(QGuiApplication::styleHints()->startDragDistance() + 4, 0)); }},
            {"tear out", [] { return true; }, [&] { pointer(host, outside); }},
            {"system loop", [&] { return windowOf(moving) != window && inSystemMove(); },
             [&] { carrier = workspace.window(windowOf(moving)); pointer(host, outside + QPoint(60, 30)); }},
            {"follow", [&] { return carrier && (titlePoint(carrier) - QCursor::pos()).manhattanLength() <= 2; },
             [&] { pointer(host, atFirst()); }},
            {"strip", overStrip, [&] { firstGuest = guestRect(); pointer(host, atLast()); }},
            {"gap follows", [&] { return overStrip() && guestRect().center().y() > firstGuest.center().y(); },
             [&] { pointer(host, outside); }},
            {"system loop again", inLoop, [&] { pointer(host, atFirst()); }},
            {"strip again", overStrip, [&] { firstGuest = guestRect(); pointer(host, atLast()); }},
            {"gap follows again", [&] { return overStrip() && guestRect().center().y() > firstGuest.center().y(); },
             [&] { leftButton(false); }},
        });
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QTRY_COMPARE(manager.model().groupForTab(moving), target);
        QVERIFY(!manager.isTabSticky(moving));
        QTRY_COMPARE(manager.model().windowOrder().size(), 1);
        QVERIFY(page);
        QCOMPARE(workspace.content(pane), page.data());
        QVERIFY(!inSystemMove());
        QVERIFY(manager.model().validate());
    }
};

WINDOW_SYSTEM_TEST_MAIN(NativePointerTest, "native-pointer", Gui)
#include "native_pointer_test.moc"
