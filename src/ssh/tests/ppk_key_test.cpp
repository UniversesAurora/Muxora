#include "ssh/ppk_key.hpp"

#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QTest>
#include <libssh/libssh.h>

using namespace muxora;
using namespace Qt::StringLiterals;

class PpkKeyTest final : public QObject {
    Q_OBJECT

private slots:
    void signs_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QByteArray>("password");
        QTest::newRow("v2-ed25519") << u"PuTTY2.Ed25519.ppk"_s << QByteArray();
        QTest::newRow("v2-rsa") << u"PuTTY2.RSA.Encrypted.12345.ppk"_s << "12345"_ba;
        QTest::newRow("v3-rsa") << u"PuTTY3.RSA.ppk"_s << QByteArray();
        QTest::newRow("v3-argon2id") << u"PuTTY3.ECDSA.Encrypted.Argon2id.12345.ppk"_s << "12345"_ba;
        QTest::newRow("v3-argon2d") << u"PuTTY3.Ed25519.Encrypted.Argon2d.12345.ppk"_s << "12345"_ba;
        QTest::newRow("v3-argon2i") << u"PuTTY3.Ed25519.Encrypted.Argon2i.12345.ppk"_s << "12345"_ba;
    }

    void signs()
    {
        QFETCH(QString, file);
        QFETCH(QByteArray, password);
        QFile input(QDir(QFINDTESTDATA("data/ppk")).filePath(file));
        QVERIFY(input.open(QIODevice::ReadOnly));
        const auto bytes = input.readAll();
        QVERIFY(isPpk(bytes));
        const auto lines = bytes.split('\n');
        const int count = lines.at(3).split(' ').last().toInt();
        QByteArray expected;
        for (int i = 0; i < count; ++i)
            expected.append(lines.at(4 + i).trimmed());

        PpkKey ppk(bytes);
        ssh_key offered = ppk.publicKey();
        ssh_key key = nullptr;
        ssh_key signer = nullptr;
        char* encoded = nullptr;
        char* signature = nullptr;
        const auto cleanup = qScopeGuard([&] {
            ssh_key_free(offered);
            ssh_key_free(key);
            ssh_key_free(signer);
            ssh_string_free_char(encoded);
            ssh_string_free_char(signature);
        });
        QVERIFY(offered);
        QCOMPARE(ssh_pki_export_pubkey_base64(offered, &encoded), SSH_OK);
        QCOMPARE(QByteArray(encoded), expected);
        if (!password.isNull())
            QCOMPARE(ppk.read({}, key), KeyResult::Passphrase);
        QCOMPARE(ppk.read(password, key), KeyResult::Success);
        QCOMPARE(ssh_key_cmp(key, offered, SSH_KEY_CMP_PUBLIC), 0);

        const QByteArray message = "muxora"_ba;
        QCOMPARE(sshsig_sign(message.data(), message.size(), key, nullptr, "test", SSHSIG_DIGEST_SHA2_256, &signature), SSH_OK);
        QCOMPARE(sshsig_verify(message.data(), message.size(), signature, "test", &signer), SSH_OK);
        QCOMPARE(ssh_key_cmp(signer, offered, SSH_KEY_CMP_PUBLIC), 0);
    }

    void rejects_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<KeyResult>("result");
        QFile encrypted(QFINDTESTDATA("data/ppk/PuTTY2.RSA.Encrypted.12345.ppk"));
        QVERIFY(encrypted.open(QIODevice::ReadOnly));
        QTest::newRow("wrong-password") << encrypted.readAll() << KeyResult::Passphrase;
        QFile plain(QFINDTESTDATA("data/ppk/PuTTY3.RSA.ppk"));
        QVERIFY(plain.open(QIODevice::ReadOnly));
        auto bytes = plain.readAll().trimmed();
        QTest::newRow("truncated") << bytes.first(bytes.size() / 2) << KeyResult::Invalid;
        bytes.back() = bytes.back() == '0' ? '1' : '0';
        QTest::newRow("bad-mac") << bytes << KeyResult::Invalid;
    }

    void rejects()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(KeyResult, result);
        ssh_key key = nullptr;
        const auto cleanup = qScopeGuard([&] { ssh_key_free(key); });
        QCOMPARE(PpkKey(bytes).read("wrong"_ba, key), result);
        QVERIFY(!key);
    }
};

QTEST_GUILESS_MAIN(PpkKeyTest)
#include "ppk_key_test.moc"
