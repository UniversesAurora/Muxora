// SPDX-License-Identifier: MIT
#include <window_system/localization.hpp>
#include "style/tab_appearance_p.hpp"
#include "localization/display_names.hpp"
#include "quick/text_item.hpp"
#include "translation_checks.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

class LocalizationTest final : public QObject {
    Q_OBJECT
private slots:
    void stableLanguageIds();
    void requestedLanguageNeedsRestart();
    void missingHostCatalogDoesNotInstallPartialLanguage();
    void customColorNamesRemainContent();
    void embeddedTranslationsMatchTheCatalogs();
    void englishIsTheDefaultLanguage();
    void chineseTitlesWithAccessKeysAreShownWhole();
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

// The program shows what the editable catalogs say, in each plural form.
void LocalizationTest::embeddedTranslationsMatchTheCatalogs()
{
    for (const auto language : {UiLanguage::English, UiLanguage::SimplifiedChinese}) {
        TranslationManager translations;
        QVERIFY(translations.installLanguage(language));
        const auto path = QDir(translation_test::repositoryPath()).filePath(
            QStringLiteral("modules/window-system/translations/window_system_%1.ts").arg(uiLanguageId(language)));
        const auto catalog = translation_test::readCatalog(path);
        QVERIFY2(catalog.error.isEmpty(), qPrintable(catalog.error));
        QVERIFY(!catalog.messages.isEmpty());
        for (const auto& message : catalog.messages) {
            const auto context = message.context.toUtf8(), source = message.source.toUtf8(), comment = message.comment.toUtf8();
            for (const int count : (message.plural ? QList<int>{0, 1, 2} : QList<int>{-1})) {
                const int form = message.plural && language == UiLanguage::English && count != 1 ? 1 : 0;
                QVERIFY2(form < message.forms.size(), source.constData());
                auto expected = message.forms[form];
                if (message.plural) expected.replace(QStringLiteral("%n"), QString::number(count));
                QCOMPARE(QCoreApplication::translate(context.constData(), source.constData(),
                    comment.isEmpty() ? nullptr : comment.constData(), count), expected);
            }
        }
    }
}

void LocalizationTest::englishIsTheDefaultLanguage()
{
    TranslationManager translations;
    QCOMPARE(translations.activeLanguage(), UiLanguage::English);
    QCOMPARE(QCoreApplication::translate("WindowSystem", "Settings"), QStringLiteral("Settings"));
}

// The title is of two scripts, unlike the English ones.
void LocalizationTest::chineseTitlesWithAccessKeysAreShownWhole()
{
    using quick::TextLine;
    const QString title = QStringLiteral("文件(&F)");
    const QFont font = QGuiApplication::font();
    const int width = quick::TextItem::width(title, font, TextLine::Keys::Underlined);
    quick::TextItem item;
    item.show({.text = title, .keys = TextLine::Keys::Underlined, .font = font, .room = {width, 30}});
    QCOMPARE(item.shown(), QStringLiteral("文件(F)"));
    item.show({.text = title, .keys = TextLine::Keys::Underlined, .font = font, .room = {width - 4, 30}});
    QVERIFY(item.shown().endsWith(QChar(0x2026)));
}

WINDOW_SYSTEM_TEST_MAIN(LocalizationTest, "localization", Gui)
#include "localization_test.moc"
