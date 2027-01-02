// SPDX-License-Identifier: MIT
// The strips around the content: their buttons and commands, their menus,
// arranging them with the pointer and through commands, and what of that a
// saved layout keeps. How a row is shared out is in toolbar-layout.
#include "chrome/strip_layout.hpp"
#include "quick/caption_buttons.hpp"
#include "quick_pointer.hpp"
#include "quick_toolbar_test_support.hpp"
#include "support/test_main.hpp"

#include <window_system/interface_appearance.hpp>

#include <QRegularExpression>
#include <QSignalSpy>

#include <limits>
#include <memory>

using namespace window_system;
using namespace quick_toolbar_test;
using test::QuickPointer;

namespace {

// A window with a tab and a strip "test.bar" of commands "test.0", "test.1", …
struct Fixture {
    WindowManager manager;
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(manager);
    WindowId id;
    TabId tab;
    QPointer<QQuickWindow> view;
    QStringList commands;
    QVector<CommandContext> runs;
    bool enabled = true;

    explicit Fixture(int count = 3, WindowKind kind = WindowKind::Workbench, const QStringList& hidden = {})
    {
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        for (int index = 0; index < count; ++index) {
            Command command;
            command.id = QStringLiteral("test.%1").arg(index);
            command.title = command.id;
            command.icon = QStringLiteral("settings");
            command.enabled = [this](const CommandContext&) { return enabled; };
            command.execute = [this](const CommandContext& context) { runs.append(context); return true; };
            commands.append(command.id);
            manager.commands().add(std::move(command));
        }
        manager.registerToolbar({QStringLiteral("test.bar"), QStringLiteral("Test"), commands, ToolbarArea::Top, 0, hidden});
        id = manager.createWindow();
        if (kind == WindowKind::Floating) id = manager.createWindow(kind, {}, id);
        tab = manager.addTab(id, {QStringLiteral("Content")});
        manager.addTab(id, {QStringLiteral("Second")}, manager.model().groupForTab(tab));
        manager.activateTab(tab);
    }
    void show(QSize size = {1000, 600})
    {
        QTRY_VERIFY(workspace->window(id));
        view = workspace->window(id);
        view->resize(size);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        QTRY_COMPARE(qRound(toolbarsOf(view)->width()), size.width());
        quick_settle::settle();
    }
    [[nodiscard]] StripItem* bar() const { return stripItem(view, QStringLiteral("test.bar")); }
    [[nodiscard]] QQuickItem* button(int index) const { return toolButton(view, QStringLiteral("test.bar"), commands.at(index)); }
    [[nodiscard]] ToolbarState state(const QString& strip = QStringLiteral("test.bar")) const { return manager.toolbarState(id, strip).value_or(ToolbarState{}); }
    [[nodiscard]] QVector<QStringList> rows(ToolbarArea area) const { return toolbarsOf(view)->toolbarRows(area); }
    [[nodiscard]] QJsonObject layout() const { return windowRecord(manager.saveLayout(), id).value("strips").toObject(); }
    [[nodiscard]] QPoint global(QPoint point) const { return view->mapToGlobal(point); }
};

} // namespace

