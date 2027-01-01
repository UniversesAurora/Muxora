#include "sessions/recent_servers.hpp"
#include "sessions/session_catalog.hpp"
#include "sessions/session_options.hpp"
#include "sessions/session_tree.hpp"
#include "ssh/ssh_config.hpp"

#include <QDir>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using Node = session_tree::Node;
using Path = session_tree::Path;

class SessionCatalogTest final : public QObject {
    Q_OBJECT

private slots:
    void remembersWhatWasUsedLast()
    {
        const QTemporaryDir directory;
        const QString file = directory.filePath(u"state/runtime.json"_s);
        RecentServers recent(file);
        for (int i = 0; i < 60; ++i)
            recent.add(u"host%1"_s.arg(i));
        recent.add(u"host30"_s);
        const QStringList known = RecentServers(file).references();
        QCOMPARE(known, recent.references());
        QCOMPARE(known.first(3), (QStringList{u"host30"_s, u"host59"_s, u"host58"_s}));
        QCOMPARE(known.count(u"host30"_s), 1);
        QVERIFY(!known.contains(u"host0"_s));
        recent.clear();
        QVERIFY(RecentServers(file).references().isEmpty());
    }

    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        QVERIFY(configure("Host box\n  HostName box.example\n"));
        catalog_ = std::make_unique<SessionCatalog>(directory_->filePath(u"user"_s), directory_->path());
    }

    void findsSessionsHostsAndAddresses()
    {
        const AppSessionStore::Session session{.id = u"one"_s,
                                               .name = u"Mine"_s,
                                               .target = SshTarget{.host = u"mine.example"_s, .port = 2200},
                                               .options = {{u"IdentityFile"_s, QJsonArray{u"~/.ssh/mine"_s}}},
                                               .settings = {{u"terminal.fontSize"_s, 20}}};
        QVERIFY2(catalog_->sessions().insert({session}, &error_), qPrintable(error_));
        const QString reference = catalog_->referenceTo(u"Mine"_s);
        QCOMPARE(SessionCatalog::sessionId(reference), u"one"_s);
        const auto mine = catalog_->find(reference);
        QVERIFY(mine);
        QCOMPARE(mine->name, u"Mine"_s);
        QCOMPARE(mine->settings, session.settings);
        const SshConfig config = SshConfig::resolve(std::get<SshTarget>(mine->target));
        QCOMPARE(config.host(), u"mine.example"_s);
        QCOMPARE(config.port(), 2200);
        QCOMPARE(config.value("identityfile"), u"~/.ssh/mine"_s);

        QCOMPARE(std::get<SshTarget>(catalog_->find(catalog_->referenceTo(u"box"_s))->target).host, u"box"_s);
        const auto typed = catalog_->find(catalog_->referenceTo(u"me@other:22"_s));
        QCOMPARE(std::get<SshTarget>(typed->target).user, u"me"_s);
        for (const QString& device : {u"telnet://switch.example:2323"_s, u"raw://device.example:4001"_s, u"serial://COM3:9600"_s})
            QCOMPARE(session_target::text(catalog_->find(catalog_->referenceTo(device))->target), device);
        QVERIFY(catalog_->referenceTo(u"no address"_s).isEmpty());
    }

    // Its name could mean another server then, also after a restart.
    void knowsWhatIsGone()
    {
        QVERIFY(catalog_->sessions().insert({{.id = u"one"_s, .name = u"Mine"_s, .target = SshTarget{.host = u"mine"_s}}}, &error_));
        const QString mine = SessionCatalog::reference(u"one"_s);
        const QString box = catalog_->referenceTo(u"me@box"_s);
        QCOMPARE(catalog_->find(box)->name, u"me@box"_s);
        QVERIFY(SessionCatalog::isSshReference(box));
        QVERIFY(catalog_->find(mine));
        QVERIFY(catalog_->sessions().remove(u"one"_s, &error_));
        QVERIFY(!catalog_->find(mine));
        QVERIFY(configure("Host other\n"));
        QTRY_VERIFY(!catalog_->find(box));
        catalog_ = std::make_unique<SessionCatalog>(directory_->filePath(u"user"_s), directory_->path());
        QVERIFY(!catalog_->find(box));
        QVERIFY(!catalog_->find(mine));
        QCOMPARE(catalog_->referenceTo(u"me@box"_s), u"me@box"_s); // By now an address.
    }

    // With the hosts and the known keys that the administrator has set up.
    void usesWhatTheSystemHasToo()
    {
        const SessionCatalog usual(directory_->filePath(u"user"_s), {});
        QVERIFY(std::get<SshTarget>(usual.find(u"box.example"_s)->target).directory.isEmpty());
        QCOMPARE(std::get<SshTarget>(catalog_->find(u"box.example"_s)->target).directory, directory_->path());
    }

    // Those of the session come first, as with `ssh -o`.
    void optionsComeBeforeTheConfiguration()
    {
        QVERIFY(configure("Host box\n  Compression no\n  ServerAliveInterval 5\n  IdentityFile theirs\n"));
        SshTarget target{.host = u"box"_s, .options = {u"Compression yes"_s, u"IdentityFile \"my key\""_s}, .directory = directory_->path()};
        const SshConfig config = SshConfig::resolve(target);
        QCOMPARE(config.value("compression"), u"yes"_s);
        QCOMPARE(config.value("serveraliveinterval"), u"5"_s);
        QCOMPARE(config.lines("identityfile"), (QList<QStringList>{{u"my key"_s}, {u"theirs"_s}}));
    }

    void readsOptions_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QStringList>("lines"); // Empty: refused.
        QTest::newRow("nothing") << u"\n# A comment\n"_s << QStringList(u""_s);
        QTest::newRow("any case") << u"compression yes"_s << QStringList(u"Compression yes"_s);
        QTest::newRow("equals sign") << u"ForwardAgent=yes"_s << QStringList(u"ForwardAgent yes"_s);
        QTest::newRow("several") << u"SetEnv A=1\nSetEnv \"B=1 2\""_s << QStringList{u"SetEnv A=1"_s, u"SetEnv \"B=1 2\""_s};
        QTest::newRow("a command") << u"ProxyCommand nc \"%h\" %p # x"_s << QStringList(u"ProxyCommand nc \"%h\" %p # x"_s);
        QTest::newRow("without a value") << u"Compression"_s << QStringList();
        QTest::newRow("has a field") << u"HostName other"_s << QStringList();
        QTest::newRow("a block") << u"Host other"_s << QStringList();
        QTest::newRow("unknown") << u"Compresion yes"_s << QStringList();
        QTest::newRow("time") << u"ConnectTimeout 1m30\nServerAliveInterval none"_s << QStringList{u"ConnectTimeout 1m30"_s, u"ServerAliveInterval none"_s};
        QTest::newRow("no time") << u"ConnectTimeout soon"_s << QStringList();
        QTest::newRow("no number") << u"ServerAliveCountMax 1m"_s << QStringList();
        QTest::newRow("a word that ssh does not know") << u"IdentitiesOnly on"_s << QStringList();
        QTest::newRow("a word of another option") << u"ForwardX11Trusted ask"_s << QStringList();
        QTest::newRow("too many words") << u"ForwardX11Trusted yes no"_s << QStringList();
        QTest::newRow("x11 has its own checkbox") << u"ForwardX11 yes"_s << QStringList();
        QTest::newRow("a path or a word") << u"ForwardAgent \"my agent\""_s << QStringList(u"ForwardAgent \"my agent\""_s);
        QTest::newRow("ports") << u"LocalForward 80 box:80\nDynamicForward 1080"_s << QStringList{u"DynamicForward 1080"_s, u"LocalForward 80 box:80"_s};
        QTest::newRow("no port") << u"LocalForward web box:80"_s << QStringList();
        QTest::newRow("only a port") << u"LocalForward 80"_s << QStringList();
        QTest::newRow("a socket") << u"LocalForward 80 /run/docker.sock"_s << QStringList(u"LocalForward 80 /run/docker.sock"_s);
        QTest::newRow("no variable") << u"SetEnv A"_s << QStringList();
        QTest::newRow("send env patterns") << u"SendEnv LANG LC_* -LC_ALL"_s << QStringList(u"SendEnv LANG LC_* -LC_ALL"_s);
        QTest::newRow("send env with value") << u"SendEnv A=1"_s << QStringList();
        QTest::newRow("x11 timeout") << u"ForwardX11Timeout 20m"_s << QStringList(u"ForwardX11Timeout 20m"_s);
        QTest::newRow("x11 timeout none") << u"ForwardX11Timeout none"_s << QStringList(u"ForwardX11Timeout none"_s);
        QTest::newRow("x11 timeout invalid") << u"ForwardX11Timeout soon"_s << QStringList();
    }
    void readsOptions()
    {
        QFETCH(QString, text);
        QFETCH(QStringList, lines);
        const auto options = session_options::read(text, &error_);
        QCOMPARE(options.has_value(), !lines.isEmpty());
        if (options)
            QCOMPARE(session_options::lines(*options).join(u'\n'), lines.join(u'\n'));
        else
            QVERIFY(!error_.isEmpty());
    }

    void parsesBooleanFlags()
    {
        QCOMPARE(session_options::parseFlag(u"yes"_s), std::optional(true));
        QCOMPARE(session_options::parseFlag(u"\"YES\""_s), std::optional(true));
        QCOMPARE(session_options::parseFlag(u"'True'"_s), std::optional(true));
        QCOMPARE(session_options::parseFlag(u"no"_s), std::optional(false));
        QCOMPARE(session_options::parseFlag(u"\"false\""_s), std::optional(false));
        QCOMPARE(session_options::parseFlag(u""_s), std::nullopt);
        QCOMPARE(session_options::parseFlag(u"ask"_s), std::nullopt);
        QCOMPARE(session_options::parseFlag(u"\"yes"_s), std::nullopt);
        QCOMPARE(session_options::parseFlag(u"yes no"_s), std::nullopt);
    }

    // It stays what it is when the configuration changes.
    void copiesWhatTheConfigurationSays()
    {
        QVERIFY(configure("Host box\n  HostName box.example\n  Port 2200\n  ProxyJump a,b:22\n  IdentityFile \"my key\"\n"
                          "  LocalForward 1 a:2\n  LocalForward 3 b:4\n  SendEnv LANG LC_*\n  ForwardX11Timeout 20m\n  RemoteCommand echo \"a  b\"\nHost *\n  User me\n"));
        const auto before = SshConfig::resolve({.host = u"box"_s, .directory = directory_->path()});
        const auto copy = session_options::copyOf(before);
        QVERIFY(configure(""));
        SshTarget target = std::get<SshTarget>(copy.target);
        target.options = session_options::lines(copy.options);
        target.directory = directory_->path();
        QCOMPARE(target.jumps, (QStringList{u"a"_s, u"b:22"_s}));
        const auto after = SshConfig::resolve(target);
        QCOMPARE(after.host(), u"box.example"_s);
        QCOMPARE(after.user(), u"me"_s);
        QCOMPARE(after.port(), 2200);
        for (const char* option : {"identityfile", "localforward", "sendenv", "forwardx11timeout", "remotecommand"})
            QCOMPARE(after.lines(option), before.lines(option));
    }

    void changesFolders()
    {
        const Node a{.id = u"a"_s}, b{.id = u"b"_s};
        const auto folder = [](const QString& name, const QList<Node>& children) { return Node{.name = name, .children = children}; };
        QList<Node> tree{a, folder(u"one"_s, {folder(u"two"_s, {b})})};
        QCOMPARE(session_tree::folders(tree), (QList<Path>{{}, {1}, {1, 0}}));
        QCOMPARE(session_tree::names(tree, {1, 0}), (QStringList{u"one"_s, u"two"_s}));
        QCOMPARE(session_tree::find(tree, u"b"_s), (Path{1, 0, 0}));

        const auto before = tree;
        QCOMPARE(session_tree::move(tree, {1}, {1, 0}), Path{}); // Into itself.
        QCOMPARE(tree, before);
        QCOMPARE(session_tree::move(tree, {0}, {1, 0}), (Path{0, 0, 1}));
        QCOMPARE(tree, (QList<Node>{folder(u"one"_s, {folder(u"two"_s, {b, a})})}));
        QCOMPARE(session_tree::move(tree, {0, 0}, {}), (Path{1}));
        QCOMPARE(tree, (QList<Node>{folder(u"one"_s, {}), folder(u"two"_s, {b, a})}));
        session_tree::rename(tree, {0}, u"three"_s);
        session_tree::append(tree, {0}, folder(u"new"_s, {}));
        QCOMPARE(tree, (QList<Node>{folder(u"three"_s, {folder(u"new"_s, {})}), folder(u"two"_s, {b, a})}));
        session_tree::dissolve(tree, {1});
        QCOMPARE(tree, (QList<Node>{folder(u"three"_s, {folder(u"new"_s, {})}), b, a}));
    }

    // Prevents special SSH config aliases (containing ':', '@', or leading '-')
    // from writing overrides onto another host or silently parsing as another host.
    void specialHostAliasesKeepOwnOverridesAndDoNotCollide()
    {
        QVERIFY(configure("Host -weird\nHost box\nHost box:2222\nHost ops@box\n"));
        QTRY_COMPARE(catalog_->hosts().names(), (QStringList{u"-weird"_s, u"box"_s, u"box:2222"_s, u"ops@box"_s}));

        const QString colonRef = SessionCatalog::hostReference(u"box:2222"_s);
        const QString atRef = SessionCatalog::hostReference(u"ops@box"_s);
        const QString dashRef = SessionCatalog::hostReference(u"-weird"_s);

        QVERIFY2(catalog_->setFavorite(colonRef, true, &error_), qPrintable(error_));
        QVERIFY2(catalog_->setColor(colonRef, u"red"_s, &error_), qPrintable(error_));
        QVERIFY2(catalog_->setIcon(colonRef, u"rocket"_s, &error_), qPrintable(error_));
        QVERIFY2(catalog_->setSetting(colonRef, u"terminal.fontSize"_s, 17.0, &error_), qPrintable(error_));
        QVERIFY2(catalog_->setFavorite(atRef, true, &error_), qPrintable(error_));
        QVERIFY2(catalog_->setColor(dashRef, u"blue"_s, &error_), qPrintable(error_));

        QVERIFY(catalog_->hostFavorite(u"box:2222"_s));
        QCOMPARE(catalog_->hostColor(u"box:2222"_s), u"red"_s);
        QCOMPARE(catalog_->hostIcon(u"box:2222"_s), u"rocket"_s);
        QCOMPARE(catalog_->hostSettings(u"box:2222"_s).value(u"terminal.fontSize"_s).toDouble(), 17.0);
        QVERIFY(catalog_->hostFavorite(u"ops@box"_s));
        QCOMPARE(catalog_->hostColor(u"-weird"_s), u"blue"_s);

        // Plain "box" must remain untouched.
        QVERIFY(!catalog_->hostFavorite(u"box"_s));
        QCOMPARE(catalog_->hostColor(u"box"_s), QString());
        QCOMPARE(catalog_->hostIcon(u"box"_s), QString());
        QVERIFY(catalog_->hostSettings(u"box"_s).isEmpty());

        // Unconnectable / non-target exact aliases must not silently parse as host "box".
        QVERIFY(!catalog_->find(colonRef).has_value());
        QVERIFY(!catalog_->find(dashRef).has_value());
        QVERIFY(catalog_->find(SessionCatalog::hostReference(u"box"_s)).has_value());
    }

    // Prevents effectiveColor() from dropping folder inheritance or failing to prefer a session's own color.
    void effectiveColorPrefersOwnAndFallsBackToAncestorFolder()
    {
        QVERIFY2(catalog_->sessions().insert({{.id = u"inherited"_s, .name = u"Inh"_s, .target = SshTarget{.host = u"a.example"_s}},
                                              {.id = u"own"_s, .name = u"Own"_s, .target = SshTarget{.host = u"b.example"_s}, .color = u"blue"_s}},
                                             &error_),
                 qPrintable(error_));
        QVERIFY2(catalog_->sessions().setTree({{.name = u"Prod"_s, .color = u"red"_s, .children = {{.id = u"inherited"_s}, {.id = u"own"_s}}}},
                                              &error_),
                 qPrintable(error_));
        QCOMPARE(catalog_->effectiveColor(SessionCatalog::reference(u"inherited"_s)), u"red"_s);
        QCOMPARE(catalog_->effectiveColor(SessionCatalog::reference(u"own"_s)), u"blue"_s);
    }

    void keepsIconsOfSessionsAndHosts()
    {
        QVERIFY2(catalog_->sessions().insert({{.id = u"one"_s, .name = u"Mine"_s, .target = SshTarget{.host = u"mine.example"_s}}}, &error_), qPrintable(error_));
        for (const QString& reference : {SessionCatalog::reference(u"one"_s), SessionCatalog::hostReference(u"box"_s)}) {
            QSignalSpy changed(catalog_.get(), &SessionCatalog::changed);
            QVERIFY2(catalog_->setIcon(reference, u"os/debian"_s, &error_), qPrintable(error_));
            QCOMPARE(catalog_->find(reference)->icon, u"os/debian"_s);
            QVERIFY(!changed.isEmpty());
        }
    }

private:
    bool configure(const QByteArray& text)
    {
        QFile file(directory_->filePath(u"config"_s));
        return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<SessionCatalog> catalog_;
    QString error_;
};

QTEST_GUILESS_MAIN(SessionCatalogTest)
#include "session_catalog_test.moc"
