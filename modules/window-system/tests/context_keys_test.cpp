// SPDX-License-Identifier: MIT
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

class ContextKeysTest : public QObject {
    Q_OBJECT
private slots:
    void nearerSourcesReplaceFartherOnes()
    {
        WindowManager manager;
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData("import QtQuick; FocusScope { property var windowSystemContextKeys: ({ level: 'outer', outer: 1 })\n"
                          "TextEdit { objectName: 'editor'; focus: true; property var windowSystemContextKeys: ({ level: 'inner' }) } }", QUrl());
        QuickWorkspace workspace(manager);
        QPointer<QQuickItem> item;
        workspace.setContentFactory([&](const TabOptions&, PaneId) { item = qobject_cast<QQuickItem*>(component.create()); return item.data(); });
        const auto window = manager.createWindow();
        const auto tab = manager.addTab(window, {"One", "test", {}});
        const auto pane = manager.model().tab(tab)->activePane;
        const auto value = [&](const QString& key) { return manager.contextKeys(manager.context(window)).value(key).toString(); };

        for (const auto& key : {QStringLiteral("level"), QStringLiteral("outer"), QStringLiteral("place")})
            QVERIFY(manager.setContextKey(key, "global"));
        QCOMPARE(value("place"), QString("global"));
        QVERIFY(manager.setPaneContextKey(pane, "place", "pane"));
        QVERIFY(manager.setPaneContextKey(pane, "level", "pane"));
        QCOMPARE(value("place"), QString("pane"));
        QTRY_VERIFY(item && item->window());
        workspace.window(window)->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(workspace.window(window)));
        QVERIFY(manager.focusPane(tab, pane));
        auto* editor = item->findChild<QQuickItem*>("editor");
        QTRY_VERIFY(editor->hasActiveFocus());
        QCOMPARE(value("level"), QString("inner"));
        QCOMPARE(value("outer"), QString("1"));
        QCOMPARE(manager.contextKeys(manager.context(window)).value("textInputFocus"), QVariant(true));
        editor->setProperty("readOnly", true);
        QCOMPARE(manager.contextKeys(manager.context(window)).value("textInputFocus"), QVariant(false));

        const auto target = manager.context(window);
        QVERIFY(manager.closeTab(tab));
        QVERIFY(!manager.setPaneContextKey(pane, "level", "pane"));
        QCOMPARE(manager.contextKeys(target).value("place").toString(), QString("global"));
    }
};

WINDOW_SYSTEM_TEST_MAIN(ContextKeysTest, "context-keys", Gui)
#include "context_keys_test.moc"
