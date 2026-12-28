#include "link_finder.hpp"

#include <terminal_core/terminal.hpp>

#include <QTest>

using namespace Qt::StringLiterals;
using namespace terminal_core;

class LinkFinderTest : public QObject {
    Q_OBJECT

private slots:
    void findsLinks_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("at");
        QTest::addColumn<QString>("address");
        const auto site = u"https:/" "/a.b/c"_s;
        QTest::newRow("first") << site << 0 << site;
        QTest::newRow("last") << site << 12 << site;
        QTest::newRow("after") << site + u" x"_s << 14 << QString();
        QTest::newRow("sentence") << u"See "_s + site + u"."_s << 6 << site;
        QTest::newRow("full stop") << u"See "_s + site + u"."_s << 17 << QString();
        QTest::newRow("parentheses") << u"("_s + site + u")"_s << 3 << site;
        QTest::newRow("its own parentheses") << site + u"_(d)"_s << 3 << site + u"_(d)"_s;
        QTest::newRow("quotes") << u"\""_s + site + u"\""_s << 3 << site;
        QTest::newRow("chinese") << u"\u89c1"_s + site + u"\uff0c\u7136"_s << 4 << site;
        QTest::newRow("second") << u"x "_s + site + u" "_s + site + u"d"_s << 18 << site + u"d"_s;
        QTest::newRow("mail") << u"mailto:a@b.c"_s << 3 << u"mailto:a@b.c"_s;
        QTest::newRow("other program") << u"calc:x"_s << 1 << QString();
        QTest::newRow("no address") << u"https:/" "/ x"_s << 1 << QString();
        QTest::newRow("part of a word") << u"x"_s + site << 3 << QString();
    }
    void findsLinks()
    {
        QFETCH(QString, text);
        QFETCH(int, at);
        QFETCH(QString, address);
        Options options;
        options.size = {10, 6, 8, 16}; // Most go over several rows.
        Terminal terminal(options);
        terminal.write(text.toUtf8());
        const auto link = terminal_view::detail::linkAt(terminal.frame(), at % 10, at / 10, [](int, int) { return QString(); });
        QCOMPARE(link.address, address);
        if (address.isEmpty())
            return;
        int cells = 0;
        for (const auto& part : link.cells)
            cells += part.last - part.first + 1;
        QCOMPARE(cells, address.size());
    }

    // Part of it shows while the view stands between two rows.
    void findsLinkOnRowBelow()
    {
        Options options;
        options.size = {20, 2, 8, 16};
        Terminal terminal(options);
        terminal.write("one\r\ntwo\r\nhttps:/" "/a.b/c\r\nfour");
        terminal.scrollToRow(0);
        const Frame frame = terminal.frame();
        QVERIFY(frame.rowBelow);
        const auto link = terminal_view::detail::linkAt(frame, 2, 2, [](int, int) { return QString(); });
        QCOMPARE(link.address, u"https:/" "/a.b/c"_s);
        QCOMPARE(link.cells, (QList<terminal_view::detail::Link::Cells>{{2, 0, 12}}));
    }
};

QTEST_GUILESS_MAIN(LinkFinderTest)
#include "link_finder_test.moc"
