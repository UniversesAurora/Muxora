// SPDX-License-Identifier: MIT
// The room a rail button gives its title.
#include "style/edge_tab_label.hpp"

#include <QGuiApplication>
#include <QTest>
#include "support/test_main.hpp"
#include <QTextLayout>

using namespace window_system;

class EdgeTabLabelTest final : public QObject {
    Q_OBJECT
private slots:
    // Italic overhangs, tall scripts and emoji reach past the text's advance
    // and line; the room encloses them all.
    void titleSizeEnclosesTheInk()
    {
        QFont font = QGuiApplication::font(); font.setPixelSize(31); font.setItalic(true);
        for (const auto& text : {QStringLiteral("ffff jjjj"), QStringLiteral("工作区 17"),
                                QString::fromUtf8("A 😀 👩🏽‍💻 Ω العربية")}) {
            for (auto direction : {Qt::LeftToRight, Qt::RightToLeft}) {
                QTextLayout reference(text, font); QTextOption option;
                option.setWrapMode(QTextOption::NoWrap); option.setTextDirection(direction);
                reference.setTextOption(option); reference.beginLayout(); auto line = reference.createLine();
                line.setLineWidth(0x01000000); reference.endLayout();
                QRectF ink(0, 0, line.horizontalAdvance(), line.ascent() + line.descent());
                for (const auto& run : line.glyphRuns()) {
                    const auto glyphs = run.glyphIndexes(); const auto positions = run.positions();
                    for (qsizetype i = 0; i < glyphs.size(); ++i) ink |= run.rawFont().boundingRect(glyphs[i]).translated(positions[i]);
                }
                const auto size = edgeTabTitleSize(text, font, direction);
                QVERIFY2(size.width() >= ink.width() && size.height() >= ink.height(), qPrintable(text));
                QVERIFY2(size.width() <= ink.width() + 2 && size.height() <= ink.height() + 2, qPrintable(text));
            }
        }
    }
};

WINDOW_SYSTEM_TEST_MAIN(EdgeTabLabelTest, "edge-tab-label", Gui)
#include "edge_tab_label_test.moc"
