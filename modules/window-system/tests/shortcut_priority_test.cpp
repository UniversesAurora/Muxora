// SPDX-License-Identifier: MIT
// Shortcuts that this program and others have for the whole computer.
#include "platform/shortcut_priority.hpp"
#include <window_system/window_manager.hpp>
#include <QKeySequence>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"
#include <qt_windows.h>

using namespace window_system;

// That the keys then reach the window can only be seen with real keys on the
// user's desktop, which would light up the screen.
class ShortcutPriorityTest final : public QObject {
    Q_OBJECT
private slots:
    void shortcutHeldByAnotherProgram_isFound_data()
    {
        QTest::addColumn<QKeySequence>("shortcut");
        QTest::addColumn<int>("virtualKey");
        // Windows has some letters of its own with all four modifiers.
        QTest::newRow("letter") << QKeySequence("Ctrl+Alt+Shift+Meta+G") << int('G');
        QTest::newRow("digit") << QKeySequence("Ctrl+Alt+Shift+Meta+7") << int('7');
        QTest::newRow("function key") << QKeySequence("Ctrl+Alt+Shift+Meta+F19") << VK_F19;
        QTest::newRow("named key") << QKeySequence("Ctrl+Alt+Shift+Meta+PgDown") << VK_NEXT;
        QTest::newRow("punctuation") << QKeySequence("Ctrl+Alt+Shift+Meta+,") << int(LOBYTE(VkKeyScanW(L',')));
    }
    void shortcutHeldByAnotherProgram_isFound()
    {
        QFETCH(QKeySequence, shortcut);
        QFETCH(int, virtualKey);
        const QList<QKeyCombination> shortcuts{shortcut[0]};
        if (!RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN, UINT(virtualKey)))
            QSKIP("A program on this computer has this hotkey already.");
        auto release = qScopeGuard([] { UnregisterHotKey(nullptr, 1); });
        QCOMPARE(hotkeysOfOtherPrograms(shortcuts), shortcuts);
        release.commit();
        QCOMPARE(hotkeysOfOtherPrograms(shortcuts), QList<QKeyCombination>());
    }

    void shortcutOfAGlobalCommand_isKnownToTheSystemWhileItIsSet()
    {
        const QKeySequence shortcut("Ctrl+Alt+Shift+Meta+F20");
        if (!hotkeysOfOtherPrograms({shortcut[0]}).isEmpty()) QSKIP("A program on this computer has this hotkey already.");
        WindowManager manager;
        QVERIFY(!manager.addTab(manager.createWindow(), {"Tab", "test", {}}).isNull());
        int runs = 0;
        QVERIFY(manager.commands().add({.id = "global", .title = "Global", .category = "test",
            .execute = [&runs](const CommandContext&) { return ++runs > 0; }, .global = true}));
        QVERIFY(manager.commands().setShortcut("global", shortcut));
        QTRY_VERIFY(!hotkeysOfOtherPrograms({shortcut[0]}).isEmpty());
        // What Windows sends when the keys are pressed.
        QVERIFY(PostThreadMessageW(GetCurrentThreadId(), WM_HOTKEY, 0, 0));
        QTRY_COMPARE(runs, 1);
        QVERIFY(manager.commands().setShortcut("global", {}));
        QTRY_VERIFY(hotkeysOfOtherPrograms({shortcut[0]}).isEmpty());
    }

    void globalShortcutHeldByAnotherProgram_isReported()
    {
        const QKeySequence shortcut("Ctrl+Alt+Shift+Meta+F21");
        if (!RegisterHotKey(nullptr, 100, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN, VK_F21))
            QSKIP("A program on this computer has this hotkey already.");
        const auto release = qScopeGuard([] { UnregisterHotKey(nullptr, 100); });
        WindowManager manager;
        QSignalSpy failed(&manager, &WindowManager::commandFailed);
        QVERIFY(manager.commands().add({.id = "global", .title = "Global", .category = "test",
            .execute = [](const CommandContext&) { return true; }, .global = true}));
        QVERIFY(manager.commands().setShortcut("global", shortcut));
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed.first().first().toString().contains(shortcut.toString(QKeySequence::NativeText)));
    }
};

WINDOW_SYSTEM_TEST_MAIN(ShortcutPriorityTest, "shortcut-priority", Gui)
#include "shortcut_priority_test.moc"
