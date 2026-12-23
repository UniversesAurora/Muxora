// SPDX-License-Identifier: MIT
#include "ssh/ssh_config.hpp"

#include <QDir>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

// What OpenSSH makes of a configuration, as `ssh -G -F config <host>` tells.
class SshConfigValuesTest : public QObject {
    Q_OBJECT

private slots:
    void init() { QVERIFY(directory_.isValid()); }

    void asksACommand()
    {
        qputenv("MUXORA_TEST", "a b");
        const auto restore = qScopeGuard([] { qunsetenv("MUXORA_TEST"); });
        write(u"config"_s, "KnownHostsCommand cmd.exe /d /c echo %I %n %%n %X ${MUXORA_TEST}\n");
        const auto config = SshConfig::resolve(box());
        // What is put in is not looked at again.
        const auto output = config.outputOf("knownhostscommand", {{u'I', u"%p"_s}}, {});
        QVERIFY(output);
        QCOMPARE(output->trimmed().replace('"', ""), QByteArray("%p box %n %X a b"));
    }

    void takesWhatApplies_data()
    {
        QTest::addColumn<QByteArray>("config");
        QTest::addColumn<QByteArray>("expected"); // Options with their values, a line each.
        QTest::newRow("the first value stays")
            << QByteArray("Host box\n User one\n User two\nHost *\n User three\n Port 7\n")
            << QByteArray("user one\nport 7");
        QTest::newRow("before any host") << QByteArray("User all\nHost box\n User one\n") << QByteArray("user all");
        QTest::newRow("negated pattern")
            << QByteArray("Host b* !box\n User one\nHost !other *\n User two\n") << QByteArray("user two");
        QTest::newRow("only negated patterns match nothing")
            << QByteArray("Host !other\n User one\nHost bo?\n User two\n") << QByteArray("user two");
        QTest::newRow("other host") << QByteArray("Host box2 bo b\n User one\nUser two\n") << QByteArray("user me");
        QTest::newRow("some add up, others do not")
            << QByteArray("IdentityFile /k1\nIdentityFile /k2\nIdentityFile /k1\nSendEnv A\nSendEnv B\nSetEnv C=1\nSetEnv D=2\n")
            << QByteArray("identityfile /k1\nidentityfile /k2\nsendenv A\nsendenv B\nsetenv C=1");
        QTest::newRow("name of the host")
            << QByteArray("HostName %h.example.com\nMatch host *.example.com\n User one\nMatch originalhost box\n Port 7\n")
            << QByteArray("hostname box.example.com\nuser one\nport 7");
        QTest::newRow("match against patterns")
            << QByteArray("Match host \"!box,*\"\n User one\nMatch host other,b*\n User two\n") << QByteArray("user two");
        QTest::newRow("match all criteria")
            << QByteArray("User one\nMatch host box user two\n Port 7\nMatch host box user one\n Port 8\n")
            << QByteArray("user one\nport 8");
        QTest::newRow("match the opposite")
            << QByteArray("Match !host box\n Port 7\nMatch !host other\n Port 8\n") << QByteArray("port 8");
        QTest::newRow("match exec")
            << QByteArray("Match exec \"exit 1\"\n Port 7\nMatch exec \"exit 0\"\n Port 8\n") << QByteArray("port 8");
        QTest::newRow("match all") << QByteArray("Host other\n Port 7\nMatch all\n Port 8\n") << QByteArray("port 8");
        QTest::newRow("match tagged") << QByteArray("Tag home\nMatch tagged work\n Port 7\nMatch tagged h*\n Port 8\n")
                                      << QByteArray("port 8");
        QTest::newRow("local loopback in a list")
            << QByteArray("Match !localnetwork 127.0.0.0/8\n Port 7\nMatch localnetwork 192.0.2.0/24,127.0.0.0/8\n Port 8\n")
            << QByteArray("port 8");
        QTest::newRow("canonical alone does not request a second pass")
            << QByteArray("CanonicalizeHostname none\nMatch canonical\n Port 7\nMatch all\n Port 8\n")
            << QByteArray("port 8");
        QTest::newRow("canonical and final see the same new name")
            << QByteArray("CanonicalizeHostname yes\nCanonicalDomains missing example\n"
                          "Host box.example\n User one\n HostName other\n"
                          "Match canonical host box.example originalhost box\n Port 7\nMatch final\n Compression yes\n")
            << QByteArray("hostname box.example\nuser one\nport 7\ncompression yes");
        QTest::newRow("permitted alias")
            << QByteArray("CanonicalizeHostname yes\nCanonicalDomains example\n"
                          "CanonicalizePermittedCNAMEs *.example:*.internal\nMatch canonical host real.internal\n Port 7\n")
            << QByteArray("hostname real.internal\nport 7");
        QTest::newRow("excluded alias")
            << QByteArray("CanonicalizeHostname yes\nCanonicalDomains example\n"
                          "CanonicalizePermittedCNAMEs *:!REAL.internal,*\n")
            << QByteArray("hostname box.example");
        QTest::newRow("absolute name")
            << QByteArray("HostName box.example.\nCanonicalizeHostname yes\nCanonicalizeMaxDots 0\n")
            << QByteArray("hostname box.example");
        QTest::newRow("too many dots")
            << QByteArray("HostName box.example\nCanonicalizeHostname yes\nCanonicalizeMaxDots 0\nCanonicalizeFallbackLocal no\n")
            << QByteArray("hostname box.example");
        QTest::newRow("proxy still reads twice")
            << QByteArray("ProxyJump gateway\nCanonicalizeHostname yes\nCanonicalDomains example\nMatch canonical\n Port 7\n")
            << QByteArray("hostname box\nport 7");
        QTest::newRow("always with proxy")
            << QByteArray("ProxyCommand tunnel\nCanonicalizeHostname always\nCanonicalDomains example\n")
            << QByteArray("hostname box.example");
        QTest::newRow("no local fallback")
            << QByteArray("CanonicalizeHostname yes\nCanonicalDomains missing\nCanonicalizeFallbackLocal no\n")
            << QByteArray("hostname ");
        QTest::newRow("fallback uses permitted alias")
            << QByteArray("CanonicalizeHostname yes\nCanonicalDomains none\nCanonicalizePermittedCNAMEs box:*.internal\n")
            << QByteArray("hostname real.internal");
        QTest::newRow("match final")
            << QByteArray("HostName box.example.com\nMatch final host *.example.com\n Port 7\nHost *.example.com\n User one\n")
            << QByteArray("port 7\nuser one");
        QTest::newRow("include")
            << QByteArray("Include parts/*\nHost *\n User last\n Port 9\n") << QByteArray("user part\nport 7");
        QTest::newRow("include for others")
            << QByteArray("Host other\n Include parts/*\nHost *\n User last\n") << QByteArray("user last");
        // The block that includes goes on after it.
        QTest::newRow("include within a block")
            << QByteArray("Host box\n Include parts/b\n Compression yes\n") << QByteArray("port 7\ncompression yes");
        QTest::newRow("commands are taken as they are")
            << QByteArray("RemoteCommand echo \"a  b\" # c\n") << QByteArray("remotecommand echo \"a  b\" # c");
        QTest::newRow("spelling") << QByteArray("pOrT=7\r\n\tUser = \"one\" # who\r\n") << QByteArray("port 7\nuser one");
    }
    void takesWhatApplies()
    {
        QFETCH(QByteArray, config);
        QFETCH(QByteArray, expected);
        write(u"config"_s, config);
        write(u"parts/a"_s, "Host box\n User part\n");
        write(u"parts/b"_s, "Port 7\nHost other\n User other\n");
        const SshConfig values = SshConfig::resolve(box(), {}, [](const QString& name) {
            return name == "box.example."_L1 || name == "box"_L1 ? u"real.internal"_s : QString();
        });
        QMap<QByteArray, QStringList> wanted;
        for (const QByteArray& line : expected.split('\n'))
            wanted[line.left(line.indexOf(' '))] << QString::fromUtf8(line.mid(line.indexOf(' ') + 1));
        for (const auto& [option, lines] : wanted.asKeyValueRange()) {
            QStringList actual;
            for (const QStringList& words : values.lines(option))
                actual << words.join(u' ');
            if (option == "hostname")
                actual = {values.host()};
            else if (option == "user" && lines == QStringList(u"me"_s)) // The user of this computer.
                QVERIFY(actual.isEmpty());
            if (lines != QStringList(u"me"_s))
                QCOMPARE(actual, lines);
        }
    }

