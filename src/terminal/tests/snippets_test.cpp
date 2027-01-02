// SPDX-License-Identifier: MIT
#include "terminal/snippets.hpp"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <memory>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace terminal_core;

using PlaceholderList = QList<SnippetPlaceholder>;
using PlaceholderValues = QHash<QString, QString>;
Q_DECLARE_METATYPE(PlaceholderList)
Q_DECLARE_METATYPE(PlaceholderValues)

namespace {

// As a keyboard types it.
QList<TypedInput> keys(const QString& text)
{
    QList<TypedInput> typed;
    for (const QChar letter : text) {
        const Qt::Key key = letter == u'\r' ? Qt::Key_Return
            : letter == u'\b'               ? Qt::Key_Backspace
            : letter == u'\t'               ? Qt::Key_Tab
                                            : Qt::Key(letter.toUpper().unicode());
        typed << KeyInput{.key = key, .text = letter};
    }
    return typed;
}

} // namespace

class SnippetsTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        userDirectory_ = directory_->filePath(u"User"_s);
        QVERIFY(QDir().mkpath(userDirectory_));
    }

    void parsesAndExpandsPlaceholders_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<PlaceholderList>("expectedPlaceholders");
        QTest::addColumn<PlaceholderValues>("values");
        QTest::addColumn<QString>("expectedExpanded");

        using Placeholders = PlaceholderList;
        using Values = PlaceholderValues;

        QTest::newRow("plain text")
            << u"ls -la"_s
            << Placeholders{}
            << Values{}
            << u"ls -la"_s;

        QTest::newRow("simple and Chinese placeholders")
            << u"deploy ${service} to ${环境}"_s
            << Placeholders{{u"service"_s, {}}, {u"环境"_s, {}}}
            << Values{{u"service"_s, u"api"_s}, {u"环境"_s, u"生产"_s}}
            << u"deploy api to 生产"_s;

        QTest::newRow("defaults including Chinese, colon, and empty default")
            << u"curl ${地址:http://localhost:8080}/${路径:} --tag ${标签:默认}"_s
            << Placeholders{{u"地址"_s, u"http://localhost:8080"_s}, {u"路径"_s, {}}, {u"标签"_s, u"默认"_s}}
            << Values{{u"路径"_s, u"health"_s}}
            << u"curl http://localhost:8080/health --tag 默认"_s;

        QTest::newRow("explicit empty value overrides default")
            << u"echo '${arg:fallback}'"_s
            << Placeholders{{u"arg"_s, u"fallback"_s}}
            << Values{{u"arg"_s, {}}}
            << u"echo ''"_s;

        QTest::newRow("allowed name characters: letters, digits, underscore, space, hyphen")
            << u"${_id} ${target host} ${my-var_2:ok} ${-flag:v}"_s
            << Placeholders{{u"_id"_s, {}}, {u"target host"_s, {}}, {u"my-var_2"_s, u"ok"_s}, {u"-flag"_s, u"v"_s}}
            << Values{{u"_id"_s, u"1"_s}, {u"target host"_s, u"box"_s}}
            << u"1 box ok v"_s;

        QTest::newRow("invalid name starts and empty names stay untouched")
            << u"${1} ${0abc} ${ leading} ${ } ${} ${:def} ${a.b}"_s
            << Placeholders{}
            << Values{{u"1"_s, u"x"_s}, {u" leading"_s, u"x"_s}}
            << u"${1} ${0abc} ${ leading} ${ } ${} ${:def} ${a.b}"_s;

        QTest::newRow("escaped dollar signs")
            << u"$$ $${name} $$$ $$${name} $"_s
            << Placeholders{{u"name"_s, {}}}
            << Values{{u"name"_s, u"val"_s}}
            << u"$ ${name} $$ $val $"_s;

        QTest::newRow("auto-filled names excluded from prompt list and expanded")
            << u"cd ${cwd} && ssh ${host} 'echo ${selection} ${clipboard} ${extra:1}'"_s
            << Placeholders{{u"extra"_s, u"1"_s}}
            << Values{{u"cwd"_s, u"/app"_s}, {u"host"_s, u"prod"_s}, {u"selection"_s, u"sel"_s}, {u"clipboard"_s, u"clip"_s}}
            << u"cd /app && ssh prod 'echo sel clip 1'"_s;

        QTest::newRow("auto-filled placeholder falls back to default when absent")
            << u"ssh ${host:localhost}"_s
            << Placeholders{}
            << Values{}
            << u"ssh localhost"_s;

        QTest::newRow("deduplicates in first-appearance order and keeps first non-empty default")
            << u"${b} ${a:first} ${b:second} ${a:third} ${b:fourth}"_s
            << Placeholders{{u"b"_s, u"second"_s}, {u"a"_s, u"first"_s}}
            << Values{{u"a"_s, u"A"_s}, {u"b"_s, u"B"_s}}
            << u"B A B A B"_s;

        QTest::newRow("shell $HOME and $(cmd) stay untouched")
            << u"echo $HOME $(uname -a)"_s
            << Placeholders{}
            << Values{{u"HOME"_s, u"/nope"_s}}
            << u"echo $HOME $(uname -a)"_s;

        QTest::newRow("shell ${VAR%suffix}, ${#a}, ${a[0]} stay untouched")
            << u"echo ${VAR%suffix} ${#a} ${a[0]} ${VAR#pre} ${VAR/a/b}"_s
            << Placeholders{}
            << Values{{u"VAR"_s, u"x"_s}, {u"a"_s, u"x"_s}}
            << u"echo ${VAR%suffix} ${#a} ${a[0]} ${VAR#pre} ${VAR/a/b}"_s;

        QTest::newRow("shell ${VAR:-default}, :=, :?, :+ stay untouched")
            << u"echo ${VAR:-默认} ${VAR:=x} ${VAR:?x} ${VAR:+x}"_s
            << Placeholders{}
            << Values{{u"VAR"_s, u"nope"_s}}
            << u"echo ${VAR:-默认} ${VAR:=x} ${VAR:?x} ${VAR:+x}"_s;

        QTest::newRow("unclosed ${ stays untouched without blocking later placeholders")
            << u"a ${unclosed and ${ok:yes} and ${more:still_open"_s
            << Placeholders{{u"ok"_s, u"yes"_s}}
            << Values{}
            << u"a ${unclosed and yes and ${more:still_open"_s;

        QTest::newRow("bare trailing ${ stays untouched")
            << u"tail ${"_s
            << Placeholders{}
            << Values{}
            << u"tail ${"_s;

        QTest::newRow("substituted values are not re-parsed")
            << u"run ${first} then ${second}"_s
            << Placeholders{{u"first"_s, {}}, {u"second"_s, {}}}
            << Values{{u"first"_s, u"${second} $$"_s}, {u"second"_s, u"done"_s}}
            << u"run ${second} $$ then done"_s;

        QTest::newRow("multiline command mixing shell syntax, auto-filled, and user placeholders")
            << u"cd ${cwd}\nexport FOO=${FOO:-bar}\necho $HOME $(date) $$ ${msg:hi}\n"_s
            << Placeholders{{u"msg"_s, u"hi"_s}}
            << Values{{u"cwd"_s, u"/srv"_s}, {u"msg"_s, u"ok"_s}}
            << u"cd /srv\nexport FOO=${FOO:-bar}\necho $HOME $(date) $ ok\n"_s;
    }

    void parsesAndExpandsPlaceholders()
    {
        QFETCH(QString, text);
        QFETCH(PlaceholderList, expectedPlaceholders);
        QFETCH(PlaceholderValues, values);
        QFETCH(QString, expectedExpanded);

        QCOMPARE(snippetPlaceholders(text), expectedPlaceholders);
        QCOMPARE(expandSnippet(text, values), expectedExpanded);
    }

    void makesASnippetOfWhatWasTyped_data()
    {
        QTest::addColumn<QList<TypedInput>>("typed");
        QTest::addColumn<QString>("sent"); // What the snippet sends then.
        QTest::addColumn<bool>("enter");
        QTest::newRow("lines") << keys(u"cd /srv\rls\r"_s) << u"cd /srv\nls"_s << true;
        QTest::newRow("no Enter") << keys(u"git commit"_s) << u"git commit"_s << false;
        QTest::newRow("taken back") << keys(u"lss\b -l\r"_s) << u"ls -l"_s << true;
        QTest::newRow("pasted") << QList<TypedInput>{TextInput{u"a\r\nb"_s, true}, KeyInput{.key = Qt::Key_Return, .text = u"\r"_s}} << u"a\nb"_s << true;
        QTest::newRow("input method") << QList<TypedInput>{TextInput{u"\u4f60\u597d"_s}} << u"\u4f60\u597d"_s << false;
        QTest::newRow("nothing to fill in") << keys(u"echo ${name} $$ $HOME $${x}\r"_s) << u"echo ${name} $$ $HOME $${x}"_s << true;
        QTest::newRow("arrow") << keys(u"ls"_s) + QList<TypedInput>{KeyInput{.key = Qt::Key_Left}} << QString() << false;
        QTest::newRow("Tab") << keys(u"cd sr\t\r"_s) << QString() << false;
        QTest::newRow("only Enter") << keys(u"\r"_s) << QString() << false;
        QTest::newRow("Ctrl+C") << QList<TypedInput>{KeyInput{.key = Qt::Key_C, .modifiers = Qt::ControlModifier, .text = u"\x03"_s}} << QString() << false;
        QTest::newRow("AltGr") << QList<TypedInput>{KeyInput{.key = Qt::Key_At, .modifiers = Qt::ControlModifier | Qt::AltModifier, .text = u"@"_s}}
                               << u"@"_s << false;
    }

    void makesASnippetOfWhatWasTyped()
    {
        QFETCH(QList<TypedInput>, typed);
        QFETCH(QString, sent);
        QFETCH(bool, enter);
        const auto snippet = snippetOfInput(typed);
        QCOMPARE(snippet.has_value(), !sent.isEmpty());
        if (!snippet)
            return;
        QVERIFY(snippetPlaceholders(snippet->text).isEmpty());
        QCOMPARE(expandSnippet(snippet->text, {}), sent);
        QCOMPARE(snippet->enter, enter);
    }

    void savesUpdatesAndRemovesSnippets()
    {
        SnippetStore store(userDirectory_);
        QVERIFY(store.snippets().isEmpty());
        QVERIFY(store.problems().isEmpty());

        QSignalSpy changed(&store, &SnippetStore::changed);
        const Snippet first{
            .name = u"Restart API"_s,
            .text = u"cd /srv/app\nsystemctl restart ${service:api}"_s,
            .folder = u"Ops"_s,
            .description = u"Restart the backend service"_s,
            .enter = false,
            .hosts = {u"session:abc"_s, u"prod-1"_s},
        };
        const Snippet second{
            .name = u"Disk"_s,
            .text = u"df -h"_s,
        };
        QString error;
        QVERIFY2(store.add(first, &error), qPrintable(error));
        QVERIFY2(store.add(second, &error), qPrintable(error));
        QCOMPARE(changed.size(), 2);
        QCOMPARE(store.snippets(), (QList<Snippet>{first, second}));

        const SnippetStore reopened(userDirectory_);
        QVERIFY(reopened.problems().isEmpty());
        QCOMPARE(reopened.snippets(), (QList<Snippet>{first, second}));

        Snippet edited = first;
        edited.name = u"Reload API"_s;
        edited.folder.clear();
        edited.description.clear();
        edited.enter = true;
        edited.hosts.clear();
        QVERIFY2(store.replace(first, edited, &error), qPrintable(error));
        QCOMPARE(store.snippets(), (QList<Snippet>{edited, second}));
        QCOMPARE(SnippetStore(userDirectory_).snippets(), (QList<Snippet>{edited, second}));

        QVERIFY2(store.remove(edited, &error), qPrintable(error));
        QCOMPARE(store.snippets(), (QList<Snippet>{second}));
        QCOMPARE(SnippetStore(userDirectory_).snippets(), (QList<Snippet>{second}));
    }

    void preservesCommentsLayoutAndUnknownFields()
    {
        writeFile("// User snippets\n"
                  "[\n"
                  "  // First entry\n"
                  "  {\n"
                  "    \"name\": \"List\",\n"
                  "    \"text\": \"ls -la\",\n"
                  "    \"folder\": \"Common\",\n"
                  "    \"enter\": true,\n"
                  "    \"extra\": {\"tag\": \"keep\"}, // Custom metadata\n"
                  "  },\n"
                  "  /* Second entry */\n"
                  "  {\n"
                  "    \"name\": \"Uptime\",\n"
                  "    \"text\": \"uptime\",\n"
                  "    \"customFlag\": 42\n"
                  "  }\n"
                  "]\n");

        SnippetStore store(userDirectory_);
        QVERIFY(store.problems().isEmpty());
        QCOMPARE(store.snippets().size(), 2);

        QString error;
        Snippet updated = store.snippets().at(0);
        updated.text = u"ls -lh"_s;
        updated.folder.clear();
        updated.description = u"Human readable"_s;
        QVERIFY2(store.replace(store.snippets().at(0), updated, &error), qPrintable(error));

        QByteArray afterEdit = readFile();
        QVERIFY2(afterEdit.contains("// User snippets"), afterEdit);
        QVERIFY2(afterEdit.contains("// First entry"), afterEdit);
        QVERIFY2(afterEdit.contains("\"extra\": {\"tag\": \"keep\"}"), afterEdit);
        QVERIFY2(afterEdit.contains("// Custom metadata"), afterEdit);
        QVERIFY2(afterEdit.contains("/* Second entry */"), afterEdit);
        QVERIFY2(afterEdit.contains("\"customFlag\": 42"), afterEdit);
        QVERIFY2(afterEdit.contains("\"enter\": true"), afterEdit);
        QVERIFY2(!afterEdit.contains("\"folder\""), afterEdit);

        QVERIFY2(store.add({.name = u"Whoami"_s, .text = u"whoami"_s}, &error), qPrintable(error));
        QVERIFY2(store.remove(store.snippets().at(1), &error), qPrintable(error));
        const QByteArray afterAddRemove = readFile();
        QVERIFY2(afterAddRemove.contains("// User snippets"), afterAddRemove);
        QVERIFY2(afterAddRemove.contains("\"extra\": {\"tag\": \"keep\"}"), afterAddRemove);
        QVERIFY2(afterAddRemove.contains("\"Whoami\""), afterAddRemove);
        QVERIFY2(!afterAddRemove.contains("\"Uptime\""), afterAddRemove);
        QCOMPARE(SnippetStore(userDirectory_).snippets().size(), 2);
    }

    void leavesOutWrongEntries()
    {
        writeFile(R"([
            {"name": "Good 1", "text": "echo 1"},
            "not-an-object",
            {"name": "   ", "text": "missing name"},
            {"name": "No text", "text": ""},
            {"name": "Bad folder", "text": "ls", "folder": 123},
            {"name": "Bad enter", "text": "ls", "enter": "yes"},
            {"name": "Bad hosts type", "text": "ls", "hosts": "prod"},
            {"name": "Bad hosts item", "text": "ls", "hosts": ["prod", 123]},
            {"name": "Good 2", "text": "echo 2", "unknown": true}
        ])");
        SnippetStore store(userDirectory_);
        QCOMPARE(store.snippets(), (QList<Snippet>{{.name = u"Good 1"_s, .text = u"echo 1"_s}, {.name = u"Good 2"_s, .text = u"echo 2"_s}}));
        QCOMPARE(store.problems().size(), 7);

        // They stay in the file for the user to correct, and do not get what was meant for others.
        QString error;
        Snippet edited = store.snippets().at(1);
        edited.name = u"Edited"_s;
        QVERIFY2(store.replace(store.snippets().at(1), edited, &error), qPrintable(error));
        QVERIFY2(store.remove(store.snippets().at(0), &error), qPrintable(error));
        QCOMPARE(store.snippets(), QList<Snippet>{edited});
        QCOMPARE(store.problems().size(), 7);
        QVERIFY(readFile().contains("\"not-an-object\""));
    }

    void keepsLastValidSnippetsAndRefusesWritesWhenFileIsBroken()
    {
        writeFile(R"([{"name": "Keep me", "text": "pwd"}])");
        SnippetStore store(userDirectory_);
        QCOMPARE(store.snippets().size(), 1);
        QVERIFY(store.problems().isEmpty());

        // Broken JSON syntax: keep previous snippets and refuse writes.
        const QByteArray brokenSyntax = "[{\"name\": \"Broken\"";
        writeFile(brokenSyntax);
        QTRY_VERIFY(!store.problems().isEmpty());
        QCOMPARE(store.snippets().size(), 1);
        QCOMPARE(store.snippets().at(0).name, u"Keep me"_s);

        const QString broken = store.problems().first();
        QString error;
        QVERIFY(!store.add({.name = u"New"_s, .text = u"ls"_s}, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!store.replace(store.snippets().at(0), {.name = u"Edit"_s, .text = u"ls"_s}, &error));
        QVERIFY(!store.remove(store.snippets().at(0), &error));
        QCOMPARE(readFile(), brokenSyntax);

        // Valid JSON but wrong root type (object instead of array): keep previous snippets and refuse writes.
        const QByteArray wrongRoot = R"({"name": "Not an array", "text": "ls"})";
        writeFile(wrongRoot);
        QTRY_VERIFY(!store.problems().isEmpty() && store.problems().first() != broken);
        QCOMPARE(store.snippets().size(), 1);
        QCOMPARE(store.snippets().at(0).name, u"Keep me"_s);
        QVERIFY(!store.add({.name = u"New"_s, .text = u"ls"_s}, &error));
        QCOMPARE(readFile(), wrongRoot);

        // Fixing the file clears problems and resumes normal writes.
        writeFile(R"([{"name": "Recovered", "text": "id"}])");
        QTRY_VERIFY(store.problems().isEmpty());
        QCOMPARE(store.snippets().size(), 1);
        QCOMPARE(store.snippets().at(0).name, u"Recovered"_s);
        QVERIFY2(store.add({.name = u"After"_s, .text = u"date"_s}, &error), qPrintable(error));
        QCOMPARE(store.snippets().size(), 2);
    }

    void watchesExternalChangesAndRefusesStaleWrites()
    {
        SnippetStore store(userDirectory_);
        QSignalSpy changed(&store, &SnippetStore::changed);

        writeFile(R"([{"name": "External", "text": "uname -a"}])");
        QTRY_COMPARE(store.snippets().size(), 1);
        QCOMPARE(store.snippets().at(0).name, u"External"_s);
        QVERIFY(!changed.isEmpty());

        // Nothing is written over what this store has not seen yet.
        const Snippet theirs = store.snippets().at(0);
        const QByteArray concurrent = R"([{"name": "Theirs", "text": "uptime"}])";
        writeFile(concurrent);
        QString error;
        QVERIFY(!store.replace(theirs, {.name = u"Mine"_s, .text = u"ls"_s}, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(readFile(), concurrent);
        QCOMPARE(store.snippets().size(), 1);
        QCOMPARE(store.snippets().at(0).name, u"Theirs"_s);

        // Nor does the change go to what is in its place now.
        QVERIFY(!store.replace(theirs, {.name = u"Mine"_s, .text = u"ls"_s}, &error));
        QVERIFY(!store.remove(theirs, &error));
        QCOMPARE(readFile(), concurrent);

        // External removal clears the store.
        QVERIFY(QFile::remove(store.path()));
        QTRY_VERIFY(store.snippets().isEmpty());
        QVERIFY(store.problems().isEmpty());
    }

    void filtersSnippetsForHost()
    {
        writeFile(R"([
            {"name": "Global", "text": "ls"},
            {"name": "Prod only", "text": "systemctl status", "hosts": ["prod-1", "session:id-1"]},
            {"name": "Staging only", "text": "tail -f /var/log/app.log", "hosts": ["staging"]},
            {"name": "Explicit empty hosts", "text": "pwd", "hosts": []}
        ])");

        const SnippetStore store(userDirectory_);
        QCOMPARE(store.snippets().size(), 4);

        const auto names = [](const QList<Snippet>& list) {
            QStringList result;
            for (const Snippet& item : list)
                result.append(item.name);
            return result;
        };

        QCOMPARE(names(store.forHost({})), (QStringList{u"Global"_s, u"Explicit empty hosts"_s}));
        QCOMPARE(names(store.forHost({u""_s})), (QStringList{u"Global"_s, u"Explicit empty hosts"_s}));
        QCOMPARE(names(store.forHost({u"other"_s})), (QStringList{u"Global"_s, u"Explicit empty hosts"_s}));
        QCOMPARE(names(store.forHost({u"staging"_s})), (QStringList{u"Global"_s, u"Staging only"_s, u"Explicit empty hosts"_s}));
        // Multiple matching identifiers for the same terminal list the snippet once, in order.
        QCOMPARE(names(store.forHost({u"session:id-1"_s, u"prod-1"_s})),
                 (QStringList{u"Global"_s, u"Prod only"_s, u"Explicit empty hosts"_s}));
    }

private:
    void writeFile(const QByteArray& bytes) const
    {
        QFile file(QDir(userDirectory_).filePath(u"snippets.json"_s));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(bytes), bytes.size());
    }

    [[nodiscard]] QByteArray readFile() const
    {
        QFile file(QDir(userDirectory_).filePath(u"snippets.json"_s));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> directory_;
    QString userDirectory_;
};

QTEST_GUILESS_MAIN(SnippetsTest)
#include "snippets_test.moc"
