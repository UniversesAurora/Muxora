// SPDX-License-Identifier: MIT
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>

using namespace window_system;

class ContextKeysTest : public QObject {
    Q_OBJECT
private slots:
    void builtInKeysDescribeTheTarget()
    {
        WindowManager manager;
        const auto window = manager.createWindow();
        const auto first = manager.addTab(window, {"One", "terminal", {}});
        const auto second = manager.addTab(window, {"Two", "files", {}});
        QVERIFY(!manager.splitPane(second, manager.model().tab(second)->activePane, Placement::Right).isNull());
        const auto floating = manager.createWindow(WindowKind::Floating);
        manager.addTab(floating, {"Four", "terminal", {}});

        CommandContext target = manager.context(window);
        auto keys = manager.contextKeys(target);
        QCOMPARE(keys.value("windowKind").toString(), QString("workbench"));
        QCOMPARE(keys.value("groupLocation").toString(), QString("central"));
        QCOMPARE(keys.value("viewMode").toString(), QString("normal"));
        QCOMPARE(keys.value("tabCount").toInt(), 2);
        QCOMPARE(keys.value("paneCount").toInt(), 2);
        QCOMPARE(keys.value("groupCount").toInt(), 1);
        QCOMPARE(keys.value("contentType").toString(), manager.paneOptions(target.pane).contentType);
        QCOMPARE(keys.value("zenMode"), QVariant(false));
        QCOMPARE(keys.value("keybindingSequencePending"), QVariant(false));

        target.tab = first; target.pane = manager.model().tab(first)->activePane;
        keys = manager.contextKeys(target);
        QCOMPARE(keys.value("contentType").toString(), QString("terminal"));
        QCOMPARE(keys.value("paneCount").toInt(), 1);
        QCOMPARE(manager.contextKeys(manager.context(floating)).value("windowKind").toString(), QString("floating"));
        QVERIFY(!manager.contextKeys({}).contains("windowKind"));
    }

    void onlyNamedPlainValuesUpToTheLimitAreKept()
    {
        WindowManager manager;
        for (const auto& name : {QString(), QString("1a"), QString("a b"), QString("a\n"), QString("ä"), QString(65, 'a')})
            QVERIFY2(!manager.setContextKey(name, true), qPrintable(name));
        QVERIFY(manager.setContextKey(QString(64, 'a'), true));
        QVERIFY(!manager.setContextKey("map", QVariantMap{}));
        QVERIFY(manager.setContextKey("list", QStringList{"x"}));
        for (int i = 2; i < 256; ++i) QVERIFY(manager.setContextKey(QString("k%1").arg(i), i));
        QVERIFY(!manager.setContextKey("more", 1));
        QVERIFY(manager.setContextKey("k2", 0));
        QVERIFY(manager.setContextKey("k2", {}));
        QVERIFY(!manager.contextKeys({}).contains("k2"));
        QVERIFY(manager.setContextKey("more", 1));
    }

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

QTEST_MAIN(ContextKeysTest)
#include "context_keys_test.moc"
