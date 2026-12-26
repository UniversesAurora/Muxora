#include "completion/shell_history.hpp"

#include <QTest>
#include <QTimeZone>

using namespace Qt::StringLiterals;
using muxora::ShellHistoryEntry;
using muxora::ShellHistoryFormat;
using muxora::parseShellHistory;

namespace {

QDateTime utcSeconds(qint64 seconds)
{
    return QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::UTC);
}

QByteArray metafyZsh(QByteArrayView utf8)
{
    QByteArray out;
    out.reserve(utf8.size() * 2);
    for (const char ch : utf8) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte == 0x00 || (byte >= 0x83 && byte <= 0xa2)) {
            out.append(char(0x83));
            out.append(char(byte ^ 0x20u));
        } else {
            out.append(char(byte));
        }
    }
    return out;
}

} // namespace

class ShellHistoryTest final : public QObject {
    Q_OBJECT

private slots:
    void parsesFormats_data()
    {
        QTest::addColumn<ShellHistoryFormat>("format");
        QTest::addColumn<QByteArray>("content");
        QTest::addColumn<QList<ShellHistoryEntry>>("expected");

        QTest::newRow("empty content")
            << ShellHistoryFormat::Bash
            << QByteArray()
            << QList<ShellHistoryEntry>{};

        QTest::newRow("bash plain single and multiline commands")
            << ShellHistoryFormat::Bash
            << QByteArray("git status\n"
                          "echo \"line 1\n"
                          "line 2\"\n"
                          "docker run \\\n"
                          "  --rm alpine\n"
                          "ls -la # don't wait for next line\n"
                          "pwd\n")
            << QList<ShellHistoryEntry>{
                   {.command = u"git status"_s, .count = 1, .lastUsed = std::nullopt, .order = 0},
                   {.command = u"echo \"line 1\nline 2\""_s, .count = 1, .lastUsed = std::nullopt, .order = 1},
                   {.command = u"docker run \\\n  --rm alpine"_s, .count = 1, .lastUsed = std::nullopt, .order = 2},
                   {.command = u"ls -la # don't wait for next line"_s, .count = 1, .lastUsed = std::nullopt, .order = 3},
                   {.command = u"pwd"_s, .count = 1, .lastUsed = std::nullopt, .order = 4},
               };

        QTest::newRow("bash HISTTIMEFORMAT timestamps and multiline blocks")
            << ShellHistoryFormat::Bash
            << QByteArray("#1700000100\n"
                          "git fetch\n"
                          "#1700000200\n"
                          "for x in a b\n"
                          "do\n"
                          "  echo \"$x\"\n"
                          "done\n"
                          "#1700000300\n"
                          "#not-a-timestamp\n"
                          "#1700000400\n"
                          " export SECRET=1\n"
                          "#1700000500\n"
                          "git fetch   \r\n")
            << QList<ShellHistoryEntry>{
                   {.command = u"for x in a b\ndo\n  echo \"$x\"\ndone"_s,
                    .count = 1, .lastUsed = utcSeconds(1'700'000'200), .order = 0},
                   {.command = u"#not-a-timestamp"_s,
                    .count = 1, .lastUsed = utcSeconds(1'700'000'300), .order = 1},
                   {.command = u"git fetch"_s,
                    .count = 2, .lastUsed = utcSeconds(1'700'000'500), .order = 2},
               };

        QTest::newRow("zsh extended timestamps, continuations, and plain fallback")
            << ShellHistoryFormat::Zsh
            << QByteArray("uname -a\n"
                          ": 1700000100:0;git status\n"
                          ":  999999999:12;echo 'hello\\\n"
                          "world'\n"
                          ": 1700000200:0;docker build \\\\\n"
                          "  -t app .\n"
                          ": 1700000300:0; SECRET=1\n"
                          ": 1700000400:0;git status\n")
            << QList<ShellHistoryEntry>{
                   {.command = u"uname -a"_s, .count = 1, .lastUsed = std::nullopt, .order = 0},
                   {.command = u"echo 'hello\nworld'"_s, .count = 1, .lastUsed = utcSeconds(999'999'999), .order = 1},
                   {.command = u"docker build \\\n  -t app ."_s, .count = 1, .lastUsed = utcSeconds(1'700'000'200), .order = 2},
                   {.command = u"git status"_s, .count = 2, .lastUsed = utcSeconds(1'700'000'400), .order = 3},
               };

        {
            QByteArray zshMetafied;
            zshMetafied.append(": 1700000010:0;echo \xe6\x83\xb6\x83\xa7\n"); // `文` (0xE6 0x96 0x87) metafied.
            zshMetafied.append(": 1700000020:0;echo \xe7\x83\xb0\x83\xa3\n"); // `球` (0xE7 0x90 0x83) metafied.
            zshMetafied.append(": 1700000030:0;");
            zshMetafied.append(metafyZsh("git commit -m '部署你好世界'"));
            zshMetafied.append('\n');
            zshMetafied.append(": 1700000040:0;echo 球\n"); // Unmetafied UTF-8 in the same slice.

            QTest::newRow("zsh metafied and plain utf8")
                << ShellHistoryFormat::Zsh
                << zshMetafied
                << QList<ShellHistoryEntry>{
                       {.command = u"echo 文"_s, .count = 1, .lastUsed = utcSeconds(1'700'000'010), .order = 0},
                       {.command = u"git commit -m '部署你好世界'"_s, .count = 1, .lastUsed = utcSeconds(1'700'000'030), .order = 1},
                       {.command = u"echo 球"_s, .count = 2, .lastUsed = utcSeconds(1'700'000'040), .order = 2},
                   };
        }

        QTest::newRow("fish pseudo-yaml escapes and timestamps")
            << ShellHistoryFormat::Fish
            << QByteArray("- cmd: git status\n"
                          "  when: 1700000100\n"
                          "- cmd: printf '%s\\\\n' hi\\nthere\n"
                          "  when: 1700000200\n"
                          "  paths:\n"
                          "    - ./README.md\n"
                          "- cmd: echo a\\\\\\nb\n"
                          "  when: 1700000300\n"
                          "- cmd: ls my\\\\ dir\n"
                          "  when: 1700000400\n"
                          "- cmd:  export SECRET=1\n"
                          "  when: 1700000500\n"
                          "- cmd:git status\n"
                          "  when: 1700000600\n")
            << QList<ShellHistoryEntry>{
                   {.command = u"printf '%s\\n' hi\nthere"_s, .count = 1, .lastUsed = utcSeconds(1'700'000'200), .order = 0},
                   {.command = u"echo a\\\nb"_s, .count = 1, .lastUsed = utcSeconds(1'700'000'300), .order = 1},
                   {.command = u"ls my\\ dir"_s, .count = 1, .lastUsed = utcSeconds(1'700'000'400), .order = 2},
                   {.command = u"git status"_s, .count = 2, .lastUsed = utcSeconds(1'700'000'600), .order = 3},
               };

        QTest::newRow("drops control characters and leading spaces")
            << ShellHistoryFormat::Bash
            << QByteArray(" ls -la\n"
                          "\texport A=1\n"
                          "echo \x1b[31mred\n"
                          "echo\thello\n"
                          "cargo test\n")
            << QList<ShellHistoryEntry>{
                   {.command = u"cargo test"_s, .count = 1, .lastUsed = std::nullopt, .order = 0},
               };
    }

    void parsesFormats()
    {
        QFETCH(ShellHistoryFormat, format);
        QFETCH(QByteArray, content);
        QFETCH(QList<ShellHistoryEntry>, expected);

        QCOMPARE(parseShellHistory({{format, content}}), expected);
    }

    void keepsNewestUniqueEntriesWithinMaximum()
    {
        const QByteArray content("cmd-1\ncmd-2\ncmd-3\ncmd-1\ncmd-4\n");
        const auto parsed = parseShellHistory({{ShellHistoryFormat::Bash, content}}, 2);
        QCOMPARE(parsed, (QList<ShellHistoryEntry>{
            {.command = u"cmd-1"_s, .count = 2, .lastUsed = std::nullopt, .order = 0},
            {.command = u"cmd-4"_s, .count = 1, .lastUsed = std::nullopt, .order = 1},
        }));
    }
};

QTEST_GUILESS_MAIN(ShellHistoryTest)
#include "shell_history_test.moc"
