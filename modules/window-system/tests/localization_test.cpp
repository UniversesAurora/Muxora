// SPDX-License-Identifier: MIT
#include <window_system/localization.hpp>
#include "style/tab_appearance_p.hpp"
#include "localization/display_names.hpp"
#include "translation_checks.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>

using namespace window_system;

class LocalizationTest final : public QObject {
    Q_OBJECT
private slots:
    void stableLanguageIds();
    void requestedLanguageNeedsRestart();
    void missingHostCatalogDoesNotInstallPartialLanguage();
    void customColorNamesRemainContent();
    void catalogsHaveNoUnfinishedMessages();
    void sourceLanguageIsEnglish();
};

void LocalizationTest::stableLanguageIds()
{
    QCOMPARE(supportedUiLanguages().size(), 3);
    for (const auto language : supportedUiLanguages()) QCOMPARE(uiLanguageFromId(uiLanguageId(language)), language);
    QCOMPARE(uiLanguageFromId(QStringLiteral("zh-CN")), UiLanguage::SimplifiedChinese);
    QCOMPARE(uiLanguageFromId(QStringLiteral("en-US")), UiLanguage::English);
    QCOMPARE(uiLanguageFromId(QStringLiteral("unknown")), UiLanguage::System);
    QCOMPARE(uiLanguageName(UiLanguage::SimplifiedChinese), QStringLiteral("简体中文"));
    QCOMPARE(uiLanguageName(UiLanguage::English), QStringLiteral("English"));
}

void LocalizationTest::requestedLanguageNeedsRestart()
{
    TranslationManager translations;
    QVERIFY(translations.installLanguage(UiLanguage::SimplifiedChinese));
    QVERIFY(!translations.restartRequired());
    QSignalSpy changes(&translations, &TranslationManager::requestedLanguageChanged);
    translations.setRequestedLanguage(UiLanguage::English);
    QCOMPARE(changes.size(), 1);
    QCOMPARE(translations.requestedLanguage(), UiLanguage::English);
    QCOMPARE(translations.activeLanguage(), UiLanguage::SimplifiedChinese);
    QVERIFY(translations.restartRequired());
    QCOMPARE(QCoreApplication::translate("WindowSystem", "Settings"), QStringLiteral("设置"));
    translations.setRequestedLanguage(UiLanguage::SimplifiedChinese);
    QVERIFY(!translations.restartRequired());
    translations.setRequestedLanguage(UiLanguage(-1));
    QCOMPARE(translations.requestedLanguage(), UiLanguage::SimplifiedChinese);
    QVERIFY(!translations.installLanguage(UiLanguage(-1)));
}

void LocalizationTest::missingHostCatalogDoesNotInstallPartialLanguage()
{
    TranslationManager translations;
    translations.addCatalog(QStringLiteral(":/missing-host/i18n/catalog"));
    QVERIFY(!translations.installLanguage(UiLanguage::English));
    QCOMPARE(QCoreApplication::translate("WindowSystem", "Settings"), QStringLiteral("Settings"));
    QCOMPARE(translations.requestedLanguage(), UiLanguage::System);
    QVERIFY(!translations.restartRequired());
}

void LocalizationTest::customColorNamesRemainContent()
{
    TranslationManager translations;
    QVERIFY(translations.installLanguage(UiLanguage::SimplifiedChinese));
    auto preset = defaultTabColorPresets().first();
    // The stored name is the English ID-like source; only its display is translated.
    QCOMPARE(preset.name, QStringLiteral("Gray"));
    QCOMPARE(tabColorDisplayName(preset), QStringLiteral("灰色"));
    preset.name = QStringLiteral("我的颜色");
    QCOMPARE(tabColorDisplayName(preset), preset.name);
    preset.id = QStringLiteral("custom"); preset.name = QStringLiteral("Gray");
    QCOMPARE(tabColorDisplayName(preset), preset.name);
}

void LocalizationTest::catalogsHaveNoUnfinishedMessages()
{
    for (const auto language : {UiLanguage::English, UiLanguage::SimplifiedChinese}) {
        TranslationManager translations;
        QVERIFY(translations.installLanguage(language));
        const auto path = QDir(translation_test::repositoryPath()).filePath(
            QStringLiteral("modules/window-system/translations/window_system_%1.ts").arg(uiLanguageId(language)));
        const auto catalog = translation_test::readCatalog(path);
        const auto error = translation_test::validateCatalog(catalog);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        // Check the embedded result too, not just the editable catalog.
        for (const auto& message : catalog.messages) {
            const auto context = message.context.toUtf8(), source = message.source.toUtf8(), comment = message.comment.toUtf8();
            for (const int count : (message.plural ? QList<int>{0, 1, 2} : QList<int>{-1})) {
                const int form = message.plural && language == UiLanguage::English && count != 1 ? 1 : 0;
                auto expected = message.forms[form];
                if (message.plural) expected.replace(QStringLiteral("%n"), QString::number(count));
                QCOMPARE(QCoreApplication::translate(context.constData(), source.constData(),
                    comment.isEmpty() ? nullptr : comment.constData(), count), expected);
            }
        }
    }
}

void LocalizationTest::sourceLanguageIsEnglish()
{
    TranslationManager translations;
    QCOMPARE(translations.activeLanguage(), UiLanguage::English);
    QCOMPARE(QCoreApplication::translate("WindowSystem", "Settings"), QStringLiteral("Settings"));
    for (const auto& language : {QStringLiteral("en"), QStringLiteral("zh_CN")}) {
        const auto catalog = translation_test::readCatalog(QDir(translation_test::repositoryPath()).filePath(
            QStringLiteral("modules/window-system/translations/window_system_%1.ts").arg(language)));
        QVERIFY2(catalog.error.isEmpty(), qPrintable(catalog.error));
        QCOMPARE(catalog.sourceLanguage, QStringLiteral("en"));
        for (const auto& message : catalog.messages)
            QVERIFY2(!message.source.contains(QRegularExpression(QStringLiteral("[\\x{4E00}-\\x{9FFF}]"))), qPrintable(message.source));
    }
}

QTEST_MAIN(LocalizationTest)
#include "localization_test.moc"
