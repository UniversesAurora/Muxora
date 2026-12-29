// SPDX-License-Identifier: MIT
// The menu of the window: opening it with the pointer and the keys, wide and
// folded into one button, what it follows while the program runs, and that it
// goes with its window. What the menus list is in menu-descriptions.
#include "localization/display_names.hpp"
#include "platform/keyboard_cues.hpp"
#include "quick/popup_menu.hpp"
#include "quick_toolbar_test_support.hpp"
#include "support/test_main.hpp"
#include <window_system/interface_appearance.hpp>
#include <window_system/localization.hpp>
#include <QRegularExpression>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

using namespace window_system;
using namespace quick_toolbar_test;

namespace {

struct Fixture {
    WindowManager manager;
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(manager);
    WindowId id;
    TabId tab;
    QPointer<QQuickWindow> view;
    int runs = 0;
    CommandContext ran;
    bool enabled = true;

    explicit Fixture(WindowKind kind = WindowKind::Workbench)
    {
        workspace->setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        id = manager.createWindow();
        if (kind == WindowKind::Floating) {
            manager.addTab(id, {QStringLiteral("Owner")});
            id = manager.createWindow(kind, {}, id);
        }
        tab = manager.addTab(id, {QStringLiteral("Content")});
    }
    void show(int width = 1000)
    {
        QTRY_VERIFY(workspace->window(id));
        view = workspace->window(id);
        view->resize(width, 600);
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        QTRY_COMPARE(qRound(toolbarsOf(view)->width()), width);
        quick_settle::settle();
    }
    [[nodiscard]] quick::MainMenu* menu() const { return mainMenu(view); }
    [[nodiscard]] QQuickItem* content() const { return workspace->content(manager.model().tab(tab)->activePane); }
    // "test.run" in the menu Window.
    void addCommand()
    {
        Command command;
        command.id = QStringLiteral("test.run"); command.title = QStringLiteral("Run it"); command.menuPath = {QStringLiteral("window")};
        command.enabled = [this](const CommandContext&) { return enabled; };
        command.execute = [this](const CommandContext& context) { ran = context; ++runs; return true; };
        QVERIFY(manager.commands().add(std::move(command)));
    }
    void pressAlt() const { QTest::keyPress(view, Qt::Key_Alt, Qt::AltModifier); }
    void releaseAlt() const { QTest::keyRelease(view, Qt::Key_Alt, Qt::NoModifier); }
    void tapAlt() const { pressAlt(); releaseAlt(); }
    // No menu is open or still to be seen.
    [[nodiscard]] bool closed() const { return !menu()->isOpen() && view->findChildren<quick::PopupMenu*>().isEmpty(); }
};

} // namespace

