// SPDX-License-Identifier: MIT
#include "sessions/app_session_store.hpp"
#include "sessions/session_keys.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTest>
#include <optional>

using namespace Qt::StringLiterals;
using namespace muxora;

class SessionKeysTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        ssh_ = directory_->filePath(u"my ssh"_s);
        store_ = std::make_unique<AppSessionStore>(directory_->filePath(u"user"_s));
        keys_ = std::make_unique<SessionKeys>(directory_->filePath(u"user"_s), ssh_, *store_);
    }
    void cleanup()
    {
        keys_.reset();
        store_.reset();
        directory_.reset();
    }

    // There and back, with the session that uses it.
    void movesAKey()
    {
        const QString path = add(u"work"_s, SessionKeys::Place::Files, "opensesame");
        QCOMPARE(path, ssh_ + u"/work"_s);
        const QString session = use(QDir::toNativeSeparators(path));
        const QByteArray content = read(path);
        const auto key = found(path);
        QVERIFY(key);
        QCOMPARE(key->sessions, QStringList(session));
        QVERIFY(!key->usedElsewhere);

        QString error;
        const QString kept = keys_->move(key->reference, false, &error);
        QVERIFY2(!KeyVault::idIn(kept).isNull(), qPrintable(error));
        QVERIFY(!QFile::exists(path) && !QFile::exists(path + u".pub"_s));
        QCOMPARE(identity(session), kept);
        const auto inVault = found(kept);
        QVERIFY(inVault);
        QCOMPARE(inVault->name, u"work"_s);
        QCOMPARE(inVault->publicKey, key->publicKey);
        QCOMPARE(inVault->sessions, QStringList(session));

        QCOMPARE(keys_->move(inVault->reference, true, &error), path);
        QCOMPARE(read(path), content);
        QVERIFY(found(kept) && found(kept)->sessions.isEmpty());
        QCOMPARE(found(path)->sessions, QStringList(session));
    }

    void leavesFilesThatOthersUse_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("configuration");
        QTest::newRow("named in the configuration") << u"work"_s << QByteArray("Host box\n  IdentityFile \"%1/work\"\n");
        QTest::newRow("by the name of the host") << u"work"_s << QByteArray("Host work\n  IdentityFile \"%1/%h\"\n");
        QTest::newRow("taken by itself") << u"id_ed25519"_s << QByteArray("Host box\n");
    }
    void leavesFilesThatOthersUse()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, configuration);
        const QString path = add(name, SessionKeys::Place::Files);
        QFile file(ssh_ + u"/config"_s);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(configuration.replace("%1", ssh_.toUtf8())) > 0);
        file.close();
        const auto key = found(path);
        QVERIFY(key && key->usedElsewhere);
        QString error;
        QVERIFY2(!keys_->move(key->reference, false, &error).isEmpty(), qPrintable(error));
        QVERIFY(QFile::exists(path) && QFile::exists(path + u".pub"_s));
    }

    void changesAllOrNothing()
    {
        const QString path = add(u"work"_s, SessionKeys::Place::Files);
        const QStringList sessions{use(path), use(path)};
        const QString last = std::ranges::max(sessions); // They are changed by their IDs.
        QFile held(directory_->filePath(u"user/sessions/items/%1.json"_s.arg(last))); // Keeps it from being replaced.
        QVERIFY(held.open(QIODevice::ReadOnly));
        QString error;
        QVERIFY(keys_->move(path, false, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        held.close();
        for (const QString& session : sessions)
            QVERIFY(identity(session).contains(u"/work"_s));
        QCOMPARE(keys_->list().keys.size(), 1);
        QVERIFY(QFile::exists(path));
        QVERIFY2(!keys_->move(path, false, &error).isEmpty(), qPrintable(error));
        QCOMPARE(keys_->list().keys.size(), 1);
    }

    void writesOverNoFile()
    {
        const QString path = add(u"work"_s, SessionKeys::Place::Files);
        const QByteArray content = read(path);
        const auto other = found(add(u"work"_s, SessionKeys::Place::Vault));
        QVERIFY(other);
        QString error;
        QVERIFY(keys_->move(other->reference, false, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QCOMPARE(read(path), content);
        QVERIFY(found(other->reference));
    }

    // As it is found next to the file only.
    void leavesAKeyWithACertificate()
    {
        const QString path = add(u"work"_s, SessionKeys::Place::Files);
        QVERIFY(QFile::copy(path + u".pub"_s, path + u"-cert.pub"_s));
        QString error;
        QVERIFY(keys_->move(found(path)->reference, false, &error).isEmpty());
        QVERIFY(!error.isEmpty() && QFile::exists(path));
    }

    void removesAKey()
    {
        for (const auto place : {SessionKeys::Place::Files, SessionKeys::Place::Vault}) {
            const auto key = found(add(u"old"_s, place));
            QVERIFY(key);
            const QString session = use(key->reference);
            QString error;
            QVERIFY2(keys_->remove(key->reference, &error), qPrintable(error));
            QVERIFY(keys_->list().keys.isEmpty());
            QVERIFY(store_->sessions().value(session).options.isEmpty());
        }
        QVERIFY(QDir(ssh_).entryList(QDir::Files).isEmpty());
    }

private:
    QString add(const QString& name, SessionKeys::Place place, const QByteArray& passphrase = {})
    {
        QString error;
        const QString reference = keys_->add(name, SshKey::generate(SshKey::Algorithm::Ed25519, u"me@here"_s, passphrase), place, &error);
        if (reference.isEmpty())
            qWarning().noquote() << error;
        return reference;
    }
    std::optional<SessionKeys::Key> found(const QString& reference) const
    {
        const auto keys = keys_->list().keys;
        const auto key = std::ranges::find(keys, reference, &SessionKeys::Key::reference);
        return key == keys.end() ? std::nullopt : std::optional(*key);
    }
    // The ID of a session with it.
    QString use(const QString& path)
    {
        QString error;
        const QString id = store_->add(u"box"_s, SshTarget{.host = u"box"_s}, &error);
        const auto before = store_->sessions().value(id);
        auto after = before;
        after.options = {{u"IdentityFile"_s, QJsonArray{u'"' + QString(path).replace(u'\\', u"\\\\"_s) + u'"'}}};
        return store_->update(before, after, &error) ? id : QString();
    }
    QString identity(const QString& session) const
    {
        return store_->sessions().value(session).options[u"IdentityFile"_s].toArray().first().toString();
    }
    static QByteArray read(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> directory_;
    QString ssh_;
    std::unique_ptr<AppSessionStore> store_;
    std::unique_ptr<SessionKeys> keys_;
};

QTEST_GUILESS_MAIN(SessionKeysTest)
#include "session_keys_test.moc"
