#include "sessions/ssh_config/managed_config_sync.hpp"

#include <QFile>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace muxora::ssh;

class ManagedConfigSyncTest : public QObject {
    Q_OBJECT
private slots:
    void merge_data()
    {
        QTest::addColumn<QJsonObject>("app");
        QTest::addColumn<QJsonObject>("file");
        QTest::addColumn<QJsonObject>("expected");
        QTest::addColumn<QStringList>("conflicts");
        const QJsonObject base{{"Port", 22}}, changed{{"Port", 23}}, other{{"Port", 24}};
        const QJsonObject user{{"Port", 22}, {"User", "me"}};
        QTest::newRow("app") << changed << base << changed << QStringList{};
        QTest::newRow("file") << base << changed << changed << QStringList{};
        QTest::newRow("both") << changed << changed << changed << QStringList{};
        QTest::newRow("independent") << changed << user << QJsonObject{{"Port", 23}, {"User", "me"}} << QStringList{};
        QTest::newRow("different") << changed << other << QJsonObject{} << QStringList{"Port"};
        QTest::newRow("deleted") << base << QJsonObject{} << QJsonObject{} << QStringList{};
        QTest::newRow("delete/edit") << QJsonObject{} << changed << QJsonObject{} << QStringList{QString()};
        QTest::newRow("edit/delete") << changed << QJsonObject{} << QJsonObject{} << QStringList{QString()};
    }

    void merge()
    {
        QFETCH(QJsonObject, app);
        QFETCH(QJsonObject, file);
        QFETCH(QJsonObject, expected);
        QFETCH(QStringList, conflicts);
        const auto result = mergeManaged({{"Port", 22}}, app, file);
        QCOMPARE(result.values, expected);
        QCOMPARE(result.conflicts, conflicts);
    }

    void exportBatchRenameDeleteRestore()
    {
        Fixture f;
        const auto id = f.store.add("Dev Box*!?", SshTarget{.host = "example", .port = 22}, &f.error);
        QVERIFY2(!id.isEmpty(), qPrintable(f.error));
        f.sync.sync();
        QVERIFY(f.read().contains("Host dev-box\n"));
        auto session = f.store.sessions()[id];
        session.alias = "prod";
        for (int port : {23, 24, 25}) {
            std::get<SshTarget>(session.target).port = port;
            QVERIFY(f.store.update(f.store.sessions()[id], session, &f.error));
        }
        QTRY_VERIFY(f.read().contains("Port 25"));
        QVERIFY(f.read().contains("Host prod\n"));
        QCOMPARE(backups(f.path, f.options.backupDirectory).size(), 1);
        QVERIFY(f.store.remove(id, &f.error));
        f.sync.sync();
        QVERIFY(!f.read().contains("Host prod"));
        QVERIFY(f.store.restore(f.store.deleted().first(), &f.error));
        f.sync.sync();
        QVERIFY(f.read().contains("Host prod\n"));
    }

    void importReorderRenameAndRecoverMarker()
    {
        Fixture f;
        f.save("Host a\n HostName one\n Port 22 # note\nHost b\n HostName two\n");
        f.sync.sync();
        QCOMPARE(f.store.sessions().size(), 2);
        const auto first = f.read().sliced(managedNotice.size() + 1);
        const auto split = first.indexOf("# muxora-session:", 1);
        QVERIFY(split > 0);
        auto a = first.left(split);
        const auto id = QString::fromUtf8(a.split('\n').first().split(' ').last());
        QVERIFY(f.store.sessions().contains(id));
        f.save(first.mid(split) + a.replace("Host a", "Host c").replace("Port 22", "Port 24"));
        QTRY_COMPARE(f.store.sessions().value(id).alias, u"c"_s);
        QCOMPARE(std::get<SshTarget>(f.store.sessions()[id].target).port, 24);
        QCOMPARE(f.store.sessions()[id].name, u"a"_s);
        f.save(first.mid(split) + a.mid(a.indexOf("Host c")));
        f.sync.sync();
        QVERIFY(f.read().contains("# muxora-session: " + id.toUtf8()));
        QCOMPARE(f.store.sessions().size(), 2);
        f.save(first.mid(split));
        f.sync.sync();
        QVERIFY(!f.store.sessions().contains(id));
        QCOMPARE(f.store.deleted().first().session.id, id);
    }

