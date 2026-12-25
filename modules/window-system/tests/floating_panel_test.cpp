// SPDX-License-Identifier: MIT
// The Quick command palette and window selector as floating panels.
// Dimensions: the dismiss and modal options, presses inside, outside and in
// the panel's own popups, the application going inactive, the context a
// palette captured, a choice still queued when the host deletes everything,
// host code deleting the manager while the palette asks about commands, the
// selector, and a window or pane change after which the host deletes the
// manager later.
#include "quick_menu_test_support.hpp"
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
#include <functional>
#include <memory>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

using namespace window_system;
using namespace quick_menu_test;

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

QQuickWindow* panel(const QString& name)
{
    for (auto* window : QGuiApplication::topLevelWindows())
        if (window->objectName() == name && window->isVisible()) return qobject_cast<QQuickWindow*>(window);
    return nullptr;
}

QPoint centre(const QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); }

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
    QQuickWindow* palette(const FloatingPanelOptions& options = {}) const
    {
        manager->showCommandPalette(window, options);
        QQuickWindow* opened = nullptr;
        return QTest::qWaitFor([&] { return (opened = panel(QStringLiteral("CommandPalette"))); })
            && QTest::qWaitForWindowExposed(opened) ? opened : nullptr;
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

// Another window beside the panel, off its frame and inside the screen.
std::unique_ptr<QQuickWindow> besides(const QQuickWindow* panelWindow, Target*& target)
{
    auto other = std::make_unique<QQuickWindow>();
    other->setFlags(Qt::Tool | Qt::FramelessWindowHint);
    target = new Target;
    target->setParentItem(other->contentItem());
    target->setSize({120, 40});
    const QSize size(120, 40);
    const auto available = panelWindow->screen()->availableGeometry();
    const auto inset = available.adjusted(8, 8, -8, -8);
    for (const auto& point : {inset.topLeft(), QPoint(inset.right() - size.width() + 1, inset.top()),
                             QPoint(inset.left(), inset.bottom() - size.height() + 1),
                             inset.bottomRight() - QPoint(size.width() - 1, size.height() - 1)}) {
        const QRect candidate(point, size);
        if (!panelWindow->frameGeometry().intersects(candidate)) { other->setGeometry(candidate); break; }
    }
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
        QPointer<QQuickWindow> palette = f.palette();
        QVERIFY(palette && QTest::qWaitForWindowActive(palette.data()));
        type(palette, QStringLiteral("host."));
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = namedItem(palette->contentItem(), QStringLiteral("PanelRow/host.second"))));
        QTest::mouseClick(palette.data(), Qt::LeftButton, Qt::NoModifier, centre(row));
        QTRY_COMPARE(second, 1);
        QCOMPARE(first, 0);
        QTRY_VERIFY(!palette);
    }

    void clickingADisabledCommandDoesNotRunTheSelectedCommand()
    {
        Fixture f;
        QVERIFY(f.show());
        QPointer<QQuickWindow> palette = f.palette();
        QVERIFY(palette && QTest::qWaitForWindowActive(palette.data()));
        type(palette, QStringLiteral("workspace.closeTabs"));
        QQuickItem* closeAll = nullptr;
        QQuickItem* closeLeft = nullptr;
        QTRY_VERIFY((closeAll = namedItem(palette->contentItem(), QStringLiteral("PanelRow/workspace.closeTabs.all"))));
        QTRY_VERIFY((closeLeft = namedItem(palette->contentItem(), QStringLiteral("PanelRow/workspace.closeTabs.left"))));
        QVERIFY(closeAll->property("current").toBool());
        QTest::mouseClick(palette.data(), Qt::LeftButton, Qt::NoModifier, centre(closeLeft));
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
    // The palette blocks its owner only when modal, and only a dismissing
    // palette closes on a press in another window, which still gets the
    // press. By default it is neither modal nor persistent. Esc closes it.
    void paletteOptionsAreIndependent()
    {
        QFETCH(bool, dismiss); QFETCH(bool, modal);
        Fixture f;
        QVERIFY(f.show());
        const FloatingPanelOptions defaults;
        QVERIFY(defaults.dismissOnOutsidePress); QVERIFY(!defaults.modal);
        QPointer<QQuickWindow> palette = f.palette({dismiss, modal}); QVERIFY(palette);
        QCOMPARE(palette->modality(), modal ? Qt::WindowModal : Qt::NonModal);
        QCOMPARE(QGuiApplication::modalWindow(), modal ? palette.data() : nullptr);
        Target* target = nullptr;
        const auto other = besides(palette, target);
        QVERIFY(QTest::qWaitForWindowExposed(other.get()));
        QVERIFY(!palette->frameGeometry().intersects(other->frameGeometry()));
        QTest::mouseClick(other.get(), Qt::LeftButton, Qt::NoModifier, centre(target));
        QCOMPARE(target->presses, 1);
        if (dismiss) { QTRY_VERIFY(!palette); return; }
        QTest::qWait(50);
        QVERIFY(palette && palette->isVisible());
        palette->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(palette));
        QTest::keyClick(palette.data(), Qt::Key_Escape);
        QTRY_VERIFY(!palette);
    }

    // Its window reaches further than what is drawn. There the mouse is for
    // the window below, and a press closes the palette.
    void nothingInvisibleTakesThePress()
    {
        Fixture f;
        QVERIFY(f.show());
        QPointer<QQuickWindow> palette = f.palette(); QVERIFY(palette);
        QVERIFY(QTest::qWaitForWindowActive(palette.data()));
        type(palette, QStringLiteral("no such command"));
        QTRY_VERIFY(!namedItem(palette->contentItem(), QStringLiteral("PanelList"))->property("count").toInt());
        const QPoint search = palette->mapToGlobal(centre(namedItem(palette->contentItem(), QStringLiteral("PanelSearch"))));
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
        QPointer<QQuickWindow> palette = f.palette(); QVERIFY(palette);
        Target* target = nullptr;
        const auto other = besides(palette, target);
        QVERIFY(QTest::qWaitForWindowExposed(other.get()));
        OnEvent observer; observer.trigger = QEvent::MouseButtonPress;
        observer.run = [&] { f.workspace.reset(); f.manager.reset(); };
        target->installEventFilter(&observer);
        QTest::mouseClick(other.get(), Qt::LeftButton, Qt::NoModifier, centre(target));
        QVERIFY(!f.manager); QVERIFY(!view);
        QTRY_VERIFY(!palette);
    }

    // Presses inside the palette, or in a popup of its own outside it, keep
    // it open.
    void pressesInsideThePanelOrItsOwnPopupsKeepItOpen()
    {
        Fixture f;
        QVERIFY(f.show());
        QPointer<QQuickWindow> palette = f.palette(); QVERIFY(palette);
        auto* search = namedItem(palette->contentItem(), QStringLiteral("PanelSearch")); QVERIFY(search);
        QTest::mouseClick(palette.data(), Qt::LeftButton, Qt::NoModifier, centre(search));
        QTest::qWait(50);
        QVERIFY(palette && palette->isVisible());
        QQuickWindow owned;
        owned.setFlags(Qt::Popup | Qt::FramelessWindowHint);
        owned.setTransientParent(palette);
        owned.setGeometry(QRect(palette->frameGeometry().bottomRight() + QPoint(30, 30), QSize(80, 40)));
        owned.show(); QVERIFY(QTest::qWaitForWindowExposed(&owned));
        const QPoint local(8, 8), global = owned.mapToGlobal(local);
        QVERIFY(!palette->frameGeometry().contains(global));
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
        QPointer<QQuickWindow> palette = f.palette({dismiss, false}); QVERIFY(palette);
        QEvent deactivate(QEvent::ApplicationDeactivate);
        QCoreApplication::sendEvent(qApp, &deactivate);
        QCoreApplication::processEvents();
        QCOMPARE(palette && palette->isVisible(), !dismiss);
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
        QPointer<QQuickWindow> palette = f.palette({false, false}); QVERIFY(palette);
        QVERIFY(manager.activateTab(other));
        palette->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(palette));
        type(palette, QStringLiteral("host.paletteprobe"));
        QTRY_VERIFY(namedItem(palette->contentItem(), QStringLiteral("PanelRow/host.paletteProbe")));
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier), release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(palette, &press); QCoreApplication::sendEvent(palette, &release);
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
        QPointer<QQuickWindow> palette = f.palette(); QVERIFY(palette);
        QVERIFY(QTest::qWaitForWindowActive(palette));
        type(palette, QStringLiteral("host.pending"));
        QTRY_VERIFY(namedItem(palette->contentItem(), QStringLiteral("PanelRow/host.pending")));
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier), release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(palette, &press); QCoreApplication::sendEvent(palette, &release);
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
        QTRY_VERIFY(!panel(QStringLiteral("CommandPalette")));
    }

    // The selector does not block its owner; choosing a window found by its
    // tab's title activates it with that tab current.
    void selectorIsNonModalAndActivatesTheSelectedWindow()
    {
        Fixture f;
        auto& manager = *f.manager;
        const auto floating = manager.createWindow(WindowKind::Floating, {QStringLiteral("Floating")}, f.window);
        const auto targetTab = manager.addTab(floating, {QStringLiteral("Selector target")});
        manager.addTab(floating, {QStringLiteral("Second")});
        QVERIFY(manager.activateTab(targetTab));
        QVERIFY(f.show(floating)); QVERIFY(f.show());
        manager.showWindowSelector(f.window);
        QPointer<QQuickWindow> selector;
        QTRY_VERIFY((selector = panel(QStringLiteral("WindowSelector"))));
        QCOMPARE(selector->modality(), Qt::NonModal); QVERIFY(!QGuiApplication::modalWindow());
        QVERIFY(QTest::qWaitForWindowActive(selector));
        type(selector, QStringLiteral("selector target"));
        QTRY_VERIFY(namedItem(selector->contentItem(), QStringLiteral("PanelRow/") + floating.toString(QUuid::WithoutBraces)));
        QTRY_VERIFY(!namedItem(selector->contentItem(), QStringLiteral("PanelRow/") + f.window.toString(QUuid::WithoutBraces)));
        QTest::keyClick(selector.data(), Qt::Key_Return);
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
};

WINDOW_SYSTEM_TEST_MAIN(FloatingPanelTest, "floating-panel", Gui)
#include "floating_panel_test.moc"
