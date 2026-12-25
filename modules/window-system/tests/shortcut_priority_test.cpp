// SPDX-License-Identifier: MIT
#include "platform/shortcut_priority.hpp"
#include <QKeySequence>
#include <QScopeGuard>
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
};

WINDOW_SYSTEM_TEST_MAIN(ShortcutPriorityTest, "shortcut-priority", Core)
#include "shortcut_priority_test.moc"