    void aSessionThatIsNotForSshAnyMoreLeavesTheFile()
    {
        Fixture f;
        f.save("# mine\nHost dev\n Port 22\nHost *\n Foo bar\n");
        f.sync.sync();
        const auto before = f.store.sessions().first();
        QVERIFY2(f.store.update(before, before.name, TelnetTarget{u"dev"_s}, &f.error), qPrintable(f.error));
        f.sync.sync();
        QVERIFY(!f.read().contains("Host dev"));
        QVERIFY(f.read().contains("Host *"));
        QVERIFY(f.store.sessions()[before.id].target == SessionTarget(TelnetTarget{u"dev"_s}));
    }

    void conflictAcrossRestart()
    {
        Fixture f;
        f.save("# mine\r\nHost dev\r\n Port=22 # note\r\n User a\r\n IdentityFile x\r\nHost *\r\n Foo bar\r\n");
        f.sync.sync();
        QCOMPARE(f.store.sessions().size(), 1);
        auto s = f.store.sessions().first();
        auto edited = s;
        std::get<SshTarget>(edited.target).port = 23;
        std::get<SshTarget>(edited.target).user = "b";
        QVERIFY(f.store.update(s, edited, &f.error));
        const auto external = f.read().replace("22 #", "24 #").replace("User a", "User c");
        f.save(external);
        f.sync.sync();
        QCOMPARE(f.sync.conflicts().size(), 2);
        QCOMPARE(f.read(), external);
        QCOMPARE(std::get<SshTarget>(f.store.sessions()[s.id].target), std::get<SshTarget>(edited.target));
        AppSessionStore reopened(f.dir.path());
        QVERIFY(!reopened.sessions()[s.id].syncConflict.isEmpty());
        ManagedConfigSync resumed(reopened, f.vault, f.hosts, f.path, f.agent, f.options);
        resumed.sync();
        QCOMPARE(resumed.conflicts(), f.sync.conflicts());
        using Use = ManagedConfigSync::Use;
        QList<Use> choices;
        for (const auto& conflict : resumed.conflicts())
            choices << (conflict.key == "Port" ? Use::App : Use::File);
        resumed.resolve(choices);
        QVERIFY(resumed.conflicts().isEmpty());
        QCOMPARE(f.read(), QByteArray(external).replace("24 #", "23 #"));
        QCOMPARE(std::get<SshTarget>(reopened.sessions()[s.id].target).user, u"c"_s);
        QVERIFY(reopened.sessions()[s.id].syncConflict.isEmpty());
    }

    void deletion_data()
    {
        QTest::addColumn<bool>("appDeletes");
        QTest::addColumn<bool>("keep");
        QTest::newRow("app deletes, keep") << true << true;
        QTest::newRow("app deletes, remove") << true << false;
        QTest::newRow("file deletes, keep") << false << true;
        QTest::newRow("file deletes, remove") << false << false;
    }

    void deletion()
    {
        QFETCH(bool, appDeletes);
        QFETCH(bool, keep);
        Fixture f;
        f.save("Host dev\n Port 22\n");
        f.sync.sync();
        QCOMPARE(f.store.sessions().size(), 1);
        const auto s = f.store.sessions().first();
        if (appDeletes) {
            QVERIFY(f.store.remove(s.id, &f.error));
            f.save(f.read().replace("Port 22", "Port 23"));
        } else {
            auto t = std::get<SshTarget>(s.target);
            t.port = 23;
            QVERIFY(f.store.update(s, s.name, t, &f.error));
            f.save("# removed\n");
        }
        f.sync.sync();
        QCOMPARE(f.sync.conflicts().size(), 1);
        using Use = ManagedConfigSync::Use;
        f.sync.resolve({keep == appDeletes ? Use::File : Use::App});
        QVERIFY(f.sync.conflicts().isEmpty());
        QCOMPARE(f.store.sessions().contains(s.id), keep);
        QCOMPARE(f.read().contains("Port 23"), keep);
        if (keep)
            QCOMPARE(std::get<SshTarget>(f.store.sessions()[s.id].target).port, 23);
    }