class QuickMenuBarTest final : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        QTest::failOnWarning(QRegularExpression(QStringLiteral(".*(Unable to assign|TypeError|ReferenceError|Binding loop).*")));
    }

    // As Windows menus: access keys are underlined only while Alt is held,
    // and in a menu opened with it until it closes, unless the system asks
    // for them always.
    void accessKeysShowWithTheKeyboard()
    {
        Fixture f;
        f.show();
        const bool always = keyboardCuesAlwaysShown();
        QCOMPARE(f.menu()->mnemonicsShown(), always);
        f.pressAlt();
        QVERIFY(f.menu()->mnemonicsShown());
        f.releaseAlt();
        QVERIFY(f.menu()->mnemonicsShown());
        QTest::keyClick(f.view, Qt::Key_F);
        QTRY_VERIFY(f.menu()->isOpen());
        QTest::keyClick(f.view, Qt::Key_Escape);
        QTRY_VERIFY(f.closed());
        QTRY_COMPARE(f.menu()->selected(), -1);
        QCOMPARE(f.menu()->mnemonicsShown(), always);
        // Alt+F opens the File menu; it keeps the underlines after Alt goes up.
        f.pressAlt();
        QTest::keyClick(f.view, Qt::Key_F, Qt::AltModifier);
        QTRY_VERIFY(f.menu()->isOpen());
        f.releaseAlt();
        QVERIFY(f.menu()->mnemonicsShown());
        QTest::keyClick(f.view, Qt::Key_Escape);
        QTRY_VERIFY(f.closed());
        QTRY_COMPARE(f.menu()->mnemonicsShown(), always);
    }

    void theWorkspaceCanGoWhileTheKeysAreOnIt()
    {
        Fixture f;
        f.show();
        auto* menu = f.menu();
        QObject::connect(menu, &quick::MainMenu::stateChanged, &f.manager, [&] {
            if (menu->selected() >= 0) f.workspace.reset();
        });
        f.tapAlt();
        QTRY_VERIFY(!f.view);
        QVERIFY(!f.workspace);
    }

    void altLeadsIntoTheMenu_data()
    {
        QTest::addColumn<int>("width");
        QTest::newRow("wide") << 1000;
        QTest::newRow("folded") << 380;
    }
    // Alt alone goes to the menu and back to where the keyboard was, as do Esc,
    // a press elsewhere and another window. With another key or a press, Alt
    // was meant for that.
    void altLeadsIntoTheMenu()
    {
        QFETCH(int, width);
        Fixture f;
        f.show(width);
        const bool folded = width < 1000;
        QTRY_COMPARE(f.menu()->folded(), folded);
        f.content()->forceActiveFocus();
        f.tapAlt();
        QCOMPARE(f.menu()->selected(), 0);
        QTest::keyClick(f.view, Qt::Key_Right);
        QCOMPARE(f.menu()->selected(), folded ? 0 : 1);
        QTest::keyClick(f.view, Qt::Key_Down);
        QTRY_VERIFY(f.menu()->isOpen());
        QCOMPARE(f.menu()->opened(), folded ? -1 : 1);
        QTest::keyClick(f.view, Qt::Key_Escape);
        QTRY_VERIFY(f.closed());
        QTRY_COMPARE(f.menu()->selected(), -1);
        QTRY_VERIFY(f.content()->hasActiveFocus());

        f.pressAlt();
        QTest::keyClick(f.view, Qt::Key_Escape, Qt::AltModifier);
        f.releaseAlt();
        QCOMPARE(f.menu()->selected(), -1);
        f.tapAlt();
        QCOMPARE(f.menu()->selected(), 0);
        f.tapAlt();
        QCOMPARE(f.menu()->selected(), -1);
        QVERIFY(f.content()->hasActiveFocus());
        f.pressAlt();
        click(f.view, f.content());
        f.releaseAlt();
        QCOMPARE(f.menu()->selected(), -1);
        f.tapAlt();
        QCOMPARE(f.menu()->selected(), 0);
        QQuickWindow other;
        other.resize(200, 120); other.show(); other.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QTRY_COMPARE(f.menu()->selected(), -1);
        QVERIFY(f.content()->hasFocus());
    }

    void withAllTitlesHiddenTheButtonOpensTheMenus()
    {
        Fixture f;
        f.show(1400);
        const auto hidden = [&] { return f.manager.toolbarState(f.id, "menu")->hiddenItems; };
        for (const auto* id : {"file", "view", "window"})
            QVERIFY(f.manager.setToolbarItemVisible(f.id, "menu", id, false));
        QCOMPARE(hidden().size(), 3);
        QTRY_VERIFY(f.menu()->folded());
        QVERIFY(comesToRest(menuTitle(f.view, "MenuButton")));
        click(f.view, menuTitle(f.view, "MenuButton"));
        QTRY_VERIFY(dropRow(f.view, "window"));
    }

    // Chinese titles once showed only their first character. In another font
    // they get another width.
    void titlesHaveTheirWidth()
    {
        TranslationManager translations;
        QVERIFY(translations.installLanguage(UiLanguage::SimplifiedChinese));
        InterfaceAppearanceController appearance;
        Fixture f;
        f.show(1400);
        double width = 0;
        for (const int size : {appearance.appearance().fontSize, 26}) {
            auto value = appearance.appearance(); value.fontSize = size;
            QVERIFY(appearance.setAppearance(value));
            QTRY_VERIFY(!f.menu()->folded() && menuTitle(f.view, "file")->width() > width);
            width = menuTitle(f.view, "file")->width();
            for (const auto* id : {"file", "view", "window"}) {
                const auto* title = menuTitle(f.view, id);
                QVERIFY(title);
                const auto* label = title->findChild<QQuickItem*>();
                for (auto* child : title->childItems()) if (child->property("showsAccessKey").isValid()) label = child;
                QTRY_COMPARE(label->width(), label->implicitWidth());
                QVERIFY(label->width() < title->width());
            }
        }
    }

    void aCommandRunsInItsOwnWindow_data()
    {
        QTest::addColumn<int>("width"); QTest::addColumn<bool>("keys");
        QTest::newRow("wide, pointer") << 1000 << false;
        QTest::newRow("wide, keys") << 1000 << true;
        QTest::newRow("folded, pointer") << 380 << false;
        QTest::newRow("folded, keys") << 380 << true;
    }
    // One added later too, for the pane that has the keyboard, which gets it
    // back. While it cannot run, it does not, and the menu says so at once.
    void aCommandRunsInItsOwnWindow()
    {
        QFETCH(int, width); QFETCH(bool, keys);
        Fixture f(WindowKind::Floating);
        const auto pane = f.manager.splitPane(f.tab, f.manager.model().tab(f.tab)->activePane, Placement::Right);
        QVERIFY(f.manager.focusPane(f.tab, pane));
        f.show(width);
        QTRY_COMPARE(f.menu()->folded(), width < 1000);
        f.content()->forceActiveFocus();
        f.addCommand();
        f.enabled = false;
        const auto open = [&] {
            if (keys) QTest::keyClick(f.view, Qt::Key_W, Qt::AltModifier);
            else if (!f.menu()->folded()) openMenu(f.view, "window");
            else {
                QVERIFY(comesToRest(menuTitle(f.view, "MenuButton")));
                click(f.view, menuTitle(f.view, "MenuButton"));
                QTRY_VERIFY(dropRow(f.view, "window"));
                QVERIFY(comesToRest(dropRow(f.view, "window")));
                click(f.view, dropRow(f.view, "window"));
            }
        };
        open();
        if (keys) {
            // Left and right lead to the other menus.
            QVERIFY(keysTo(f.view, "test.run") || dropRow(f.view, "test.run"));
            QTest::keyClick(f.view, Qt::Key_Left);
            QTRY_VERIFY(dropRow(f.view, "workbench.showCommandPalette"));
            QTRY_VERIFY(!dropRow(f.view, "test.run"));
            QTest::keyClick(f.view, Qt::Key_Right);
        }
        QTRY_VERIFY(dropRow(f.view, "test.run"));
        QVERIFY(!dropRow(f.view, "test.run")->isEnabled());
        choose(f.view, "test.run");
        QCOMPARE(f.runs, 0);
        f.enabled = true;
        QVERIFY(f.manager.commands().setShortcut("test.run", QKeySequence("Ctrl+Alt+M")));
        QTRY_VERIFY(dropRow(f.view, "test.run")->isEnabled());
        if (keys) { QVERIFY(keysTo(f.view, "test.run")); QTest::keyClick(f.view, Qt::Key_Return); }
        else choose(f.view, "test.run");
        QTRY_COMPARE(f.runs, 1);
        QCOMPARE(f.ran.window, f.id); QCOMPARE(f.ran.tab, f.tab); QCOMPARE(f.ran.pane, pane);
        QTRY_VERIFY(f.closed());
        QTRY_VERIFY(f.content()->hasActiveFocus());
        QTest::keyClick(f.view, Qt::Key_M, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(f.runs, 2); QCOMPARE(f.ran.pane, pane);
    }

    // With one open, pointing at another title is enough.
    void theOpenMenuFollowsThePointer()
    {
        Fixture f;
        f.show();
        openMenu(f.view, "file");
        QTRY_VERIFY(dropRow(f.view, "window.new"));
        QTest::mouseMove(f.view, middleOf(menuTitle(f.view, "view")));
        QTRY_VERIFY(f.menu()->opened() == 1 && !dropRow(f.view, "window.new"));
        QTest::keyClick(f.view, Qt::Key_Escape);
        QTRY_VERIFY(f.closed());
    }

    // A press on a title that stays opens the menu, and what it is let go on
    // is chosen.
    void aHeldPressGoesOnIntoTheMenu()
    {
        Fixture f;
        f.addCommand();
        f.show();
        QTRY_VERIFY(menuTitle(f.view, "window"));
        QVERIFY(comesToRest(menuTitle(f.view, "window")));
        const auto title = middleOf(menuTitle(f.view, "window"));
        QTest::mousePress(f.view, Qt::LeftButton, Qt::NoModifier, title);
        QTRY_VERIFY(dropRow(f.view, "test.run"));
        QVERIFY(comesToRest(dropRow(f.view, "test.run")));
        const auto row = middleOf(dropRow(f.view, "test.run"));
        for (int step = 1; step <= 4; ++step) QTest::mouseMove(f.view, title + (row - title) * step / 4);
        QTRY_VERIFY(dropRow(f.view, "test.run") && dropRow(f.view, "test.run")->property("highlighted").toBool());
        QTest::mouseRelease(f.view, Qt::LeftButton, Qt::NoModifier, row);
        QTRY_COMPARE(f.runs, 1);
        QTRY_VERIFY(f.closed());
    }

    // The window list follows windows opened and closed after the menu. The
    // chosen window comes back from minimized with its tab, and the list then
    // checks it; an unknown target is refused.
    void theWindowListFollowsTheWindows()
    {
        Fixture f;
        f.show();
        const auto retired = f.manager.createWindow(); f.manager.addTab(retired, {QStringLiteral("Retired")});
        const auto target = f.manager.createWindow(); f.manager.addTab(target, {QStringLiteral("Target")});
        const auto targetTab = f.manager.addTab(target, {QStringLiteral("Kept")});
        const auto row = [](WindowId window) { return window.toString(QUuid::WithoutBraces); };
        QTRY_VERIFY(f.workspace->window(target));
        auto* other = f.workspace->window(target);
        QVERIFY(QTest::qWaitForWindowExposed(other));
        other->showMinimized();
        QTRY_VERIFY(other->windowStates() & Qt::WindowMinimized);
        f.view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(f.view));
        openMenu(f.view, "window");
        QTRY_VERIFY(dropRow(f.view, row(retired)));
        QVERIFY(f.manager.requestCloseWindow(retired));
        QTRY_VERIFY(!dropRow(f.view, row(retired)));
        QVERIFY(f.menu()->isOpen());
        choose(f.view, row(target));
        QTRY_COMPARE(f.manager.context().window, target);
        QTRY_VERIFY(other->isActive());
        QVERIFY(!(other->windowStates() & Qt::WindowMinimized));
        QCOMPARE(f.manager.context(target).tab, targetTab);
        openMenu(other, "window");
        QTRY_VERIFY(dropRow(other, row(target)));
        QVERIFY(dropRow(other, row(target))->property("checked").toBool());
        QVERIFY(!dropRow(other, row(f.id))->property("checked").toBool());
        QVERIFY(!f.manager.execute("window.activate", {{"targetWindow", QUuid::createUuid()}}, f.id));
        QCOMPARE(f.manager.context().window, target);
    }

    void menusComeAndGoWithTheirCommands_data()
    {
        QTest::addColumn<bool>("bySelf");
        QTest::newRow("removed") << false;
        QTest::newRow("while it is asked whether it can run") << true;
    }
    // A title is there as long as a command is in its menu; what was made for
    // it goes too.
    void menusComeAndGoWithTheirCommands()
    {
        QFETCH(bool, bySelf);
        Fixture f;
        f.show(1200);
        qsizetype entries = -1;
        bool leaves = bySelf;
        for (int round = 0; round < 3; ++round) {
            const auto id = QStringLiteral("test.round%1").arg(round);
            Command command;
            command.id = id; command.title = id; command.menuPath = {QStringLiteral("Extra"), QStringLiteral("Nested")};
            command.enabled = [&, id](const CommandContext&) {
                if (std::exchange(leaves, false)) f.manager.commands().remove(id);
                return true;
            };
            command.execute = [](const CommandContext&) { return true; };
            QVERIFY(f.manager.commands().add(std::move(command)));
            if (bySelf) QTRY_VERIFY(!leaves);
            else {
                openMenu(f.view, "extension.Extra");
                QVERIFY(keysTo(f.view, "extension.Extra.Nested"));
                QTest::keyClick(f.view, Qt::Key_Right);
                QTRY_VERIFY(dropRow(f.view, id));
                QTest::keyClick(f.view, Qt::Key_Escape);
                QTest::keyClick(f.view, Qt::Key_Escape);
                QTRY_VERIFY(f.closed());
                QVERIFY(f.manager.commands().remove(id));
            }
            QTRY_VERIFY(!menuTitle(f.view, "extension.Extra"));
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            const auto now = f.view->findChildren<quick::MenuEntry*>().size();
            if (entries < 0) entries = now;
            QCOMPARE(now, entries);
            leaves = bySelf;
        }
    }

    void anOpenMenuGoesWithItsWindow_data()
    {
        QTest::addColumn<int>("width");
        QTest::newRow("wide") << 1000;
        QTest::newRow("folded") << 380;
    }
    void anOpenMenuGoesWithItsWindow()
    {
        QFETCH(int, width);
        Fixture f;
        f.show(width);
        QTRY_COMPARE(f.menu()->folded(), width < 1000);
        const auto* button = menuTitle(f.view, width < 1000 ? QStringLiteral("MenuButton") : QStringLiteral("file"));
        click(f.view, button);
        QTRY_VERIFY(f.menu()->isOpen());
        f.workspace.reset();
        QTRY_VERIFY(!f.view);
    }

    void menuTitlesFollowTheInstalledCatalog_data()
    {
        QTest::addColumn<bool>("chinese");
        QTest::newRow("english") << false;
        QTest::newRow("chinese") << true;
    }
    // The titles of the menu come from the installed catalog: the built-in roots,
    // a host submenu under a known key, and command titles; a host's own
    // menu names and titles stay as it wrote them. English titles carry no
    // Chinese, and categories keep their source keys.
    void menuTitlesFollowTheInstalledCatalog()
    {
        QFETCH(bool, chinese);
        TranslationManager translations;
        QVERIFY(translations.installLanguage(chinese ? UiLanguage::SimplifiedChinese : UiLanguage::English));
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Host title"), QSize(1000, 600)});
        manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        const auto* menu = mainMenu(workspace.window(window)); QVERIFY(menu);
        QVERIFY(manager.commands().add({"host.dynamic", "User command", "tools", {}, {},
            [](const CommandContext&) { return true; }, {"view", "newTab"}}));
        QVERIFY(manager.commands().add({"host.custom", "自定义 command", "Settings", {}, {},
            [](const CommandContext&) { return true; }, {"用户菜单", "Settings"}}));
        const auto submenu = [&](const QStringList& path) -> std::optional<MenuItemDescription> {
            std::function<std::optional<MenuItemDescription>(const QVector<MenuItemDescription>&)> find;
            find = [&](const QVector<MenuItemDescription>& items) -> std::optional<MenuItemDescription> {
                for (const auto& item : items) {
                    if (item.kind == MenuItemDescription::Kind::Submenu && item.path == path) return item;
                    if (auto found = find(item.children)) return found;
                }
                return std::nullopt;
            };
            return find(menu->items());
        };
        QTRY_VERIFY(submenu({QStringLiteral("view"), QStringLiteral("newTab")}));
        QCOMPARE(submenu({QStringLiteral("view"), QStringLiteral("newTab")})->action.title,
            chinese ? QStringLiteral("新建标签") : QStringLiteral("New tab"));
        QTRY_VERIFY(submenu({QStringLiteral("用户菜单")}));
        QCOMPARE(submenu({QStringLiteral("用户菜单")})->action.title, QStringLiteral("用户菜单"));
        QCOMPARE(submenu({QStringLiteral("用户菜单"), QStringLiteral("Settings")})->action.title, QStringLiteral("Settings"));
        QVERIFY(!menu->items().isEmpty());
        QCOMPARE(menu->items().first().action.title, chinese ? QStringLiteral("文件(&F)") : QStringLiteral("&File"));
        QCOMPARE(commandCategoryDisplayName(QStringLiteral("tools")), chinese ? QStringLiteral("工具") : QStringLiteral("Tools"));
        QCOMPARE(commandCategoryDisplayName(QStringLiteral("Settings")), QStringLiteral("Settings"));
        const auto* settings = manager.commands().find(QStringLiteral("window.settings")); QVERIFY(settings);
        QCOMPARE(settings->title, chinese ? QStringLiteral("设置") : QStringLiteral("Settings"));
        QCOMPARE(settings->category, QStringLiteral("tools"));
        QCOMPARE(manager.commands().find(QStringLiteral("host.dynamic"))->menuPath,
            QStringList({QStringLiteral("view"), QStringLiteral("newTab")}));
        QCOMPARE(manager.commands().find(QStringLiteral("host.custom"))->title, QStringLiteral("自定义 command"));
        if (!chinese)
            for (const auto& definition : manager.commands().commands())
                if (definition.id != QStringLiteral("host.custom"))
                    QVERIFY2(!definition.title.contains(QRegularExpression(QStringLiteral("[\\x{4E00}-\\x{9FFF}]"))),
                        qPrintable(definition.id + QStringLiteral(": ") + definition.title));
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickMenuBarTest, "quick-menu-bar", Gui)
#include "quick_menu_bar_test.moc"
