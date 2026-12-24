// SPDX-License-Identifier: MIT
#include "keys/key_vault.hpp"

#include <libssh/libssh.h>

#include "private_file.hpp" // After winsock2.h, which libssh has.

#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

using namespace Qt::StringLiterals;
using namespace muxora;
using Algorithm = SshKey::Algorithm;

class KeyVaultTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        vault_ = std::make_unique<KeyVault>(directory_->path());
        error_.clear();
    }

    void keepsKeys_data()
    {
        QTest::addColumn<Algorithm>("algorithm");
        QTest::addColumn<QString>("type");
        QTest::addColumn<QByteArray>("passphrase");
        QTest::newRow("Ed25519") << Algorithm::Ed25519 << u"ssh-ed25519"_s << QByteArray();
        QTest::newRow("ECDSA") << Algorithm::Ecdsa << u"ecdsa-sha2-nistp256"_s << QByteArray();
        QTest::newRow("RSA") << Algorithm::Rsa << u"ssh-rsa"_s << QByteArray();
        QTest::newRow("passphrase") << Algorithm::Ed25519 << u"ssh-ed25519"_s << "secret"_ba;
    }

    void keepsKeys()
    {
        QFETCH(Algorithm, algorithm);
        QFETCH(QString, type);
        QFETCH(QByteArray, passphrase);
        const SshKey made = SshKey::generate(algorithm, u"me@here"_s, passphrase);
        QCOMPARE(made.publicKey.type(), type);
        const QUuid id = vault_->add(u"first"_s, made, &error_);
        QVERIFY2(!id.isNull(), qPrintable(error_));
        QVERIFY2(vault_->rename(id, u"second"_s, &error_), qPrintable(error_));

        const auto listing = KeyVault(directory_->path()).list();
        QCOMPARE(listing.problems, QStringList());
        QCOMPARE(listing.entries.size(), 1);
        QCOMPARE(listing.entries.first().id, id);
        QCOMPARE(listing.entries.first().name, u"second"_s);
        QCOMPARE(listing.entries.first().key, made.publicKey);
        const auto kept = vault_->find(id, &error_);
        QVERIFY2(kept, qPrintable(error_));
        QCOMPARE(kept->publicKey, made.publicKey);
        // Not compared by QCOMPARE, which would print them.
        QVERIFY(kept->privateKey == made.privateKey);
        QVERIFY((fingerprintOf(kept->privateKey, passphrase) == made.publicKey.fingerprint()));
        QCOMPARE(fingerprintOf(kept->privateKey, "wrong").isEmpty(), !passphrase.isEmpty());

        const QByteArray stored = contents(u"keys/"_s + id.toString(QUuid::WithoutBraces));
        QVERIFY(!stored.contains("PRIVATE KEY"));
        QVERIFY(!stored.contains(made.privateKey.toBase64().first(40)));
        QVERIFY(!stored.contains(made.privateKey.split('\n').at(1)));

        QVERIFY(vault_->remove(id, &error_));
        QVERIFY(vault_->list().entries.isEmpty());
        QVERIFY(!vault_->find(id, &error_));
    }

    void readsFiles_data()
    {
        QTest::addColumn<bool>("pem");
        QTest::newRow("OpenSSH") << false;
        QTest::newRow("PEM") << true;
    }

    void readsFiles()
    {
        QFETCH(bool, pem);
        ssh_key key = nullptr;
        char* text = nullptr;
        QCOMPARE(ssh_pki_generate_key(SSH_KEYTYPE_RSA, nullptr, &key), SSH_OK);
        QCOMPARE(ssh_pki_export_privkey_base64_format(key, "right", nullptr, nullptr, &text,
                                                      pem ? SSH_FILE_FORMAT_PEM : SSH_FILE_FORMAT_OPENSSH), SSH_OK);
        const QByteArray original(text);
        ssh_string_free_char(text);
        ssh_key_free(key);
        const QString path = write(u"id"_s, original);

        for (const QByteArray& passphrase : {QByteArray(), "wrong"_ba}) {
            QVERIFY(!SshKey::read(path, passphrase, &error_));
            QVERIFY(!error_.isEmpty());
        }
        auto read = SshKey::read(path, "right", &error_);
        QVERIFY2(read, qPrintable(error_));
        QVERIFY(read->privateKey == original);
        QCOMPARE(read->publicKey.comment, QString());
        write(u"id.pub"_s, read->publicKey.text.toUtf8() + " my own key\n");
        read = SshKey::read(path, "right", &error_);
        QVERIFY(read);
        QCOMPARE(read->publicKey.comment, u"my own key"_s);
        QVERIFY(!SshKey::read(path + u".pub"_s, {}, &error_));
        QVERIFY(!SshKey::read(directory_->filePath(u"missing"_s), {}, &error_));
    }

    // The file beside it may be from an earlier key.
    void believesTheKeyItself()
    {
        QString error;
        const QString path = directory_->filePath(u"key"_s);
        const auto key = SshKey::generate(SshKey::Algorithm::Ed25519, {}, "secret");
        QVERIFY2(key.save(path, &error), qPrintable(error));
        QFile beside(path + u".pub"_s);
        QVERIFY(beside.open(QIODevice::WriteOnly));
        beside.write(SshKey::generate(SshKey::Algorithm::Ed25519, {}, {}).publicKey.text.toLatin1());
        beside.close();
        const auto read = SshKey::readLocked(path, &error);
        QVERIFY2(read, qPrintable(error));
        QCOMPARE(read->publicKey.text, key.publicKey.text);
    }

    void remembersTheLastUse()
    {
        KeyVault vault(directory_->path());
        const SshKey key = SshKey::generate(Algorithm::Ed25519, {}, {});
        const QUuid id = vault.add(u"a"_s, key, &error_), gone = vault.add(u"b"_s, key, &error_);
        const auto time = QDateTime::fromSecsSinceEpoch(1'000'000'000, QTimeZone::UTC);
        QCOMPARE(vault.recordUse(id, {u"git"_s, time}), QString());
        QCOMPARE(vault.recordUse(gone, {u"ssh"_s, time}), QString());
        QCOMPARE(vault.uses().size(), 2);
        QVERIFY(vault.remove(gone, &error_));
        QCOMPARE(vault.recordUse(id, {u"scp"_s, time.addSecs(1)}), QString());
        const auto uses = KeyVault(directory_->path()).uses();
        QCOMPARE(uses.keys(), QList{id});
        QCOMPARE(uses[id].program, u"scp"_s);
        QCOMPARE(uses[id].time, time.addSecs(1));
    }

    void savesFilesForSsh()
    {
        const SshKey key = SshKey::generate(Algorithm::Ed25519, u"me@here"_s, {});
        const QString path = directory_->filePath(u".ssh/id"_s);
        QVERIFY2(key.save(path, &error_), qPrintable(error_));
        QVERIFY(contents(u".ssh/id"_s) == key.privateKey);
        QCOMPARE(contents(u".ssh/id.pub"_s), key.publicKey.text.toUtf8() + " me@here\n");

        QVERIFY(isPrivateFile(path)); // Else ssh refuses it.
    }

    void neverWritesOverFiles_data()
    {
        QTest::addColumn<QString>("existing");
        QTest::addColumn<QString>("other");
        QTest::newRow("private") << u"id"_s << u"id.pub"_s;
        QTest::newRow("public") << u"id.pub"_s << u"id"_s;
    }

    void neverWritesOverFiles()
    {
        QFETCH(QString, existing);
        QFETCH(QString, other);
        write(existing, "keep");
        QVERIFY(!SshKey::generate(Algorithm::Ed25519, {}, {}).save(directory_->filePath(u"id"_s), &error_));
        QVERIFY(!error_.isEmpty());
        QCOMPARE(contents(existing), "keep");
        QVERIFY(!QFile::exists(directory_->filePath(other)));
    }

    void tellsWhichFileIsDamaged()
    {
        const SshKey key = SshKey::generate(Algorithm::Ed25519, {}, {});
        const QUuid good = vault_->add(u"good"_s, key, &error_);
        QStringList damaged;
        for (const char* text : {"{", "{}", ""}) {
            damaged << QUuid::createUuid().toString(QUuid::WithoutBraces);
            write(u"keys/"_s + damaged.last(), text);
        }
        write(u"keys/desktop.ini"_s, "not ours");
        const auto listing = vault_->list();
        QCOMPARE(listing.entries.size(), 1);
        QCOMPARE(listing.entries.first().id, good);
        QCOMPARE(listing.problems.size(), damaged.size());
        for (const QString& id : damaged)
            QCOMPARE(listing.problems.filter(id).size(), 1);

        // One from another computer is listed, but cannot be used.
        const QString path = u"keys/"_s + good.toString(QUuid::WithoutBraces);
        write(path, R"({"name": "good", "publicKey": "ssh-ed25519 AAAA", "privateKey": "AAAA"})");
        QCOMPARE(vault_->list().entries.size(), 1);
        error_.clear();
        QVERIFY(!vault_->find(good, &error_));
        QVERIFY(!error_.isEmpty());
    }

private:
    QString write(const QString& name, const QByteArray& bytes) const
    {
        QFile file(directory_->filePath(name));
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
            qFatal("Cannot write %s", qPrintable(file.fileName()));
        return file.fileName();
    }
    QByteArray contents(const QString& name) const
    {
        QFile file(directory_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    // As libssh has it; empty when it cannot read the key.
    static QString fingerprintOf(const QByteArray& privateKey, const QByteArray& passphrase)
    {
        ssh_key key = nullptr;
        if (ssh_pki_import_privkey_base64(privateKey, passphrase.constData(), nullptr, nullptr, &key) != SSH_OK)
            return {};
        unsigned char* hash = nullptr;
        size_t size = 0;
        ssh_get_publickey_hash(key, SSH_PUBLICKEY_HASH_SHA256, &hash, &size);
        char* text = ssh_get_fingerprint_hash(SSH_PUBLICKEY_HASH_SHA256, hash, size);
        const QString result = QString::fromLatin1(text);
        ssh_string_free_char(text);
        ssh_clean_pubkey_hash(&hash);
        ssh_key_free(key);
        return result;
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<KeyVault> vault_;
    QString error_;
};

QTEST_GUILESS_MAIN(KeyVaultTest)
#include "key_vault_test.moc"