    // What other programs find for a key that only Muxora has.
    void keysOfTheVault()
    {
        Fixture f;
        f.save("ServerAliveInterval 5\n");
        const auto keyFor = [&](const QByteArray& passphrase) {
            const SshKey made = SshKey::generate(SshKey::Algorithm::Ed25519, u"me"_s, passphrase);
            const QUuid key = f.vault.add(u"work"_s, made, &f.error);
            const QString name = passphrase.isEmpty() ? u"open"_s : u"locked"_s;
            const QString id = f.store.add(name, SshTarget{.host = "example"}, &f.error);
            auto after = f.store.sessions()[id];
            after.options = {{"IdentityFile", QJsonArray{KeyVault::reference(key)}}};
            return f.store.update(f.store.sessions()[id], after, &f.error) ? std::pair(id, key) : std::pair(QString(), key);
        };
        const auto [open, key] = keyFor({});
        const auto locked = keyFor("secret").first;
        QVERIFY2(!open.isEmpty() && !locked.isEmpty(), qPrintable(f.error));
        const auto options = f.store.sessions()[open].options;
        f.sync.sync();
        QVERIFY(!f.read().contains("Identity"));
        QCOMPARE(f.read().count("# muxora-key: "), 2);

        f.agent.enabled = true;
        f.agent.program = u"C:/muxora-agent.exe"_s;
        f.sync.setAgent(f.agent);
        f.sync.sync();
        const QString exported = f.dir.filePath("keys/" + key.toString(QUuid::WithoutBraces) + ".pub");
        QVERIFY(QFile::exists(exported));
        QVERIFY(f.read().startsWith(managedNotice + "\nServerAliveInterval 5\nMatch originalhost open exec \"C:/muxora-agent.exe --ensure-running\"\n"));
        QVERIFY(f.read().contains("IdentityAgent //./pipe/muxora-test\n"));
        QVERIFY(f.read().contains("IdentitiesOnly yes\n"));
        QVERIFY(f.read().contains(exported.toUtf8()));
        QCOMPARE(f.read().count("# muxora-key: "), 1); // The agent cannot ask for the passphrase.
        QCOMPARE(f.store.sessions()[open].options, options);
        const QByteArray settled = f.read();
        f.sync.sync();
        QCOMPARE(f.read(), settled);

        f.save(QByteArray(settled).replace("Host open\n", "Host open\n    Port 23\n").replace("Host locked\n", "Host locked\n    Port 24\n"));
        f.sync.sync();
        QCOMPARE(std::get<SshTarget>(f.store.sessions()[open].target).port, 23);
        QCOMPARE(std::get<SshTarget>(f.store.sessions()[locked].target).port, 24);
        QCOMPARE(f.store.sessions()[open].options, options);
        QVERIFY(!f.store.sessions()[locked].options.isEmpty());

        f.agent.enabled = false;
        f.sync.setAgent(f.agent);
        f.sync.sync();
        QVERIFY(!f.read().contains("Identity") && !f.read().contains("Match"));
        QVERIFY(!QFile::exists(exported));
        QCOMPARE(f.store.sessions()[open].options, options);
    }

    void leavesOutSessions()
    {
        Fixture f;
        const auto id = f.store.add("dev", SshTarget{.host = "example"}, &f.error);
        f.sync.sync();
        QVERIFY(f.read().contains("Host dev\n"));
        const auto before = f.store.sessions()[id];
        auto after = before;
        after.synced = false;
        QVERIFY2(f.store.update(before, after, &f.error), qPrintable(f.error));
        f.sync.sync();
        QVERIFY(!f.read().contains("Host dev"));
        QVERIFY(f.store.sessions().contains(id));

        const auto left = f.store.sessions()[id];
        f.save(f.read() + "Host dev\n    HostName other\n"); // The user's own, by the same name.
        f.sync.sync();
        QCOMPARE(f.store.sessions()[id], left);
        QCOMPARE(f.store.sessions().size(), 2);
    }

    // ssh tries them in order, also those that it cannot be told of.
    void keysKeepTheirOrder()
    {
        Fixture f;
        const QUuid key = f.vault.add(u"work"_s, SshKey::generate(SshKey::Algorithm::Ed25519, {}, {}), &f.error);
        const QString id = f.store.add(u"dev"_s, SshTarget{.host = "example"}, &f.error);
        const auto before = f.store.sessions()[id];
        auto after = before;
        after.options = {{"IdentityFile", QJsonArray{"one", KeyVault::reference(key), "two"}}};
        QVERIFY2(f.store.update(before, after, &f.error), qPrintable(f.error));
        f.sync.sync();
        f.save(f.read() + "    Port 23\n");
        f.sync.sync();
        QCOMPARE(std::get<SshTarget>(f.store.sessions()[id].target).port, 23);
        QCOMPARE(f.store.sessions()[id].options, after.options);
        f.save(f.read().replace("    IdentityFile two\n", "    IdentityFile two\n    IdentityFile three\n"));
        f.sync.sync();
        QCOMPARE(f.store.sessions()[id].options["IdentityFile"].toArray(), (QJsonArray{"one", KeyVault::reference(key), "two", "three"}));
    }

