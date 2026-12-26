// SPDX-License-Identifier: MIT
// The accent color: that of the system, one of those offered, or any other.
#include "platform/system_accent.hpp"
#include "settings/setting_description.hpp"
#include "support/test_main.hpp"
#include <window_system/interface_appearance.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/system_theme.hpp>
#include <window_system/theme.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QPalette>
#include <QTest>

#include <algorithm>

using namespace window_system;

class SystemThemeTest final : public QObject {
    Q_OBJECT
private slots:
    void accentFollowsTheSystemUntilAnotherIsChosen()
    {
        const auto before = QGuiApplication::palette();
        const auto restore = qScopeGuard([&] { QGuiApplication::setPalette(before); });
        const auto choose = [&](const QColor& color) {
            auto palette = before;
            palette.setColor(QPalette::Highlight, color);
            palette.setColor(QPalette::Accent, color);
            QGuiApplication::setPalette(palette);
        };
        InterfaceAppearanceController appearance;
        WindowManager manager;
        choose(QColor(0x10, 0x80, 0x40));
        followSystemTheme(manager);
        QCOMPARE(manager.theme().accent, QColor(0x10, 0x80, 0x40));
        choose(QColor(0x90, 0x20, 0x60));
        QTRY_COMPARE(manager.theme().accent, QColor(0x90, 0x20, 0x60));

        auto& settings = manager.settings();
        const auto id = QStringLiteral("workbench.accentColor");
        QVERIFY(settings.setValue(id, QStringLiteral("#123456")));
        QCOMPARE(manager.theme().accent, QColor(0x12, 0x34, 0x56));
        choose(QColor(0x10, 0x80, 0x40));
        QCoreApplication::processEvents();
        QCOMPARE(manager.theme().accent, QColor(0x12, 0x34, 0x56));
        QVERIFY(settings.setValue(id, QStringLiteral("orange")));
        QCOMPARE(manager.theme().accent, QColor(0xf7, 0x82, 0x1b));
        for (const auto* wrong : {"mauve", "#12345", "#12345678", ""}) QVERIFY(!settings.setValue(id, QLatin1String(wrong)));
        QVERIFY(settings.setValue(id, QStringLiteral("system")));
        QCOMPARE(manager.theme().accent, QColor(0x10, 0x80, 0x40));
    }

    // A host may leave out the font and scale of the interface.
    void settingHasAPageOfItsOwn()
    {
        WindowManager manager;
        followSystemTheme(manager);
        const auto pages = settingCategories(&manager);
        for (const auto& setting : describeSettings(&manager, [] { return WindowId{}; }))
            QVERIFY2(std::ranges::find(pages, setting.category, &SettingCategory::id) != pages.end(), qPrintable(setting.id));
    }
};

WINDOW_SYSTEM_TEST_MAIN(SystemThemeTest, "system-theme", Gui)
#include "system_theme_test.moc"
