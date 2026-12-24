// SPDX-License-Identifier: MIT
#include "agent/agent.hpp"
#include "agent/key_approvals.hpp"
#include "common/json_file.hpp"
#include "keys/key_vault.hpp"

#include <QDataStream>
#include <QFile>
#include <QLocalSocket>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#include <openssl/ecdsa.h>
#include <openssl/pem.h>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

const QByteArray list(1, 11);
const QByteArray failure(1, 5);
const QByteArray message("a\0b", 3);

QByteArray blob(const SshKey& key)
{
    return QByteArray::fromBase64(key.publicKey.text.split(u' ').at(1).toLatin1());
}

QByteArray request(const SshKey& key, quint32 flags = 0, const QByteArray& data = message)
{
    QByteArray bytes;
    QDataStream output(&bytes, QIODevice::WriteOnly);
    output << quint8(13) << blob(key) << data << flags;
    return bytes;
}

QByteArray frame(const QByteArray& bytes)
{
    QByteArray result;
    QDataStream output(&result, QIODevice::WriteOnly);
    output << bytes;
    return result;
}

// Of a user who allows everything.
QByteArray agentReply(const KeyVault& vault, QByteArrayView request)
{
    AgentConnection connection(vault);
    const auto result = connection.take(request);
    const auto* wish = std::get_if<AgentConnection::Wish>(&result);
    return wish ? connection.sign(*wish) : std::get<QByteArray>(result);
}

BIGNUM* integer(const QByteArray& bytes)
{
    return BN_bin2bn(reinterpret_cast<const unsigned char*>(bytes.data()), int(bytes.size()), nullptr);
}

} // namespace

class AgentTest : public QObject {
    Q_OBJECT

private slots:
    void signs_data()
    {
        QTest::addColumn<QByteArray>("curve");
        QTest::addColumn<quint32>("flags");
        QTest::addColumn<QByteArray>("algorithm");
        QTest::addColumn<QByteArray>("digest");
        QTest::newRow("Ed25519") << ""_ba << 0u << "ssh-ed25519"_ba << ""_ba;
        QTest::newRow("P256") << "prime256v1"_ba << 0u << "ecdsa-sha2-nistp256"_ba << "SHA256"_ba;
        QTest::newRow("P384") << "secp384r1"_ba << 0u << "ecdsa-sha2-nistp384"_ba << "SHA384"_ba;
        QTest::newRow("P521") << "secp521r1"_ba << 0u << "ecdsa-sha2-nistp521"_ba << "SHA512"_ba;
        QTest::newRow("RSA256") << ""_ba << 2u << "rsa-sha2-256"_ba << "SHA256"_ba;
        QTest::newRow("RSA512") << ""_ba << 4u << "rsa-sha2-512"_ba << "SHA512"_ba;
    }

    void signs()
    {
        QFETCH(QByteArray, curve);
        QFETCH(quint32, flags);
        QFETCH(QByteArray, algorithm);
        QFETCH(QByteArray, digest);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        KeyVault vault(dir.path());
        EVP_PKEY* original = flags ? EVP_PKEY_Q_keygen(nullptr, nullptr, "RSA", size_t(2048))
            : curve.isEmpty() ? EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519")
                              : EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", curve.constData());
        QVERIFY(original);
        const auto release = qScopeGuard([&] { EVP_PKEY_free(original); });
        BIO* pem = BIO_new(BIO_s_mem());
        const auto freePem = qScopeGuard([&] { BIO_free(pem); });
        QCOMPARE(PEM_write_bio_PrivateKey(pem, original, nullptr, nullptr, 0, nullptr, nullptr), 1);
        char* bytes = nullptr;
        const long length = BIO_get_mem_data(pem, &bytes);
        QFile file(dir.filePath(u"key"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes, length), length);
        file.close();
        QString error;
        const auto key = SshKey::read(file.fileName(), {}, &error);
        QVERIFY2(key, qPrintable(error));
        QVERIFY2(!vault.add(u"key"_s, *key, &error).isNull(), qPrintable(error));
        if (flags) {
            QCOMPARE(agentReply(vault, request(*key)), failure);
            QCOMPARE(agentReply(vault, request(*key, 1)), failure);
        }
        const auto reply = agentReply(vault, request(*key, flags));
        QCOMPARE(reply.front(), 14);
        QByteArray name, signature;
        QDataStream input(reply.mid(5));
        input >> name >> signature;
        QCOMPARE(name, algorithm);
        QCOMPARE(reply, QByteArray(1, 14) + frame(frame(name) + frame(signature)));
        if (!curve.isEmpty()) {
            QByteArray r, s;
            QDataStream pair(signature);
            pair >> r >> s;
            QCOMPARE(pair.status(), QDataStream::Ok);
            QVERIFY(pair.atEnd());
            QVERIFY(!r.isEmpty() && !(r.front() & 0x80));
            QVERIFY(!s.isEmpty() && !(s.front() & 0x80));
            auto* value = ECDSA_SIG_new();
            ECDSA_SIG_set0(value, integer(r), integer(s));
            unsigned char* der = nullptr;
            const int size = i2d_ECDSA_SIG(value, &der);
            signature = QByteArray(reinterpret_cast<char*>(der), size);
            OPENSSL_free(der);
            ECDSA_SIG_free(value);
        }
        auto* ctx = EVP_MD_CTX_new();
        const auto freeContext = qScopeGuard([&] { EVP_MD_CTX_free(ctx); });
        QCOMPARE(EVP_DigestVerifyInit(ctx, nullptr, digest.isEmpty() ? nullptr : EVP_get_digestbyname(digest), nullptr, original), 1);
        QCOMPARE(EVP_DigestVerify(ctx, reinterpret_cast<const unsigned char*>(signature.data()), signature.size(),
                                  reinterpret_cast<const unsigned char*>(message.data()), message.size()), 1);
    }