    // The old configuration goes on working when the new one cannot be written.
    void publicPartsStayAsLongAsTheyAreNamed()
    {
        Fixture f;
        f.agent.enabled = true;
        f.sync.setAgent(f.agent);
        const QUuid key = f.vault.add(u"work"_s, SshKey::generate(SshKey::Algorithm::Ed25519, {}, {}), &f.error);
        const QString id = f.store.add(u"dev"_s, SshTarget{.host = "example"}, &f.error);
        const auto before = f.store.sessions()[id];
        auto after = before;
        after.options = {{"IdentityFile", QJsonArray{KeyVault::reference(key)}}};
        QVERIFY2(f.store.update(before, after, &f.error), qPrintable(f.error));
        f.sync.sync();
        QCOMPARE(exportedKeys(f.path).size(), 1);

        after = f.store.sessions()[id];
        after.options = {};
        QVERIFY2(f.store.update(f.store.sessions()[id], after, &f.error), qPrintable(f.error));
        disconnect(&f.sync, &ManagedConfigSync::failed, nullptr, nullptr);
        QSignalSpy failed(&f.sync, &ManagedConfigSync::failed);
        QFile held(f.path); // Keeps it from being replaced.
        QVERIFY(held.open(QIODevice::ReadOnly));
        f.sync.sync();
        QCOMPARE(failed.size(), 1);
        QCOMPARE(exportedKeys(f.path).size(), 1);
        held.close();
        f.sync.sync();
        QCOMPARE(exportedKeys(f.path).size(), 0);
    }

    // Without it nobody would ask what is to become of the file.
    void theNoticeStays()
    {
        Fixture f;
        QVERIFY(!f.store.add(u"dev"_s, SshTarget{.host = "example"}, &f.error).isEmpty());
        f.sync.sync();
        const QByteArray whole = f.read();
        f.save("# mine\n" + whole);
        f.sync.sync();
        QCOMPARE(f.read(), "# mine\n" + whole);
        f.save("\xef\xbb\xbf" + QByteArray(whole).replace(managedNotice, "# mine"));
        f.sync.sync();
        QCOMPARE(f.read(), "\xef\xbb\xbf" + managedNotice + "\n" + QByteArray(whole).replace(managedNotice, "# mine"));
    }

    void repeatedDirectivesKeepTheirOrder()
    {
        Fixture f;
        f.save("Host dev\n IdentityFile one # first\n IdentityFile two\n");
        f.sync.sync();
        QCOMPARE(f.store.sessions().size(), 1);
        const auto before = f.store.sessions().first();
        auto after = before;
        after.options["IdentityFile"] = QJsonArray{"one", "two", "three"};
        QVERIFY(f.store.update(before, after, &f.error));
        f.sync.sync();
        QVERIFY(f.read().contains(" IdentityFile one # first\n IdentityFile two\n    IdentityFile three\n"));
    }

    void generatedAliasesAvoidExistingNames()
    {
        Fixture f;
        f.save("Host dev\nHost *\n User fallback\n");
        for (int i = 0; i < 2; ++i)
            QVERIFY(!f.store.add("Dev", SshTarget{.host = "box"}, &f.error).isEmpty());
        f.sync.sync();
        const auto bytes = f.read();
        QVERIFY(bytes.contains("Host dev-2\n"));
        QVERIFY(bytes.contains("Host dev-3\n"));
        QVERIFY(bytes.endsWith("Host *\n User fallback\n"));
        QCOMPARE(f.store.sessions().size(), 3);
    }

    // The copy keeps the marker, above or below the original.
    void copyOfABlockIsANewSession()
    {
        Fixture f;
        f.save("Host dev\n    Port 22\n");
        f.sync.sync();
        const auto original = f.store.sessions().first();
        const auto block = f.read();
        f.save(QByteArray(block).replace("dev", "above") + block + QByteArray(block).replace("dev", "below"));
        f.sync.sync();
        QCOMPARE(f.store.sessions().size(), 3);
        QCOMPARE(f.store.sessions()[original.id].alias, u"dev"_s);
        QCOMPARE(f.read().count(original.id.toUtf8()), 1);
    }