class QuickToolbarTest final : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(Unable to assign|TypeError|ReferenceError|Binding loop).*")));
    }

    // What the application puts between the strips lies in each window with a
    // whole workspace, has the room that is left, and is arranged as they are.
    // A floating window only makes it once it is asked for.
    void theApplicationCanAddAStrip()
    {
        Fixture f;
        QHash<WindowId, QPointer<QQuickItem>> made;
        f.workspace->addStrip({.id = QStringLiteral("test.own"), .title = QStringLiteral("Own"), .create = [&](WindowId window) {
            auto* item = new QQuickItem;
            item->setImplicitWidth(200);
            item->setImplicitHeight(60);
            made.insert(window, item);
            return item;
        }});
        const auto floating = f.manager.createWindow(WindowKind::Floating, {}, f.id);
        f.manager.addTab(floating, {QStringLiteral("Floating")});
        f.show();
        const QPointer<QQuickItem> own = made.value(f.id);
        QVERIFY(own);
        QTRY_VERIFY(own->isVisible() && own->width() > own->implicitWidth());
        QVERIFY(own->height() >= own->implicitHeight());
        QVERIFY(f.manager.moveToolbar(f.id, "test.own", ToolbarArea::Top, 0));
        QTRY_VERIFY(own->mapToScene({}).y() < f.view->height() / 2.0);
        QVERIFY(f.manager.setToolbarVisible(f.id, "test.own", false));
        QTRY_VERIFY(!own->isVisible());
        QVERIFY(!made.contains(floating));
        QVERIFY(f.manager.setToolbarVisible(floating, "test.own", true));
        QTRY_VERIFY(made.value(floating) && made.value(floating)->isVisible());
    }

    void aStripOfTheApplicationCanWaitToBeAskedFor()
    {
        Fixture f;
        QPointer<QQuickItem> own;
        f.workspace->addStrip({.id = QStringLiteral("test.own"), .title = QStringLiteral("Own"), .shown = false, .create = [&](WindowId) {
            own = new QQuickItem;
            own->setImplicitWidth(200);
            own->setImplicitHeight(60);
            return own.data();
        }});
        f.show();
        QVERIFY(!own || !own->isVisible());
        QVERIFY(f.manager.setToolbarVisible(f.id, "test.own", true));
        QTRY_VERIFY(own && own->isVisible());
    }

    // A button runs its command in its own window, only while that can run.
    // The strip keeps its buttons as commands change and goes with its definition.
    void buttonsRunTheirCommands()
    {
        Fixture f;
        f.enabled = false;
        const auto other = f.manager.createWindow();
        f.manager.addTab(other, {QStringLiteral("Other")});
        f.show();
        const QPointer<QQuickItem> kept(f.button(0)), removed(f.button(2));
        QVERIFY(kept && removed && !kept->isEnabled());
        click(f.view, kept);
        f.enabled = true;
        QVERIFY(f.manager.commands().setShortcut("test.0", QKeySequence("Ctrl+Alt+T")));
        QTRY_VERIFY(kept->isEnabled());
        QVERIFY(f.runs.isEmpty());
        click(f.view, kept);
        QTRY_COMPARE(f.runs.size(), 1);
        QCOMPARE(f.runs.first().window, f.id);
        QCOMPARE(f.runs.first().tab, f.tab);
        QVERIFY(f.manager.updateToolbar({"test.bar", "Test", {"test.0", "test.1"}}));
        QTRY_VERIFY(!removed);
        QVERIFY(kept);
        const QPointer<StripItem> strip(f.bar());
        QVERIFY(f.manager.removeToolbar("test.bar"));
        QTRY_VERIFY(!strip && !kept);
    }

    void aCommandCanTakeTheWindowAway()
    {
        Fixture f;
        Command command;
        command.id = QStringLiteral("test.leave"); command.title = command.id;
        command.execute = [&](const CommandContext&) { f.workspace.reset(); return true; };
        QVERIFY(f.manager.commands().add(std::move(command)));
        QVERIFY(f.manager.updateToolbar({"test.bar", "Test", {"test.leave"}}));
        f.show();
        click(f.view, toolButton(f.view, "test.bar", "test.leave"));
        QTRY_VERIFY(!f.view);
    }

    // As the window gets narrower, strips show fewer buttons, never a part of
    // one, and the menu becomes one button; they come back with the room.
    // The window does not get narrower than what it needs then.
    void aNarrowWindowHidesButtons()
    {
        Fixture f(8);
        f.show({1200, 600});
        auto* menu = f.view->findChild<quick::MainMenu*>();
        QVERIFY(menu && !menu->folded());
        const auto shown = [&] {
            int count = 0;
            for (int index = 0; index < f.commands.size(); ++index) count += f.button(index) && f.button(index)->isVisible() ? 1 : 0;
            return count;
        };
        QTRY_COMPARE(shown(), 8);
        f.view->resize(f.view->minimumWidth(), 600);
        QTRY_VERIFY(menu->folded());
        QTRY_COMPARE(shown(), 1);
        QVERIFY(comesToRest(f.bar()));
        const auto* last = f.button(0);
        QVERIFY(last->x() + last->width() <= f.bar()->width() + 0.5);
        for (const auto* strip : f.view->contentItem()->findChildren<StripItem*>())
            if (strip->shown()) QVERIFY(strip->place().left() >= 0 && strip->place().right() <= f.view->width());
        f.view->resize(1200, 600);
        QTRY_VERIFY(!menu->folded());
        QTRY_COMPARE(shown(), 8);
    }

    // The menu of a strip has all its buttons as tiles, those that are hidden
    // too, and runs them; and it changes what the strip shows.
    void theMenuOfAStripHasItsButtons()
    {
        Fixture f(3, WindowKind::Workbench, {QStringLiteral("test.2")});
        f.show();
        QVERIFY(!f.button(2));
        QCOMPARE(f.state().hiddenItems, QStringList{"test.2"});
        const auto open = [&] { askForMenu(f.view, middleOf(f.bar())); };
        open();
        QPair<QQuickWindow*, QQuickItem*> tilesFound{nullptr, nullptr};
        QTRY_VERIFY((tilesFound = popupRow(f.view, "StripTiles/0")).second != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(tilesFound.first));
        QVERIFY(comesToRest(tilesFound.second));
        // Hidden ones come first.
        const auto* tiles = tilesFound.second;
        QTest::mouseClick(tilesFound.first, Qt::LeftButton, Qt::NoModifier, tiles->mapToScene(QPointF(tiles->width() / 6, tiles->height() / 2)).toPoint());
        QTRY_COMPARE(f.runs.size(), 1);
        QTRY_VERIFY(!popup(f.view));
        open();
        choosePopup(f.view, "StripCustomizeMenu");
        choosePopup(f.view, "test.2");
        QTRY_VERIFY(f.button(2));
        QVERIFY(f.state().hiddenItems.isEmpty());
        QTRY_VERIFY(!popup(f.view));
        open();
        choosePopup(f.view, "StripHideAction");
        QTRY_VERIFY(!f.state().visible);
        QTRY_VERIFY(!f.bar()->isVisible());
    }

    // Beside the strips there is an ordinary menu, which brings them back.
    void theGroundHasAMenu()
    {
        Fixture f;
        f.show();
        QVERIFY(f.manager.setToolbarVisible(f.id, "test.bar", false));
        // In the gap over the first row.
        askForMenu(f.view, {f.view->width() / 2, 3});
        QTRY_VERIFY(popup(f.view));
        auto* menu = popup(f.view);
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = namedItem(menu->contentItem(), "StripVisibility/test.bar")));
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, middleOf(row));
        QTRY_VERIFY(f.state().visible);
        QTRY_VERIFY(f.bar()->isVisible());
    }

    // Blank room is a strip like the others: it can be added after one, fixed
    // to a width, let grow again and taken away.
    void blanksCanBeAddedAndTakenAway()
    {
        Fixture f;
        f.show();
        const auto before = f.rows(ToolbarArea::Top);
        askForMenu(f.view, middleOf(f.bar()));
        choosePopup(f.view, "StripAddBlankAction");
        QTRY_VERIFY(f.rows(ToolbarArea::Top) != before);
        const auto blank = f.rows(ToolbarArea::Top).first().value(f.state().index + 1);
        QVERIFY(stripItem(f.view, blank));
        QCOMPARE(stripItem(f.view, blank)->kind(), StripItem::Blank);
        QVERIFY(f.state(blank).width > 0);
        QVERIFY(f.manager.resetToolbarWidth(f.id, blank));
        QCOMPARE(f.state(blank).width, -1);
        QVERIFY(f.manager.setToolbarWidth(f.id, blank, 60));
        QTRY_COMPARE(qRound(stripItem(f.view, blank)->width()), uiPixels(60));
        QTRY_VERIFY(!popup(f.view));
        askForMenu(f.view, middleOf(stripItem(f.view, blank)));
        choosePopup(f.view, "StripRemoveBlankAction");
        QTRY_COMPARE(f.rows(ToolbarArea::Top), before);
        QVERIFY(!f.layout().value("strips").toObject().contains(blank));
    }

    void stripsCanBeDragged_data()
    {
        QTest::addColumn<QString>("to");
        for (const auto* to : {"first", "bottom", "escape"}) QTest::newRow(to) << QString::fromLatin1(to);
    }
    // Its place in the row shows while it is dragged. Over the content, near
    // a row, it gets one of its own. Esc puts it back, and what does not end
    // well is not saved.
    void stripsCanBeDragged()
    {
        QFETCH(QString, to);
        Fixture f;
        f.show();
        const QPointer<StripItem> strip(f.bar());
        const auto profiles = f.manager.saveLayout().value("toolbarProfiles");
        const auto before = f.rows(ToolbarArea::Top);
        QVERIFY(comesToRest(strip));
        QuickPointer pointer(f.view);
        // On a button, as there is little else to take it by.
        pointer.press(f.global(middleOf(f.button(0))));
        const int row = middleOf(strip).y();
        const QPoint start(4, row), bottom(f.view->width() / 2, f.view->height() - toolbarsOf(f.view)->bottomInset() - 12);
        pointer.move(f.global(to == "bottom" ? bottom : start));
        QTRY_VERIFY(strip->held());
        QCOMPARE(f.manager.saveLayout().value("toolbarProfiles"), profiles);
        if (to == "bottom") QVERIFY(f.rows(ToolbarArea::Bottom).contains(QStringList{"test.bar"}));
        else QCOMPARE(f.rows(ToolbarArea::Top).first().first(), QStringLiteral("test.bar"));
        if (to == "escape") {
            pointer.escape();
            QCOMPARE(f.rows(ToolbarArea::Top), before);
            QCOMPARE(f.manager.saveLayout().value("toolbarProfiles"), profiles);
        } else {
            pointer.release(f.global(to == "bottom" ? bottom : start));
            QCOMPARE(f.state().area, to == "bottom" ? ToolbarArea::Bottom : ToolbarArea::Top);
            QVERIFY(f.manager.saveLayout().value("toolbarProfiles") != profiles);
        }
        QTRY_VERIFY(!strip->held());
        QCOMPARE(f.bar(), strip.data());
        QVERIFY(f.runs.isEmpty()); // The press did not run the button.
        QVERIFY(comesToRest(strip));
        QCOMPARE(strip->mapRectToItem(toolbarsOf(f.view), strip->boundingRect()).toRect(), strip->place().toRect());
    }

    // Pulled at an end, it is as wide as some of its buttons are; a double
    // click there gives it its own width again. Not while strips are locked.
    void anEndPullsTheWidth()
    {
        Fixture f(6);
        f.show();
        const auto* strip = f.bar();
        QVERIFY(comesToRest(f.bar()));
        const int natural = qRound(strip->width());
        const auto* end = namedItem(f.bar(), "StripLeftEnd");
        QVERIFY(end && end->isVisible());
        QuickPointer pointer(f.view);
        const auto from = f.global(middleOf(end));
        pointer.press(from);
        pointer.move(from + QPoint(natural / 2, 0));
        pointer.release(from + QPoint(natural / 2, 0));
        QTRY_VERIFY(strip->place().width() < natural);
        QVERIFY(strip->size().steps.contains(strip->place().width()));
        QVERIFY(f.state().width > 0);
        QVERIFY(comesToRest(f.bar()));
        QTest::mouseDClick(f.view, Qt::LeftButton, Qt::NoModifier, middleOf(end));
        QTRY_COMPARE(f.state().width, -1);
        QTRY_COMPARE(qRound(strip->width()), natural);
        QVERIFY(f.runs.isEmpty());
        QVERIFY(f.manager.setToolbarsLocked(f.id, true));
        QTRY_VERIFY(!end->isVisible());
    }

    // Edits made through the manager, as a script or a command makes them:
    // the window shows them, saving keeps them and restoring brings them back.
    void editsShowInTheWindowAndSurviveSaving()
    {
        QJsonObject saved;
        for (const bool restoring : {false, true}) {
            WindowManager manager;
            QuickWorkspace workspace(manager);
            workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
            QStringList commands;
            for (int index = 0; index < 4; ++index) {
                Command command;
                command.id = command.title = QStringLiteral("test.%1").arg(index);
                command.icon = QStringLiteral("settings");
                command.execute = [](const CommandContext&) { return true; };
                commands.append(command.id);
                QVERIFY(manager.commands().add(std::move(command)));
            }
            const QStringList strips{"test.hidden", "test.button", "test.narrow", "test.bottom"};
            for (const auto& id : strips) QVERIFY(manager.registerToolbar({id, id, commands}));
            WindowId window;
            if (restoring) {
                const auto restored = manager.restoreLayout(saved);
                QVERIFY2(restored, qPrintable(restored.error));
                window = manager.model().windowOrder().constFirst();
            } else {
                window = manager.createWindow();
                manager.addTab(window, {QStringLiteral("Content")});
            }
            QTRY_VERIFY(workspace.window(window));
            auto* view = workspace.window(window);
            view->resize(1300, 600);
            QVERIFY(QTest::qWaitForWindowExposed(view));
            for (const auto& id : strips) QTRY_VERIFY(stripItem(view, id));
            if (!restoring) {
                QVERIFY(!manager.toolbarsLocked(window));
                QVERIFY(manager.moveToolbar(window, "test.bottom", ToolbarArea::Bottom, 0, -1));
                QVERIFY(manager.setToolbarWidth(window, "test.narrow", 64));
                QVERIFY(manager.setToolbarVisible(window, "test.hidden", false));
                QVERIFY(manager.setToolbarItemVisible(window, "test.button", "test.1", false));
                QVERIFY(manager.execute("window.toggleStripsLock", {}, window));
                saved = manager.saveLayout();
            }
            QVERIFY(manager.toolbarsLocked(window));
            for (const auto& id : strips) {
                const auto state = manager.toolbarState(window, id);
                QVERIFY(state);
                QCOMPARE(state->visible, id != "test.hidden");
                QCOMPARE(state->width, id == "test.narrow" ? 64 : -1);
                QCOMPARE(state->hiddenItems, id == "test.button" ? QStringList{"test.1"} : QStringList{});
                QCOMPARE(state->area, id == "test.bottom" ? ToolbarArea::Bottom : ToolbarArea::Top);
                QTRY_COMPARE(stripItem(view, id)->isVisible(), id != "test.hidden");
            }
            QTRY_COMPARE(qRound(stripItem(view, "test.narrow")->width()), uiPixels(64));
            QTRY_VERIFY(stripItem(view, "test.bottom")->y() > view->height() / 2);
            QTRY_VERIFY(!toolButton(view, "test.button", "test.1"));
            QVERIFY(toolButton(view, "test.button", "test.2"));
        }
    }

    // Widths are kept as they are without the scale of the interface.
    void savedWidthsRestoreAtAnotherZoom()
    {
        InterfaceAppearanceController controller;
        QJsonObject saved;
        for (const bool restoring : {false, true}) {
            WindowManager manager;
            QuickWorkspace workspace(manager);
            WindowId window;
            if (restoring) {
                auto value = controller.appearance(); value.zoomLevel = 4;
                QVERIFY(controller.setAppearance(value));
                const auto restored = manager.restoreLayout(saved);
                QVERIFY2(restored, qPrintable(restored.error));
                window = manager.model().windowOrder().constFirst();
            } else window = manager.createWindow();
            QTRY_VERIFY(workspace.window(window));
            auto* view = workspace.window(window);
            view->resize(1400, 600);
            QVERIFY(QTest::qWaitForWindowExposed(view));
            if (!restoring) {
                QVERIFY(manager.setToolbarWidth(window, "title", 150));
                saved = manager.saveLayout();
            }
            QCOMPARE(manager.toolbarState(window, "title")->width, 150);
            QTRY_COMPARE(qRound(stripItem(view, "title")->width()), uiPixels(150));
        }
    }

    // A strip that moves is the same one, with its settings; a row without
    // strips takes no room.
    void movesKeepTheStrip()
    {
        Fixture f;
        QVERIFY(f.manager.setStatusBarVisible(f.id, false));
        f.show();
        const QPointer<StripItem> strip(f.bar());
        const auto* host = toolbarsOf(f.view);
        QVERIFY(f.manager.setToolbarItemVisible(f.id, "test.bar", "test.1", false));
        const auto settings = f.layout().value("strips").toObject().value("test.bar");
        QCOMPARE(host->bottomInset(), 0);
        QSignalSpy changes(&f.manager, &WindowManager::layoutChanged);
        QVERIFY(f.manager.moveToolbar(f.id, "test.bar", ToolbarArea::Bottom, 0));
        QCOMPARE(changes.count(), 1);
        QVERIFY(host->bottomInset() > 0);
        const int own = int(f.rows(ToolbarArea::Top).size());
        QVERIFY(f.manager.moveToolbar(f.id, "test.bar", ToolbarArea::Top, own));
        QCOMPARE(f.rows(ToolbarArea::Top).value(own), QStringList{"test.bar"});
        QCOMPARE(host->bottomInset(), 0);
        QCOMPARE(host->topInset(), uiPixels(2 * (stripGap + stripLineHeight)));
        QVERIFY(f.manager.setToolbarVisible(f.id, "test.bar", false));
        QCOMPARE(host->topInset(), uiPixels(stripGap + stripLineHeight));
        QVERIFY(f.manager.setToolbarVisible(f.id, "test.bar", true));
        QVERIFY(f.manager.moveToolbar(f.id, "test.bar", ToolbarArea::Top, 0, 0));
        QCOMPARE(f.rows(ToolbarArea::Top).first().first(), QStringLiteral("test.bar"));
        QCOMPARE(f.bar(), strip.data());
        QCOMPARE(f.layout().value("strips").toObject().value("test.bar"), settings);
    }

    void movesToNoPlaceAreRefused()
    {
        Fixture f;
        f.show();
        const auto saved = f.manager.saveLayout();
        QSignalSpy changes(&f.manager, &WindowManager::layoutChanged);
        const auto refused = [&](WindowId window, const QString& strip, ToolbarArea area, int row, int index) {
            QVERIFY(!f.manager.moveToolbar(window, strip, area, row, index));
            QCOMPARE(f.manager.saveLayout(), saved);
            QCOMPARE(changes.count(), 0);
        };
        refused({}, "test.bar", ToolbarArea::Top, 0, -1);
        refused(f.id, "missing", ToolbarArea::Top, 0, -1);
        refused(f.id, "test.bar", ToolbarArea(123), 0, -1);
        refused(f.id, "test.bar", ToolbarArea::Top, -1, -1);
        refused(f.id, "test.bar", ToolbarArea::Top, 0, -2);
        refused(f.id, "test.bar", ToolbarArea::Top, std::numeric_limits<int>::max(), -1);
        const auto bottom = f.rows(ToolbarArea::Bottom);
        refused(f.id, "test.bar", ToolbarArea::Bottom, int(bottom.size()) + 1, -1);
        refused(f.id, "test.bar", ToolbarArea::Top, 0, std::numeric_limits<int>::max());
        refused(f.id, "test.bar", ToolbarArea::Bottom, 0, int(bottom.value(0).size()) + 1);
    }

    void aWidthCanBeResetFromAList_data()
    {
        QTest::addColumn<QString>("how");
        for (const auto* how : {"choose", "cancel", "close"}) QTest::newRow(how) << QString::fromLatin1(how);
    }
    // Without a strip the command offers all of them.
    void aWidthCanBeResetFromAList()
    {
        QFETCH(QString, how);
        Fixture f;
        const auto other = f.manager.createWindow();
        f.manager.addTab(other, {QStringLiteral("Other")});
        f.show();
        QVERIFY(f.manager.setToolbarWidth(f.id, "test.bar", 40));
        const auto before = f.manager.saveLayout();
        QSignalSpy failures(&f.manager, &WindowManager::commandFailed);
        QVERIFY(f.manager.execute("window.toolbar.resetSize", {}, f.id));
        QTRY_VERIFY(popup(f.view));
        const QPointer<QQuickWindow> picker(popup(f.view));
        QVERIFY(QTest::qWaitForWindowExposed(picker));
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = namedItem(picker->contentItem(), "Test")));
        if (how == "close") {
            QVERIFY(f.manager.requestCloseWindow(f.id));
            QTRY_VERIFY(!picker || !picker->isVisible());
            QCOMPARE(failures.count(), 0);
            return;
        }
        if (how == "cancel") QTest::keyClick(picker, Qt::Key_Escape);
        else QTest::mouseClick(picker, Qt::LeftButton, Qt::NoModifier, middleOf(row));
        QTRY_VERIFY(!popup(f.view));
        if (how == "cancel") QCOMPARE(f.manager.saveLayout(), before);
        else QTRY_COMPARE(f.state().width, -1);
    }

    // The title opens the command panel; a window that shows one bar of tabs
    // only has that in its place.
    void theTitleOpensTheCommandPanel()
    {
        Fixture f;
        f.show();
        const auto* title = stripItem(f.view, "title");
        const auto* tabs = stripItem(f.view, "tabs");
        QVERIFY(tabs->shown() != title->shown());
        const auto split = f.manager.addTab(f.id, {QStringLiteral("Beside")}, f.manager.model().groupForTab(f.tab));
        QVERIFY(f.manager.moveTab(split, f.manager.model().groupForTab(f.tab), Placement::Right));
        QTRY_VERIFY(title->shown() && !tabs->shown());
        QVERIFY(comesToRest(stripItem(f.view, "title")));
        click(f.view, title);
        QTRY_VERIFY(commandPanel("CommandPalette"));
        QTest::keyClick(f.view, Qt::Key_Escape);
        QTRY_VERIFY(!commandPanel("CommandPalette"));
    }

    // The window may lose the pointer while a strip is held.
    void canceledDragPutsStripBack()
    {
        Fixture f;
        f.show();
        const QPointer<StripItem> strip(f.bar());
        const auto profiles = f.manager.saveLayout().value("toolbarProfiles");
        const auto before = f.rows(ToolbarArea::Top);
        QVERIFY(comesToRest(strip));
        QuickPointer pointer(f.view);
        pointer.press(f.global(middleOf(f.button(0))));
        const QPoint start(4, middleOf(strip).y());
        pointer.move(f.global(start));
        QTRY_VERIFY(strip->held());
        QCOMPARE(f.rows(ToolbarArea::Top).first().first(), QStringLiteral("test.bar"));

        QEvent deactivate(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(f.view, &deactivate);
        pointer.release(f.global(start));

        QTRY_VERIFY(!strip->held());
        QCOMPARE(f.rows(ToolbarArea::Top), before);
        QCOMPARE(f.manager.saveLayout().value("toolbarProfiles"), profiles);
    }

    // Canceling a strip width pull restores the width from before the press
    // and does not commit a custom width.
    void canceledEndPullRestoresPreviousWidth()
    {
        Fixture f(6);
        f.show();
        const auto profiles = f.manager.saveLayout().value("toolbarProfiles");
        const auto* strip = f.bar();
        QVERIFY(comesToRest(f.bar()));
        const int natural = qRound(strip->width());
        const auto* end = namedItem(f.bar(), "StripLeftEnd");
        QVERIFY(end && end->isVisible());
        QuickPointer pointer(f.view);
        const auto from = f.global(middleOf(end));
        pointer.press(from);
        pointer.move(from + QPoint(natural / 2, 0));
        QTRY_VERIFY(strip->place().width() < natural);

        QEvent deactivate(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(f.view, &deactivate);
        pointer.release(from + QPoint(natural / 2, 0));

        QTRY_COMPARE(qRound(strip->place().width()), natural);
        QCOMPARE(f.state().width, -1);
        QCOMPARE(f.manager.saveLayout().value("toolbarProfiles"), profiles);
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickToolbarTest, "quick-toolbar", Gui)
#include "quick_toolbar_test.moc"