    void prefersWhatTheUserAsksFor()
    {
        write(u"config"_s, "User one\nPort 7\nMatch user two\n Compression yes\n");
        SshTarget target = box();
        target.user = u"two"_s;
        target.port = 8;
        const SshConfig config = SshConfig::resolve(target);
        QCOMPARE(config.user(), u"two"_s);
        QCOMPARE(config.port(), 8);
        QVERIFY(config.enabled("compression", false));
    }

    void goesDirectlyOrThroughOthers()
    {
        write(u"config"_s, "Host box\n ProxyCommand none\nHost *\n ProxyJump near\n");
        QCOMPARE(SshConfig::resolve(box()).value("proxyjump"), u"none"_s);
        SshTarget other = box();
        other.host = u"other"_s;
        QCOMPARE(SshConfig::resolve(other).value("proxyjump"), u"near"_s);
    }

    void expandsNames()
    {
        write(u"config"_s, "HostName %h.example.com\nUser one\nPort 7\n");
        const SshConfig config = SshConfig::resolve(box());
        QCOMPARE(config.expand(u"%r@%h:%p %n 100%% %"_s), u"one@box.example.com:7 box 100% %"_s);
        QCOMPARE(config.expandPath(u"~/keys/%n"_s), QDir::homePath() + u"/keys/box"_s);
        qputenv("MUXORA_TEST_KEYS", "/keys");
        QCOMPARE(config.expandPath(u"${MUXORA_TEST_KEYS}/box"_s), u"/keys/box"_s);
        qunsetenv("MUXORA_TEST_KEYS");
    }