    void missingFileIsWrittenAnew()
    {
        Fixture f;
        QVERIFY(!f.store.add("dev", SshTarget{.host = "box"}, &f.error).isEmpty());
        f.sync.sync();
        const auto before = f.read();
        QVERIFY(QFile::remove(f.path));
        f.sync.sync();
        QCOMPARE(f.store.sessions().size(), 1);
        QCOMPARE(f.read(), before);
    }

    void wrongLineIsNamed()
    {
        Fixture f;
        f.save("Host dev\n    Port 22\n");
        f.sync.sync();
        const auto wrong = f.read() + "    Port 23\n";
        f.save(wrong);
        disconnect(&f.sync, &ManagedConfigSync::failed, nullptr, nullptr);
        QSignalSpy failed(&f.sync, &ManagedConfigSync::failed);
        f.sync.sync();
        QCOMPARE(failed.size(), 1);
        QVERIFY(failed.first().first().toString().contains(QString::number(wrong.count('\n'))));
        QCOMPARE(f.read(), wrong);
        QCOMPARE(std::get<SshTarget>(f.store.sessions().first().target).port, 22);
    }

    void choicesExpireWhenFileChanges()
    {
        Fixture f;
        f.save("Host dev\n Port 22\n");
        f.sync.sync();
        QCOMPARE(f.store.sessions().size(), 1);
        const auto before = f.store.sessions().first();
        auto after = before;
        std::get<SshTarget>(after.target).port = 23;
        QVERIFY(f.store.update(before, after, &f.error));
        f.save(f.read().replace("Port 22", "Port 24"));
        f.sync.sync();
        QCOMPARE(f.sync.conflicts().size(), 1);
        const auto latest = f.read().replace("Port 24", "Port 25");
        f.save(latest);
        f.sync.resolve({ManagedConfigSync::Use::App});
        QCOMPARE(f.read(), latest);
        QCOMPARE(f.sync.conflicts().size(), 1);
        QCOMPARE(f.sync.conflicts().first().file.toString(), u"25"_s);
    }

    void credentialsStayLocal()
    {
        Fixture f;
        const auto id = f.store.add("dev", SshTarget{.host = "box", .proxy = "socks5://private@proxy:1080"}, &f.error);
        QVERIFY2(!id.isEmpty(), qPrintable(f.error));
        const auto path = f.dir.filePath("sessions/items/" + id + ".json");
        QFile json(path);
        QVERIFY(json.open(QIODevice::ReadWrite));
        const auto bytes = json.readAll();
        QVERIFY(json.seek(0));
        QVERIFY(json.write("{\"password\":\"secret\",\"credential\":\"vault\"," + bytes.mid(1)) > 0);
        json.close();
        AppSessionStore reopened(f.dir.path());
        ManagedConfigSync sync(reopened, f.vault, f.hosts, f.path, f.agent, f.options);
        sync.sync();
        const auto config = f.read();
        QVERIFY(config.contains("Host dev"));
        QVERIFY(!config.contains("secret"));
        QVERIFY(!config.contains("private"));
        QVERIFY(!config.contains("vault"));
    }

private:
    struct Fixture {
        QTemporaryDir dir;
        QString path = dir.filePath("config");
        WriteOptions options{dir.filePath("backups"), 10, QDateTime::fromMSecsSinceEpoch(1000, QTimeZone::UTC)};
        AppSessionStore store{dir.path()};
        KeyVault vault{dir.path()};
        SshHosts hosts{dir.filePath("others")};
        KeyAgent agent{u"//./pipe/muxora-test"_s};
        ManagedConfigSync sync{store, vault, hosts, path, agent, options};
        QString error;

        Fixture()
        {
            connect(&sync, &ManagedConfigSync::failed, &sync, [](const QString& message) {
                QFAIL(qPrintable(message));
            });
        }

        void save(const QByteArray& bytes)
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(bytes), bytes.size());
        }

        QByteArray read() const
        {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        }
    };
};

QTEST_GUILESS_MAIN(ManagedConfigSyncTest)
#include "managed_config_sync_test.moc"