    void availableKeys()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        KeyVault vault(dir.path());
        QString error;
        const auto key = SshKey::generate(SshKey::Algorithm::Ed25519, u"work"_s, {});
        const auto locked = SshKey::generate(SshKey::Algorithm::Ed25519, {}, "secret");
        QVERIFY(!vault.add(u"locked"_s, locked, &error).isNull());
        QCOMPARE(agentReply(vault, request(locked)), failure);
        QCOMPARE(agentReply(vault, request(key)), failure);
        const auto id = vault.add(u"visible"_s, key, &error);
        QVERIFY(!id.isNull());
        QCOMPARE(agentReply(vault, list), QByteArray::fromHex("0c00000001") + frame(blob(key)) + frame("work"));
        QCOMPARE(agentReply(vault, request(key)).front(), 14);
        QVERIFY(vault.remove(id, &error));
        QCOMPARE(agentReply(vault, list), QByteArray::fromHex("0c00000000"));
        QCOMPARE(agentReply(vault, request(key)), failure);
    }

    // For what the user is told.
    void knowsWhatToSign_data()
    {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<AgentConnection::Purpose>("purpose");
        const auto signature = [](const QByteArray& use) { return "SSHSIG" + frame(use) + frame({}) + frame("sha512") + frame("hash"); };
        const QByteArray login = frame("session") + '\x32' + frame("user") + frame("ssh-connection");
        QTest::newRow("login") << login + frame("publickey") + '\1' << AgentConnection::Purpose::Login;
        QTest::newRow("login of OpenSSH") << login + frame("publickey-hostbound-v00@openssh.com") + '\1' << AgentConnection::Purpose::Login;
        QTest::newRow("anything") << message << AgentConnection::Purpose::Other;
        QTest::newRow("git") << signature("git") << AgentConnection::Purpose::Git;
        QTest::newRow("file") << signature("file") << AgentConnection::Purpose::Other;
        QTest::newRow("cut off") << "SSHSIG"_ba << AgentConnection::Purpose::Other;
    }
    void knowsWhatToSign()
    {
        QFETCH(QByteArray, data);
        QFETCH(AgentConnection::Purpose, purpose);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        KeyVault vault(dir.path());
        QString error;
        const auto key = SshKey::generate(SshKey::Algorithm::Ed25519, {}, {});
        const auto id = vault.add(u"key"_s, key, &error);
        AgentConnection connection(vault);
        const auto result = connection.take(request(key, 0, data));
        const auto* wish = std::get_if<AgentConnection::Wish>(&result);
        QVERIFY(wish);
        QCOMPARE(wish->key.id, id);
        QCOMPARE(wish->purpose, purpose);
        QCOMPARE(wish->server, "");
    }

    void knowsWhenAServerAsks()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        KeyVault vault(dir.path());
        QString error;
        const auto key = SshKey::generate(SshKey::Algorithm::Ed25519, {}, {});
        QVERIFY(!vault.add(u"key"_s, key, &error).isNull());
        AgentConnection connection(vault);
        const auto bind = [&](char forwarding, const QByteArray& session) {
            return std::get<QByteArray>(connection.take(QByteArray(1, 27) + frame("session-bind@openssh.com") + frame("host") + frame(session) + frame("signature") + QByteArray(1, forwarding)));
        };
        const auto server = [&] { return std::get<AgentConnection::Wish>(connection.take(request(key))).server; };
        QCOMPARE(bind(0, "here"), QByteArray(1, 6));
        QCOMPARE(server(), "");
        QCOMPARE(bind(1, "server"), QByteArray(1, 6));
        // Now that comes from the server.
        QCOMPARE(bind(0, "next"), QByteArray(1, 6));
        QCOMPARE(bind(1, "allowed"), QByteArray(1, 6));
        QCOMPARE(server(), "server");
    }

    // Who else may use a key once the user has allowed one program to.
    void remembersWhatIsAllowed_data()
    {
        QTest::addColumn<QString>("ask");
        QTest::addColumn<QString>("allowed"); // Of the uses below, by their letters.
        QTest::newRow("program") << u"application"_s << u"a"_s;
        QTest::newRow("key") << u"key"_s << u"ab"_s;
        QTest::newRow("always") << u"always"_s << QString();
        QTest::newRow("never") << u"never"_s << u"abcst"_s;
        QTest::newRow("unknown") << u"?"_s << u"a"_s;
    }
    void remembersWhatIsAllowed()
    {
        QFETCH(QString, ask);
        QFETCH(QString, allowed);
        const QUuid key = QUuid::createUuid();
        const std::pair<QChar, KeyApprovals::Use> uses[] = {
            {u'a', {key, u"terminal"_s, {}}},      {u'b', {key, u"editor"_s, {}}}, {u'c', {QUuid::createUuid(), u"terminal"_s, {}}},
            {u's', {key, u"terminal"_s, "1"}}, {u't', {key, u"terminal"_s, "2"}}};
        const auto now = QDateTime::currentDateTimeUtc();
        const auto letters = [&](const KeyApprovals& approvals) {
            QString result;
            for (const auto& [letter, use] : uses) {
                if (approvals.allows(use, now))
                    result += letter;
            }
            return result;
        };
        KeyApprovals approvals;
        approvals.follow({{u"ssh.agent.approval"_s, ask}});
        QCOMPARE(letters(approvals), ask == "never"_L1 ? allowed : QString());
        approvals.allow(uses[0].second, now);
        QCOMPARE(letters(approvals), allowed);
        if (ask == "never"_L1)
            return;
        // For all programs, only this key and no server.
        QCOMPARE(approvals.offer(uses[0].second).isEmpty(), ask == "key"_L1 || ask == "always"_L1);
        QVERIFY(approvals.offer(uses[3].second).isEmpty());
        if (!approvals.offer(uses[0].second).isEmpty()) {
            KeyApprovals all = approvals;
            all.allow(uses[0].second, now, true);
            QCOMPARE(letters(all), u"ab"_s);
        }
        // A server is allowed by itself, for one connection.
        approvals.allow(uses[3].second, now);
        QCOMPARE(letters(approvals), allowed.isEmpty() ? QString() : allowed + u's');
    }

    void alwaysAsksForWhatItDoesNotKnow_data()
    {
        QTest::addColumn<QString>("application");
        QTest::addColumn<bool>("knowsLock");
        QTest::newRow("program") << QString() << true;
        QTest::newRow("lock") << u"terminal"_s << false;
    }
    void alwaysAsksForWhatItDoesNotKnow()
    {
        QFETCH(QString, application);
        QFETCH(bool, knowsLock);
        KeyApprovals approvals;
        approvals.setKnowsLock(knowsLock);
        const KeyApprovals::Use use{QUuid::createUuid(), application, {}};
        QCOMPARE(approvals.meaning(use), QString());
        approvals.allow(use, QDateTime::currentDateTimeUtc());
        QVERIFY(!approvals.allows(use, QDateTime::currentDateTimeUtc()));
    }

    void forgetsWhatIsAllowed_data()
    {
        QTest::addColumn<QString>("duration");
        QTest::addColumn<int>("hours"); // 0: at no time.
        QTest::addColumn<bool>("whenLocked");
        QTest::newRow("lock") << u"lock"_s << 0 << true;
        QTest::newRow("8 hours") << u"8h"_s << 8 << false;
        QTest::newRow("24 hours") << u"24h"_s << 24 << false;
        QTest::newRow("logout") << u"logout"_s << 0 << false;
    }
    void forgetsWhatIsAllowed()
    {
        QFETCH(QString, duration);
        QFETCH(int, hours);
        QFETCH(bool, whenLocked);
        const KeyApprovals::Use use{QUuid::createUuid(), u"terminal"_s, {}};
        const auto now = QDateTime::currentDateTimeUtc();
        KeyApprovals approvals;
        QJsonObject settings{{u"ssh.agent.approvalDuration"_s, duration}};
        approvals.follow(settings);
        approvals.allow(use, now);
        QVERIFY(approvals.allows(use, now.addSecs(hours * 3600 - 1)));
        QCOMPARE(approvals.allows(use, now.addSecs(hours * 3600)), hours == 0);
        QCOMPARE(approvals.allows(use, now.addYears(1)), hours == 0);
        settings[u"workbench.language"_s] = u"en"_s;
        approvals.follow(settings);
        QVERIFY(approvals.allows(use, now));
        approvals.locked();
        QCOMPARE(approvals.allows(use, now), !whenLocked);
        approvals.allow(use, now);
        settings[u"ssh.agent.approval"_s] = u"key"_s;
        approvals.follow(settings);
        QVERIFY(!approvals.allows(use, now));
    }

    void rejected_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("remove-all") << QByteArray(1, 19);
        QTest::newRow("unknown-extension") << QByteArray::fromHex("1b") + frame("query");
        QTest::newRow("list-with-tail") << QByteArray::fromHex("0b00");
        QTest::newRow("short-length") << QByteArray::fromHex("0d0000");
        QTest::newRow("short-key") << QByteArray::fromHex("0d0000000201");
        QTest::newRow("huge-key") << QByteArray::fromHex("0dffffffff");
        QTest::newRow("short-data") << QByteArray::fromHex("0d0000000000000002ff");
        QTest::newRow("huge-data") << QByteArray::fromHex("0d00000000ffffffff");
        QTest::newRow("short-flags") << QByteArray::fromHex("0d0000000000000000000000");
    }

    void rejected()
    {
        QFETCH(QByteArray, bytes);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QCOMPARE(agentReply(KeyVault(dir.path()), bytes), failure);
    }

    void process_data()
    {
        QTest::addColumn<bool>("detached");
        QTest::newRow("foreground") << false;
        QTest::newRow("ensure-running") << true;
    }

    void process()
    {
        QFETCH(bool, detached);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString name = u"muxora-test-"_s + QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString program = QString::fromUtf8(MUXORA_AGENT_PATH);
        const QStringList args{u"--pipe-name"_s, name, u"--user-directory"_s, dir.path()};
        const auto quit = [&] { return QProcess::execute(program, args + QStringList{u"--quit"_s}); };
        const auto enable = [&](bool on) {
            QString error;
            return JsonFile::write(dir.filePath(u"settings.json"_s), on ? R"({"ssh.agent.enabled": true})" : "{}", &error);
        };
        QProcess server;
        auto cleanup = qScopeGuard([&] { quit(); });
        const auto ensure = [&] { return QProcess::execute(program, args + QStringList{u"--ensure-running"_s}); };
        QCOMPARE(ensure(), 1); // The user has not allowed it.
        QVERIFY(enable(true));
        if (detached) {
            QCOMPARE(ensure(), 0);
        } else {
            server.start(program, args);
            QVERIFY(server.waitForStarted());
            QTRY_VERIFY([&] {
                QLocalSocket probe;
                probe.connectToServer(name);
                return probe.waitForConnected();
            }());
        }
        QLocalSocket socket;
        socket.connectToServer(name);
        QVERIFY(socket.waitForConnected());
        QCOMPARE(ensure(), 0);
        QCOMPARE(QProcess::execute(program, args), 0);
        const auto query = frame(list);
        const auto answer = frame(QByteArray::fromHex("0c00000000"));
        socket.write(query.first(2));
        socket.flush();
        socket.write(query.sliced(2, 2));
        socket.flush();
        socket.write(query.last(1) + frame(QByteArray(1, 19)) + query);
        const auto expected = answer + frame(failure) + answer;
        QTRY_COMPARE(socket.bytesAvailable(), expected.size());
        QCOMPARE(socket.readAll(), expected);
        socket.write(frame(QByteArray(256 * 1024, 19)) + query);
        QTRY_COMPARE(socket.bytesAvailable(), frame(failure).size() + answer.size());
        QCOMPARE(socket.readAll(), frame(failure) + answer);
        socket.write(QByteArray::fromHex("00040001"));
        QTRY_COMPARE(socket.state(), QLocalSocket::UnconnectedState);
        QLocalSocket observer;
        observer.connectToServer(name);
        QVERIFY(observer.waitForConnected());
        if (detached)
            QVERIFY(enable(false));
        else
            QCOMPARE(quit(), 0);
        QTRY_COMPARE(observer.state(), QLocalSocket::UnconnectedState);
        if (!detached) {
            QTRY_COMPARE(server.state(), QProcess::NotRunning);
            QCOMPARE(server.exitCode(), 0);
            QCOMPARE(ensure(), 0); // Even when the last one has not quite ended.
        }
    }
};

QTEST_GUILESS_MAIN(AgentTest)
#include "agent_test.moc"
