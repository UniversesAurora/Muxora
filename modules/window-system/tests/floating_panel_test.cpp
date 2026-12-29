// SPDX-License-Identifier: MIT
// The Quick command palette and window selector, which come out of the title,
// or lie in a window of their own where no strip is in sight.
// Dimensions: the dismiss and modal options, presses inside, outside and in
// the panel's own popups, the application going inactive, the context a
// palette captured, a choice still queued when the host deletes everything,
// host code deleting the manager while the palette asks about commands, the
// selector, and a window or pane change after which the host deletes the
// manager later.
#include "quick_toolbar_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTest>
#include "support/test_main.hpp"
#include <algorithm>
#include <functional>
#include <memory>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace window_system;
using namespace quick_toolbar_test;

namespace {

// An item that counts the presses it receives.
class Target final : public QQuickItem {
public:
    Target() { setAcceptedMouseButtons(Qt::LeftButton); }
    int presses = 0;
protected:
    void mousePressEvent(QMouseEvent* event) override { ++presses; event->accept(); }
};

// Runs host code once on the first event of a type, as a host reacting to it.
class OnEvent final : public QObject {
public:
    QEvent::Type trigger = QEvent::None;
    std::function<void()> run;
protected:
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() != trigger || !run) return false;
        // Qt continues with the object after delivering the event, so the
        // host deletes later: https://doc.qt.io/qt-6/qobject.html#dtor.QObject
        std::exchange(run, {})();
        return false;
    }
};

struct Fixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>();
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    WindowId window;
    TabId tab;
    Fixture()
    {
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        window = manager->createWindow(WindowKind::Workbench, {QStringLiteral("Owner"), QSize(900, 600)});
        tab = manager->addTab(window, {QStringLiteral("First")});
    }
    ~Fixture() { workspace.reset(); }
    QQuickWindow* view(WindowId id = {}) const { return workspace->window(id.isNull() ? window : id); }
    bool show(WindowId id = {}) const
    {
        QQuickWindow* shown = nullptr;
        if (!QTest::qWaitFor([&] { return (shown = view(id)); })) return false;
        shown->requestActivate();
        return QTest::qWaitForWindowActive(shown);
    }
    // Open, and ready to type in.
    QQuickItem* palette(const FloatingPanelOptions& options = {}) const
    {
        manager->showCommandPalette(window, options);
        QQuickItem* opened = nullptr;
        return QTest::qWaitFor([&] {
            opened = commandPanel(QStringLiteral("CommandPalette"));
            const auto* search = opened ? namedItem(opened, QStringLiteral("PanelSearch")) : nullptr;
            return search && search->hasActiveFocus();
        }) ? opened : nullptr;
    }
    // One of its rows, once the list is there and can be clicked.
    QQuickItem* row(const QPointer<QQuickItem>& palette, const QString& command) const
    {
        QQuickItem* found = nullptr;
        const bool there = QTest::qWaitFor([&] {
            found = palette ? namedItem(palette, QStringLiteral("PanelRow/") + command) : nullptr;
            for (auto* item = found; item; item = item->parentItem()) if (item->opacity() < 1) return false;
            return found != nullptr;
        });
        return there && comesToRest(found) ? found : nullptr;
    }
    // Adds a command that records how it ran.
    void probe(const QString& id, int& runs, CommandContext* context = nullptr) const
    {
        Command command;
        command.id = id; command.title = id;
        command.execute = [&runs, context](const CommandContext& ran) { if (context) *context = ran; ++runs; return true; };
        QVERIFY(manager->commands().add(std::move(command)));
    }
};

void type(QQuickWindow* window, const QString& text)
{
    for (const auto character : text) QTest::keyClick(window, character.toLatin1());
}

// Another window in a corner of the screen.
std::unique_ptr<QQuickWindow> besides(const QQuickWindow* first, Target*& target)
{
    auto other = std::make_unique<QQuickWindow>();
    other->setFlags(Qt::Tool | Qt::FramelessWindowHint);
    target = new Target;
    target->setParentItem(other->contentItem());
    target->setSize({120, 40});
    other->setGeometry(QRect(first->screen()->availableGeometry().topLeft() + QPoint(8, 8), QSize(120, 40)));
    other->show();
    return other;
}

} // namespace

class FloatingPanelTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }

    // A click on a row chooses it.
    void clickingACommandRunsIt()
    {
        Fixture f;
        int first = 0, second = 0;
        f.probe(QStringLiteral("host.first"), first);
        f.probe(QStringLiteral("host.second"), second);
        QVERIFY(f.show());
        QPointer<QQuickItem> palette = f.palette();
        QVERIFY(palette);
        type(f.view(), QStringLiteral("host."));
        const auto* row = f.row(palette, QStringLiteral("host.second"));
        QVERIFY(row);
        click(f.view(), row);
        QTRY_COMPARE(second, 1);
        QCOMPARE(first, 0);
        QTRY_VERIFY(!palette);
    }

    void clickingADisabledCommandDoesNotRunTheSelectedCommand()
    {
        Fixture f;
        QVERIFY(f.show());
        QPointer<QQuickItem> palette = f.palette();
        QVERIFY(palette);
        type(f.view(), QStringLiteral("workspace.closeTabs"));
        const auto* closeAll = f.row(palette, QStringLiteral("workspace.closeTabs.all"));
        const auto* closeLeft = f.row(palette, QStringLiteral("workspace.closeTabs.left"));
        QVERIFY(closeAll && closeLeft);
        QVERIFY(closeAll->property("current").toBool());
        click(f.view(), closeLeft);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);

        QVERIFY(f.manager->model().tab(f.tab));
        QVERIFY(palette && palette->isVisible());
    }

    void paletteOptionsAreIndependent_data()
    {
        QTest::addColumn<bool>("dismiss"); QTest::addColumn<bool>("modal");
        QTest::newRow("nonmodal-dismiss") << true << false;
        QTest::newRow("modal-persistent") << false << true;
    }
    // The palette keeps the mouse from its window only when modal, and only a
    // dismissing palette closes on a press beside it, which still gets where it
    // is meant for. By default it is neither modal nor persistent. Esc closes it.
    void paletteOptionsAreIndependent()
    {
        QFETCH(bool, dismiss); QFETCH(bool, modal);
        Fixture f;
        auto* target = new Target;
        f.workspace->setContentFactory([target](const TabOptions&, PaneId) { return target; });
        QVERIFY(f.show());
        const FloatingPanelOptions defaults;
        QVERIFY(defaults.dismissOnOutsidePress); QVERIFY(!defaults.modal);
        QPointer<QQuickItem> palette = f.palette({dismiss, modal}); QVERIFY(palette);
        // Outside the 20 px side margin so the press stays clear of the palette list.
        const auto bottom = target->mapToScene({5, target->height() - 20}).toPoint();
        QTest::mouseClick(f.view(), Qt::LeftButton, Qt::NoModifier, bottom);
        QCOMPARE(target->presses, modal ? 0 : 1);
        if (dismiss) { QTRY_VERIFY(!palette); return; }
        QTest::qWait(50);
        QVERIFY(palette && palette->isVisible());
        QTest::keyClick(f.view(), Qt::Key_Escape);
        QTRY_VERIFY(!palette);
    }

    // Without a strip that it could come out of, the palette has a window. That
    // reaches further than what is drawn. There the mouse is for
    // the window below, and a press closes the palette.
    void nothingInvisibleTakesThePress()
    {
        Fixture f;
        QVERIFY(f.show());
        QVERIFY(f.manager->setToolbarsVisible(f.window, false));
        QTRY_VERIFY(!stripItem(f.view(), "menu")->shown());
        f.manager->showCommandPalette(f.window);
        QPointer<QQuickWindow> palette;
        QTRY_VERIFY(std::ranges::any_of(QGuiApplication::topLevelWindows(), [&](QWindow* window) {
            return window->objectName() == u"CommandPalette" && (palette = qobject_cast<QQuickWindow*>(window));
        }));
        QVERIFY(QTest::qWaitForWindowActive(palette));
        type(palette, QStringLiteral("no such command"));
        QTRY_VERIFY(!namedItem(palette->contentItem(), QStringLiteral("PanelList"))->property("count").toInt());
        const QPoint search = palette->mapToGlobal(middleOf(namedItem(palette->contentItem(), QStringLiteral("PanelSearch"))));
        const QPoint below(search.x(), f.view()->geometry().bottom() - 1);
        QVERIFY(palette->geometry().contains(below));
#ifdef Q_OS_WIN
        const auto hit = [&](QPoint at) {
            const QPoint pixel = at * palette->devicePixelRatio();
            return SendMessageW(HWND(palette->winId()), WM_NCHITTEST, 0, MAKELPARAM(pixel.x(), pixel.y()));
        };
        QCOMPARE(hit(search), HTCLIENT);
        QCOMPARE(hit(below), HTTRANSPARENT);
#endif
        QTest::mouseClick(f.view(), Qt::LeftButton, Qt::NoModifier, f.view()->mapFromGlobal(below));
        QTRY_VERIFY(!palette);
    }

    // The press that closes the palette may make the host delete the
    // workspace and manager at once; the palette and its owner go.
    void anOutsidePressMayDeleteTheOwner()
    {
        Fixture f;
        QVERIFY(f.show());
        const QPointer<QQuickWindow> view(f.view());
        QPointer<QQuickItem> palette = f.palette(); QVERIFY(palette);
        Target* target = nullptr;
        const auto other = besides(f.view(), target);
        QVERIFY(QTest::qWaitForWindowExposed(other.get()));
        OnEvent observer; observer.trigger = QEvent::MouseButtonPress;
        observer.run = [&] { f.workspace.reset(); f.manager.reset(); };
        target->installEventFilter(&observer);
        QTest::mouseClick(other.get(), Qt::LeftButton, Qt::NoModifier, middleOf(target));
        QVERIFY(!f.manager); QVERIFY(!view);
        QTRY_VERIFY(!palette);
    }

    // Presses inside the palette, or in a popup of its own outside it, keep
    // it open.
    void pressesInsideThePanelOrItsOwnPopupsKeepItOpen()
    {
        Fixture f;
        QVERIFY(f.show());
        QPointer<QQuickItem> palette = f.palette(); QVERIFY(palette);
        auto* search = namedItem(palette, QStringLiteral("PanelSearch")); QVERIFY(search);
        QVERIFY(comesToRest(search));
        click(f.view(), search);
        QTest::qWait(50);
        QVERIFY(palette && palette->isVisible());
        QQuickWindow owned;
        owned.setFlags(Qt::Popup | Qt::FramelessWindowHint);
        owned.setTransientParent(f.view());
        owned.setGeometry(QRect(f.view()->geometry().bottomLeft() + QPoint(30, -80), QSize(80, 40)));
        owned.show(); QVERIFY(QTest::qWaitForWindowExposed(&owned));
        const QPoint local(8, 8), global = owned.mapToGlobal(local);
        QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&owned, &press);
        QTest::qWait(50);
        QVERIFY(palette && palette->isVisible());
    }

    void applicationDeactivationFollowsOutsidePolicy_data()
    {
        QTest::addColumn<bool>("dismiss");
        QTest::newRow("dismiss") << true; QTest::newRow("persistent") << false;
    }
    // The application going inactive closes a dismissing palette only.
    void applicationDeactivationFollowsOutsidePolicy()
    {
        QFETCH(bool, dismiss);
        Fixture f;
        QVERIFY(f.show());
        QPointer<QQuickItem> palette = f.palette({dismiss, false}); QVERIFY(palette);
        QEvent deactivate(QEvent::ApplicationDeactivate);
        QCoreApplication::sendEvent(qApp, &deactivate);
        QCoreApplication::processEvents();
        QCOMPARE(bool(commandPanel(QStringLiteral("CommandPalette"))), !dismiss);
    }

    // A command chosen in the palette runs in the window, tab and pane that
    // were current when the palette opened, after the choosing input.
    void paletteExecutionPreservesCapturedContext()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto firstPane = manager.model().tab(f.tab)->activePane;
        const auto selectedPane = manager.splitPane(f.tab, firstPane, Placement::Right);
        const auto other = manager.addTab(f.window, {QStringLiteral("Other")});
        QVERIFY(manager.activateTab(f.tab)); QVERIFY(manager.focusPane(f.tab, selectedPane));
        int runs = 0; CommandContext ran;
        f.probe(QStringLiteral("host.paletteProbe"), runs, &ran);
        QVERIFY(f.show());
        QPointer<QQuickItem> palette = f.palette({false, false}); QVERIFY(palette);
        QVERIFY(manager.activateTab(other));
        auto* search = namedItem(palette, QStringLiteral("PanelSearch"));
        QVERIFY(comesToRest(search));
        click(f.view(), search);
        type(f.view(), QStringLiteral("host.paletteprobe"));
        QTRY_VERIFY(namedItem(palette, QStringLiteral("PanelRow/host.paletteProbe")));
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier), release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(f.view(), &press); QCoreApplication::sendEvent(f.view(), &release);
        QCOMPARE(runs, 0);
        QTRY_COMPARE(runs, 1);
        QCOMPARE(ran.window, f.window); QCOMPARE(ran.tab, f.tab); QCOMPARE(ran.pane, selectedPane);
        QTRY_VERIFY(!palette);
    }

    // A chosen command still queued when the host deletes the workspace and
    // its manager never runs.
    void pendingExecutionDoesNotOutliveManager()
    {
        Fixture f;
        int runs = 0;
        f.probe(QStringLiteral("host.pending"), runs);
        QVERIFY(f.show());
        QPointer<QQuickItem> palette = f.palette(); QVERIFY(palette);
        type(f.view(), QStringLiteral("host.pending"));
        QTRY_VERIFY(namedItem(palette, QStringLiteral("PanelRow/host.pending")));
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier), release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(f.view(), &press); QCoreApplication::sendEvent(f.view(), &release);
        f.workspace.reset(); f.manager.reset();
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(runs, 0);
        QTRY_VERIFY(!palette);
    }

    // A command's availability query run while the palette fills its list
    // may delete the workspace and the manager; the palette goes with them.
    void paletteEnabledCallbackMayDestroyItsManager()
    {
        Fixture f;
        QVERIFY(f.show());
        bool destroy = false;
        Command command;
        command.id = "host.destroyDuringQuery"; command.title = "Destroy during query";
        command.enabled = [&](const CommandContext&) {
            if (std::exchange(destroy, false)) { f.workspace.reset(); f.manager.reset(); }
            return false;
        };
        command.execute = [](const CommandContext&) { return false; };
        QVERIFY(f.manager->commands().add(std::move(command)));
        destroy = true;
        f.manager->showCommandPalette(f.window);
        QVERIFY(!f.manager);
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTRY_VERIFY(!commandPanel(QStringLiteral("CommandPalette")));
    }

    // Choosing a window found by its
    // tab's title activates it with that tab current.
    void theSelectorActivatesTheSelectedWindow()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto floating = manager.createWindow(WindowKind::Floating, {QStringLiteral("Floating")}, f.window);
        const auto targetTab = manager.addTab(floating, {QStringLiteral("Selector target")});
        manager.addTab(floating, {QStringLiteral("Second")});
        QVERIFY(manager.activateTab(targetTab));
        QVERIFY(f.show(floating)); QVERIFY(f.show());
        manager.showWindowSelector(f.window);
        QPointer<QQuickItem> selector;
        QTRY_VERIFY((selector = commandPanel(QStringLiteral("WindowSelector"))));
        QTRY_VERIFY(namedItem(selector, QStringLiteral("PanelSearch"))->hasActiveFocus());
        type(f.view(), QStringLiteral("selector target"));
        QTRY_VERIFY(namedItem(selector, QStringLiteral("PanelRow/") + floating.toString(QUuid::WithoutBraces)));
        QTRY_VERIFY(!namedItem(selector, QStringLiteral("PanelRow/") + f.window.toString(QUuid::WithoutBraces)));
        QTest::keyClick(f.view(), Qt::Key_Return);
        QTRY_COMPARE(manager.context().window, floating);
        QCOMPARE(manager.context(floating).tab, targetTab);
        QTRY_VERIFY(!selector);
    }

    // Showing a hidden window to activate it can make the host delete the
    // workspace and manager later; the activation finishes first, and then
    // everything goes, queued calls included.
    void windowActivationAllowsDeferredManagerDeletionOnShow()
    {
        Fixture f;
        QVERIFY(f.show());
        const QPointer<WindowManager> retained(f.manager.get());
        const QPointer<QuickWorkspace> workspace(f.workspace.get());
        const QPointer<QQuickWindow> view(f.view());
        const QPointer<QQuickItem> content(f.workspace->content(f.manager->model().tab(f.tab)->activePane));
        QVERIFY(content);
        view->hide(); QTRY_VERIFY(!view->isVisible());
        OnEvent observer; observer.trigger = QEvent::Show;
        observer.run = [&] { f.workspace.release()->deleteLater(); f.manager.release()->deleteLater(); };
        view->installEventFilter(&observer);
        QVERIFY(retained->activateWindow(f.window));
        QVERIFY(!observer.run); QVERIFY(!f.manager); QVERIFY(retained); QVERIFY(view && view->isVisible());
        QCOMPARE(retained->context().window, f.window); QCOMPARE(retained->context(f.window).tab, f.tab);
        int queued = 0;
        QMetaObject::invokeMethod(retained, [&] { ++queued; }, Qt::QueuedConnection);
        QMetaObject::invokeMethod(workspace, [&] { ++queued; }, Qt::QueuedConnection);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!retained); QVERIFY(!workspace);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QTRY_VERIFY(!view); QVERIFY(!content);
        QCoreApplication::processEvents(); QCOMPARE(queued, 0);
    }

    void paneFocusAllowsDeferredManagerDeletion_data()
    {
        QTest::addColumn<bool>("sharedBar");
        QTest::newRow("focus-in") << false;
        QTest::newRow("shared-bar-hide") << true;
    }
    // Focusing another pane can make the host delete the workspace and
    // manager later, from the new pane's focus or from the shared bar
    // switching panes. The pane changes first; then everything goes.
    void paneFocusAllowsDeferredManagerDeletion()
    {
        QFETCH(bool, sharedBar);
        Fixture f;
        auto& manager = *f.manager;
        const auto first = manager.model().tab(f.tab)->activePane;
        const auto second = manager.splitPane(f.tab, first, Placement::Right);
        QVERIFY(f.show());
        QTRY_VERIFY(f.workspace->content(second));
        const QPointer<QQuickItem> firstBar = new QQuickItem, secondBar = new QQuickItem;
        firstBar->setImplicitHeight(22); secondBar->setImplicitHeight(22);
        QVERIFY(f.workspace->setPaneBar(first, firstBar, true)); QVERIFY(f.workspace->setPaneBar(second, secondBar, true));
        QVERIFY(manager.focusPane(f.tab, first));
        QTRY_VERIFY(firstBar->isVisible() && !secondBar->isVisible());
        const QPointer<WindowManager> retained(f.manager.get());
        const QPointer<QQuickItem> secondContent(f.workspace->content(second));
        secondContent->setActiveFocusOnTab(true);
        bool deleted = false;
        PaneId activeWhenDeleted;
        const auto deleteLater = [&] {
            if (std::exchange(deleted, true)) return;
            activeWhenDeleted = f.manager->model().tab(f.tab)->activePane;
            f.workspace.release()->deleteLater(); f.manager.release()->deleteLater();
        };
        OnEvent observer; observer.trigger = QEvent::FocusIn; observer.run = deleteLater;
        if (sharedBar) connect(firstBar.data(), &QQuickItem::visibleChanged, this, deleteLater);
        else secondContent->installEventFilter(&observer);
        QVERIFY(manager.focusPane(f.tab, second));
        // Waiting runs the deferred deletion too.
        QTRY_VERIFY(deleted);
        QCOMPARE(activeWhenDeleted, second);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!retained); QVERIFY(!firstBar); QVERIFY(!secondBar); QVERIFY(!secondContent);
    }

    // Shortcut badges stay within half of the row's content width, hiding whole
    // badges that do not fit so the command title always keeps room.
    void longShortcutsStayWithinHalfRowAndLeaveRoomForTitle()
    {
        Fixture f;
        Command command;
        command.id = QStringLiteral("host.manykeys");
        command.title = QStringLiteral("Long command title for narrow command palette");
        command.category = QStringLiteral("tools");
        command.execute = [](const CommandContext&) { return true; };
        command.bindings = {
            {QKeySequence(QStringLiteral("Ctrl+Alt+Shift+A"))},
            {QKeySequence(QStringLiteral("Ctrl+Alt+Shift+C"))},
            {QKeySequence(QStringLiteral("Ctrl+Alt+Shift+E"))},
            {QKeySequence(QStringLiteral("Ctrl+Alt+Shift+G"))},
        };
        QVERIFY(f.manager->commands().add(std::move(command)));
        QVERIFY(f.show());
        f.view()->resize(440, 600);
        QTRY_COMPARE(f.view()->width(), 440);
        QPointer<QQuickItem> palette = f.palette();
        QVERIFY(palette);
        type(f.view(), QStringLiteral("host.manykeys"));
        auto* row = f.row(palette, QStringLiteral("host.manykeys"));
        QVERIFY(row);
        auto* title = namedItem(row, QStringLiteral("PanelRowTitle"));
        auto* keys = namedItem(row, QStringLiteral("PanelRowKeys"));
        QVERIFY(title && keys);
        QVERIFY(title->width() > 0);
        QVERIFY(keys->width() <= (row->width() - title->x()) / 2.0 + 1.0);
        QVERIFY(title->x() + title->width() <= keys->x() + 0.5);

        QVERIFY(keys->width() > 0);
    }

    void pressInAnotherOverlappingWindowClosesThePanel_data()
    {
        QTest::addColumn<bool>("embedded");
        QTest::newRow("embedded") << true;
        QTest::newRow("window") << false;
    }
    // Prevents clicking another normal window whose coordinates overlap the
    // panel from leaving the panel open.
    void pressInAnotherOverlappingWindowClosesThePanel()
    {
        QFETCH(bool, embedded);
        Fixture f;
        QVERIFY(f.show());
        QPointer<QQuickItem> dropPanel;
        QPointer<QQuickWindow> floatPanel;
        QPoint overlapGlobal;
        if (embedded) {
            dropPanel = f.palette();
            QVERIFY(dropPanel);
            auto* search = namedItem(dropPanel, QStringLiteral("PanelSearch"));
            QVERIFY(search && comesToRest(search));
            overlapGlobal = f.view()->mapToGlobal(middleOf(search));
        } else {
            QVERIFY(f.manager->setToolbarsVisible(f.window, false));
            QTRY_VERIFY(!stripItem(f.view(), "menu")->shown());
            f.manager->showCommandPalette(f.window);
            QTRY_VERIFY(std::ranges::any_of(QGuiApplication::topLevelWindows(), [&](QWindow* window) {
                return window->objectName() == u"CommandPalette" && (floatPanel = qobject_cast<QQuickWindow*>(window));
            }));
            QVERIFY(QTest::qWaitForWindowActive(floatPanel));
            overlapGlobal = floatPanel->mapToGlobal(middleOf(namedItem(floatPanel->contentItem(), QStringLiteral("PanelSearch"))));
        }

        Target* target = nullptr;
        const auto other = besides(f.view(), target);
        other->setGeometry(QRect(overlapGlobal - QPoint(40, 20), QSize(120, 40)));
        QVERIFY(QTest::qWaitForWindowExposed(other.get()));
        const QPoint local = other->mapFromGlobal(overlapGlobal);
        QMouseEvent press(QEvent::MouseButtonPress, local, overlapGlobal, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(other.get(), &press);
        if (embedded) QTRY_VERIFY(!dropPanel);
        else QTRY_VERIFY(!floatPanel);
    }
};

WINDOW_SYSTEM_TEST_MAIN(FloatingPanelTest, "floating-panel", Gui)
#include "floating_panel_test.moc"
