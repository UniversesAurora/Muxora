#include "sessions/app_session_store.hpp"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using Node = AppSessionStore::Node;

class AppSessionsTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(QDir(directory_->path()).mkpath(u"sessions/items"_s));
        QVERIFY(QDir(directory_->path()).mkpath(u"sessions/deleted"_s));
        QVERIFY(write(u"items/a.json"_s, R"({"name": "A", "host": "a.example"})"));
        QVERIFY(write(u"items/b.json"_s, R"({"name": "B", "host": "b.example"})"));
        store_ = std::make_unique<AppSessionStore>(directory_->path());
        QCOMPARE(store_->sessions().keys(), (QStringList{u"a"_s, u"b"_s}));
    }

    void savesWhatIsSetAndLeavesTheRestToTheConfiguration_data()
    {
        QTest::addColumn<SessionTarget>("target");
        QTest::newRow("only a host") << SessionTarget(SshTarget{.host = u"host.example"_s});
        QTest::newRow("directly") << SessionTarget(SshTarget{.host = u"2001:db8::1"_s, .user = u"dev"_s, .port = 2222, .jumps = QStringList()});
        QTest::newRow("jumps") << SessionTarget(SshTarget{.host = u"host"_s, .jumps = QStringList{u"one"_s, u"dev@two:2200"_s}});
        QTest::newRow("Telnet") << SessionTarget(TelnetTarget{u"switch.example"_s, 2323});
        QTest::newRow("raw") << SessionTarget(RawTarget{u"device.example"_s, 4001});
        QTest::newRow("serial") << SessionTarget(SerialTarget{.port = u"COM12"_s, .baudRate = 74880, .dataBits = 7, .parity = SerialTarget::Parity::Odd,
                                                             .stopBits = SerialTarget::StopBits::OneAndHalf, .flowControl = SerialTarget::FlowControl::Software});
    }
    void savesWhatIsSetAndLeavesTheRestToTheConfiguration()
    {
        QFETCH(SessionTarget, target);
        const QString id = store_->add(u"New"_s, target, &error_);
        QVERIFY2(!id.isEmpty(), qPrintable(error_));
        const AppSessionStore reopened(directory_->path());
        QCOMPARE(reopened.sessions()[id].name, u"New"_s);
        QVERIFY(reopened.sessions()[id].target == target);
    }

    void rawNeedsAPort()
    {
        QVERIFY(write(u"items/c.json"_s, R"({"name": "C", "kind": "raw", "host": "c.example"})"));
        QTRY_COMPARE(store_->problems().keys(), QStringList(path(u"items/c.json"_s)));
        QVERIFY(!store_->sessions().contains(u"c"_s));
    }

    void aBrokenFileIsNamedAndHarmsNoOther()
    {
        QVERIFY(write(u"items/a.json"_s, "{"));
        QTRY_COMPARE(store_->problems().keys(), QStringList(path(u"items/a.json"_s)));
        QCOMPARE(std::get<SshTarget>(store_->sessions()[u"a"_s].target).host, u"a.example"_s); // As it was.
        QCOMPARE(AppSessionStore(directory_->path()).sessions().keys(), QStringList(u"b"_s));

        QVERIFY(write(u"items/a.json"_s, R"({"name": "A", "host": "mended.example"})"));
        QTRY_VERIFY(store_->problems().isEmpty());
        QCOMPARE(std::get<SshTarget>(store_->sessions()[u"a"_s].target).host, u"mended.example"_s);
    }

    void followsFilesThatComeAndGo()
    {
        QSignalSpy changed(store_.get(), &AppSessionStore::changed);
        QVERIFY(write(u"items/c.json"_s, R"({"name": "C", "host": "c.example"})"));
        QTRY_VERIFY(store_->sessions().contains(u"c"_s));
        QVERIFY(QFile::remove(path(u"items/c.json"_s)));
        QTRY_VERIFY(!store_->sessions().contains(u"c"_s));
        QVERIFY(changed.size() >= 2);
        QVERIFY(store_->deleted().isEmpty());
    }

    void anEditKeepsCommentsAndWhatItDoesNotKnow()
    {
        QVERIFY(write(u"items/a.json"_s, "{\n  // Mine.\n  \"name\": \"A\",\n  \"host\": \"a.example\",\n"
                                         "  \"user\": \"dev\",\n  \"later\": [1, ], // Theirs.\n}\n"));
        QTRY_COMPARE(std::get<SshTarget>(store_->sessions()[u"a"_s].target).user, u"dev"_s);
        QVERIFY2(store_->update(store_->sessions()[u"a"_s], u"New"_s, SshTarget{.host = u"a.example"_s, .port = 22}, &error_),
                 qPrintable(error_));
        QCOMPARE(store_->sessions()[u"a"_s].name, u"New"_s);
        QVERIFY((std::get<SshTarget>(store_->sessions()[u"a"_s].target) == SshTarget{.host = u"a.example"_s, .port = 22}));
        const QByteArray now = read(u"items/a.json"_s);
        QVERIFY2(now.startsWith("{\n  // Mine.\n  \"name\": \"New\",") && now.contains("\"later\": [1, ]")
                     && now.contains("// Theirs."),
                 now);
    }

    void anEditDoesNotOverwriteWhatSomeoneElseWrote()
    {
        const auto before = store_->sessions()[u"a"_s];
        const QByteArray theirs = R"({"name": "A", "host": "theirs.example"})";
        QVERIFY(write(u"items/a.json"_s, theirs));
        QVERIFY(!store_->update(before, u"Mine"_s, std::get<SshTarget>(before.target), &error_));
        QVERIFY(!error_.isEmpty());
        QCOMPARE(read(u"items/a.json"_s), theirs);
        QCOMPARE(std::get<SshTarget>(store_->sessions()[u"a"_s].target).host, u"theirs.example"_s);
    }

    void restoresWhatWasDeleted()
    {
        const QByteArray before = read(u"items/a.json"_s);
        QVERIFY2(store_->remove(u"a"_s, &error_), qPrintable(error_));
        QCOMPARE(store_->sessions().keys(), QStringList(u"b"_s));

        AppSessionStore reopened(directory_->path());
        QCOMPARE(reopened.deleted().size(), 1);
        QCOMPARE(reopened.deleted().first().session.name, u"A"_s);
        QVERIFY2(reopened.restore(reopened.deleted().first(), &error_), qPrintable(error_));
        QVERIFY(reopened.deleted().isEmpty());
        QCOMPARE(read(u"items/a.json"_s), before);
    }

    void forgetsWhatWasDeletedLongAgo()
    {
        const auto deleted = [](int days, const QString& id) {
            const auto at = QDateTime::currentDateTimeUtc().addDays(-days).toMSecsSinceEpoch();
            return u"deleted/%1_%2.json"_s.arg(at).arg(id);
        };
        const QByteArray session = R"({"name": "Old", "host": "old.example"})";
        QVERIFY(write(deleted(31, u"long"_s), session));
        QVERIFY(write(deleted(29, u"recent"_s), session));
        QVERIFY(write(u"deleted/not-ours.json"_s, session));
        const AppSessionStore reopened(directory_->path());
        QCOMPARE(reopened.deleted().size(), 1);
        QCOMPARE(reopened.deleted().first().session.id, u"recent"_s);
        QCOMPARE(QDir(path(u"deleted"_s)).entryList(QDir::Files).size(), 2);
    }

    void foldersAndOrderAreKept()
    {
        const Node folder{.name = u"Servers"_s, .children = {{.id = u"gone"_s}, {.id = u"b"_s}}};
        QVERIFY2(store_->setTree({folder}, &error_), qPrintable(error_));
        const QList<Node> expected{{.name = u"Servers"_s, .children = {{.id = u"b"_s}}}, {.id = u"a"_s}};
        QVERIFY(store_->tree() == expected);
        QVERIFY(AppSessionStore(directory_->path()).tree() == expected);
    }

    void aBrokenCatalogHidesNothingAndIsNotOverwritten()
    {
        const QByteArray broken = R"([{"name": "Servers", "items": false}])";
        QVERIFY(write(u"catalog.json"_s, broken));
        QTRY_COMPARE(store_->problems().keys(), QStringList(path(u"catalog.json"_s)));
        QVERIFY((store_->tree() == QList<Node>{{.id = u"a"_s}, {.id = u"b"_s}}));
        QVERIFY(!store_->setTree({{.id = u"b"_s}}, &error_));
        QCOMPARE(read(u"catalog.json"_s), broken);
    }

    // They would be readable by everyone who can read the file.
    void takesNoPasswords()
    {
        QVERIFY(store_->add(u"New"_s, SshTarget{.host = u"dev:secret@host"_s}, &error_).isEmpty());
        QVERIFY(store_->add(u"New"_s, SshTarget{.host = u"host"_s, .jumps = QStringList(u"dev:secret@jump"_s)}, &error_).isEmpty());
        QCOMPARE(QDir(path(u"items"_s)).entryList(QDir::Files).size(), 2);
    }

    void savesAndClearsIconWhileKeepingComments()
    {
        QVERIFY(write(u"items/a.json"_s, "{\n  // Mine.\n  \"name\": \"A\",\n  \"host\": \"a.example\"\n}\n"));
        QTRY_VERIFY(store_->sessions()[u"a"_s].bytes.contains("Mine."));
        auto after = store_->sessions()[u"a"_s];
        after.icon = u"os/debian"_s;
        QVERIFY2(store_->update(store_->sessions()[u"a"_s], after, &error_), qPrintable(error_));
        QCOMPARE(store_->sessions()[u"a"_s].icon, u"os/debian"_s);
        QCOMPARE(AppSessionStore(directory_->path()).sessions()[u"a"_s].icon, u"os/debian"_s);
        QVERIFY(read(u"items/a.json"_s).contains("// Mine."));

        auto cleared = store_->sessions()[u"a"_s];
        cleared.icon.clear();
        QVERIFY2(store_->update(store_->sessions()[u"a"_s], cleared, &error_), qPrintable(error_));
        QCOMPARE(store_->sessions()[u"a"_s].icon, QString());
        const QByteArray now = read(u"items/a.json"_s);
        QVERIFY(now.contains("// Mine."));
        QVERIFY(!now.contains("\"icon\""));
    }

    void savesAndClearsFavoriteWhileKeepingComments()
    {
        QVERIFY(write(u"items/a.json"_s, "{\n  // Mine.\n  \"name\": \"A\",\n  \"host\": \"a.example\"\n}\n"));
        QTRY_VERIFY(store_->sessions()[u"a"_s].bytes.contains("Mine."));
        auto after = store_->sessions()[u"a"_s];
        after.favorite = true;
        QVERIFY2(store_->update(store_->sessions()[u"a"_s], after, &error_), qPrintable(error_));
        QVERIFY(store_->sessions()[u"a"_s].favorite);
        QVERIFY(AppSessionStore(directory_->path()).sessions()[u"a"_s].favorite);
        QVERIFY(read(u"items/a.json"_s).contains("// Mine."));

        auto cleared = store_->sessions()[u"a"_s];
        cleared.favorite = false;
        QVERIFY2(store_->update(store_->sessions()[u"a"_s], cleared, &error_), qPrintable(error_));
        QVERIFY(!store_->sessions()[u"a"_s].favorite);
        const QByteArray now = read(u"items/a.json"_s);
        QVERIFY(now.contains("// Mine."));
        QVERIFY(!now.contains("\"favorite\""));
    }

    void savesAndClearsColorOnSessionsAndFolders()
    {
        QVERIFY(write(u"items/a.json"_s, "{\n  // Mine.\n  \"name\": \"A\",\n  \"host\": \"a.example\"\n}\n"));
        QTRY_VERIFY(store_->sessions()[u"a"_s].bytes.contains("Mine."));
        auto after = store_->sessions()[u"a"_s];
        after.color = u"blue"_s;
        QVERIFY2(store_->update(store_->sessions()[u"a"_s], after, &error_), qPrintable(error_));
        QCOMPARE(store_->sessions()[u"a"_s].color, u"blue"_s);
        QCOMPARE(AppSessionStore(directory_->path()).sessions()[u"a"_s].color, u"blue"_s);
        QVERIFY(read(u"items/a.json"_s).contains("// Mine."));

        const QList<Node> tree{{.name = u"Work"_s, .color = u"red"_s, .children = {{.id = u"b"_s}}}, {.id = u"a"_s}};
        QVERIFY2(store_->setTree(tree, &error_), qPrintable(error_));
        QCOMPARE(AppSessionStore(directory_->path()).tree().first().color, u"red"_s);

        // Clearing a folder's color removes the "color" key from catalog.json.
        const QList<Node> clearedTree{{.name = u"Work"_s, .children = {{.id = u"b"_s}}}, {.id = u"a"_s}};
        QVERIFY2(store_->setTree(clearedTree, &error_), qPrintable(error_));
        QCOMPARE(AppSessionStore(directory_->path()).tree().first().color, QString());
        QVERIFY(!read(u"catalog.json"_s).contains("\"color\""));

        auto cleared = store_->sessions()[u"a"_s];
        cleared.color.clear();
        QVERIFY2(store_->update(store_->sessions()[u"a"_s], cleared, &error_), qPrintable(error_));
        QCOMPARE(store_->sessions()[u"a"_s].color, QString());
        QVERIFY(!read(u"items/a.json"_s).contains("\"color\""));
    }

    // Prevents changing or clearing one key inside session.settings from stripping JSONC comments inside "settings".
    void updatesAndClearsOneSettingWhileKeepingInnerComments()
    {
        QVERIFY(write(u"items/a.json"_s,
                      "{\n  // Outer comment.\n  \"name\": \"A\",\n  \"host\": \"a.example\",\n"
                      "  \"settings\": {\n    // Inner comment.\n    \"keep\": 1,\n    \"terminal.fontSize\": 14\n  }\n}\n"));
        QTRY_COMPARE(store_->sessions()[u"a"_s].settings.value(u"terminal.fontSize"_s).toInt(), 14);

        auto edited = store_->sessions()[u"a"_s];
        edited.settings.insert(u"terminal.fontSize"_s, 16);
        QVERIFY2(store_->update(store_->sessions()[u"a"_s], edited, &error_), qPrintable(error_));
        QByteArray now = read(u"items/a.json"_s);
        QVERIFY2(now.contains("// Outer comment.") && now.contains("// Inner comment.") && now.contains("\"keep\": 1"), now);
        QCOMPARE(AppSessionStore(directory_->path()).sessions()[u"a"_s].settings,
                 (QJsonObject{{u"keep"_s, 1}, {u"terminal.fontSize"_s, 16}}));

        auto cleared = store_->sessions()[u"a"_s];
        cleared.settings.remove(u"terminal.fontSize"_s);
        QVERIFY2(store_->update(store_->sessions()[u"a"_s], cleared, &error_), qPrintable(error_));
        now = read(u"items/a.json"_s);
        QVERIFY2(now.contains("// Outer comment.") && now.contains("// Inner comment.") && now.contains("\"keep\": 1"), now);
        QVERIFY2(!now.contains("terminal.fontSize"), now);
        QCOMPARE(AppSessionStore(directory_->path()).sessions()[u"a"_s].settings, (QJsonObject{{u"keep"_s, 1}}));
    }

private:
    QString path(const QString& name) const { return directory_->filePath(u"sessions/"_s + name); }
    bool write(const QString& name, const QByteArray& bytes) const
    {
        QFile file(path(name));
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    }
    QByteArray read(const QString& name) const
    {
        QFile file(path(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<AppSessionStore> store_;
    QString error_;
};

QTEST_GUILESS_MAIN(AppSessionsTest)
#include "app_sessions_test.moc"