    void tellsWhatToSetThere()
    {
        qputenv("MUXORA_TEST_ONE", "1 2");
        qputenv("MUXORA_TEST_TWO", "2");
        const auto unset = qScopeGuard([] {
            qunsetenv("MUXORA_TEST_ONE");
            qunsetenv("MUXORA_TEST_TWO");
        });
        write(u"config"_s, "SendEnv MUXORA_TEST_O* MUXORA_TEST_TWO\nSendEnv -*TWO\nSetEnv A=1 \"B=x y\" none\nSetEnv C=3\n");
        QCOMPARE(SshConfig::resolve(box()).environment(), QStringList({u"MUXORA_TEST_ONE=1 2"_s, u"A=1"_s, u"B=x y"_s}));
    }

    void readsTimes()
    {
        write(u"config"_s, "ServerAliveInterval 1m30s\nConnectTimeout 5\n");
        const SshConfig config = SshConfig::resolve(box());
        QCOMPARE(config.seconds("serveraliveinterval", 0), 90);
        QCOMPARE(config.seconds("connecttimeout", 0), 5);
        QCOMPARE(config.seconds("other", 3), 3);
    }

    void survivesFilesThatIncludeEachOther()
    {
        write(u"config"_s, "Include config\nInclude parts/loop\nPort 7\n");
        write(u"parts/loop"_s, "Include config\nUser one\n");
        const SshConfig config = SshConfig::resolve(box());
        QCOMPARE(config.port(), 7);
        QCOMPARE(config.user(), u"one"_s);
    }

private:
    SshTarget box() const
    {
        SshTarget target;
        target.host = u"box"_s;
        target.directory = directory_.path();
        return target;
    }
    void write(const QString& name, const QByteArray& text)
    {
        const QString path = directory_.filePath(name);
        QVERIFY(QDir().mkpath(QFileInfo(path).path()));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
    }

    QTemporaryDir directory_;
};

QTEST_GUILESS_MAIN(SshConfigValuesTest)
#include "ssh_config_values_test.moc"
