// SPDX-License-Identifier: MIT
// Label storage, immutable publication and title widths.
#include "docking/tab_label_store.hpp"
#include <QFontMetrics>
#include <QGuiApplication>
#include <QIcon>
#include <QPixmap>
#include <QTest>
#include "support/test_main.hpp"

using namespace window_system;

class TabLabelStoreTest final : public QObject {
    Q_OBJECT
private slots:
    void retainedContentSurvivesRenumberingStyleChangesAndSourceDestruction()
    {
        std::shared_ptr<const TabLabelContent> old, changed;
        auto style = std::make_shared<TabStripLabelStyle>();
        style->font = QGuiApplication::font(); style->showNumbers = true;
        TabColorPreset preset; preset.id = QStringLiteral("accent"); style->colors.append(preset);
        {
            TabLabelStore store;
            store.append({}, QStringLiteral("First")); store.append({}, QStringLiteral("Second"));
            const auto id = QUuid::createUuid(); QVERIFY(store.setData(1, id));
            QVERIFY(store.setColor(1, preset.id));
            old = store.content(1, style);
            QCOMPARE(store.content(1, style).get(), old.get());
            QCOMPARE(old->number, QStringLiteral("2")); QVERIFY(old->preset);
            store.removeAt(0); QCOMPARE(store.indexOf(id), 0);
            const auto renumbered = store.content(0, style);
            QCOMPARE(renumbered->number, QStringLiteral("1")); QVERIFY(renumbered != old);
            store.setToolTip(0, QStringLiteral("Tip"));
            QCOMPARE(store.content(0, style).get(), renumbered.get());
            QPixmap picture(16, 16); picture.fill(Qt::red);
            QVERIFY(store.setIcon(0, QIcon(picture)));
            QVERIFY(!store.content(0, style)->icon.isNull()); QVERIFY(renumbered->icon.isNull());
            QVERIFY(store.setTitle(0, QStringLiteral("Changed")));
            auto next = std::make_shared<TabStripLabelStyle>(*style); next->showNumbers = false;
            changed = store.content(0, next);
            QVERIFY(changed->number.isEmpty()); QCOMPARE(changed->style.get(), next.get());
        }
        QCOMPARE(old->title, QStringLiteral("Second")); QCOMPARE(old->number, QStringLiteral("2"));
        QCOMPARE(old->preset->id, QStringLiteral("accent"));
        QCOMPARE(changed->title, QStringLiteral("Changed"));
    }

    void changedTitlesAreMeasuredAloneAndAFontChangeMeasuresAll()
    {
        TabLabelStore store;
        for (const auto& title : {QStringLiteral("First 标题"), QStringLiteral("Second"), QStringLiteral("&Mnemonic 标题")}) store.append({}, title);
        QFont font = QGuiApplication::font(); font.setPixelSize(15);
        const auto width = [&](int index) { return QFontMetrics(font).size(Qt::TextShowMnemonic | Qt::TextSingleLine, store.title(index)).width(); };
        store.measureTitles(font);
        for (int index = 0; index < 3; ++index) QCOMPARE(store.at(index).titleWidth, width(index));
        const int first = store.at(0).titleWidth;
        font.setPixelSize(23);
        QVERIFY(store.setTitle(1, QStringLiteral("Changed 第二个标题")));
        store.measureTitles(font);
        QCOMPARE(store.at(0).titleWidth, first); QCOMPARE(store.at(1).titleWidth, width(1));
        store.measureTitles(font, true);
        QVERIFY(store.at(0).titleWidth > first); QCOMPARE(store.at(0).titleWidth, width(0));
        QVERIFY(!store.setTitle(-1, QStringLiteral("Invalid"))); QCOMPARE(store.size(), 3);
    }
};

WINDOW_SYSTEM_TEST_MAIN(TabLabelStoreTest, "tab-label-store", Gui)
#include "tab_label_store_test.moc"
