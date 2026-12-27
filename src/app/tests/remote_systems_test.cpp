// SPDX-License-Identifier: MIT
#include "remote_systems.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

class RemoteSystemsTest final : public QObject {
    Q_OBJECT

private slots:
    void persistsAndReloadsDetectedSystems()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"remote-systems.json"_s);

        RemoteSystems cache(path);
        QVERIFY(cache.of(u"host::box"_s).isEmpty());
        QVERIFY(cache.set(u"host::box"_s, u"ubuntu"_s));
        QVERIFY(!cache.set(u"host::box"_s, u"ubuntu"_s)); // Unchanged.
        QVERIFY(cache.set(u"session:abc"_s, u"rocky"_s));
        QCOMPARE(cache.of(u"host::box"_s), u"ubuntu"_s);
        QCOMPARE(cache.of(u"session:abc"_s), u"rocky"_s);

        // Reloading from disk restores cached entries.
        const RemoteSystems reloaded(path);
        QCOMPARE(reloaded.of(u"host::box"_s), u"ubuntu"_s);
        QCOMPARE(reloaded.of(u"session:abc"_s), u"rocky"_s);
    }

    void changesAndForgetsReferences()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"remote-systems.json"_s);

        RemoteSystems systems(path);
        QVERIFY(systems.set(u"gone"_s, u"ubuntu"_s));
        QVERIFY(systems.set(u"old"_s, u"rocky"_s));
        QVERIFY(systems.set(u"other"_s, u"freebsd"_s));
        QStringList changed = systems.change([](const QString& reference) {
            return reference == u"gone"_s ? QString() : reference == u"old"_s ? u"new"_s : reference;
        });
        changed.sort();
        QCOMPARE(changed, (QStringList{u"gone"_s, u"new"_s, u"old"_s}));

        const RemoteSystems again(path);
        QCOMPARE(again.of(u"gone"_s), QString());
        QCOMPARE(again.of(u"old"_s), QString());
        QCOMPARE(again.of(u"new"_s), u"rocky"_s);
        QCOMPARE(again.of(u"other"_s), u"freebsd"_s);
    }

    void startsEmptyWithADamagedFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(u"remote-systems.json"_s);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{not valid json");
        file.close();
        RemoteSystems systems(path);
        QVERIFY(systems.set(u"box"_s, u"ubuntu"_s));
        QCOMPARE(RemoteSystems(path).of(u"box"_s), u"ubuntu"_s);
    }
};

QTEST_GUILESS_MAIN(RemoteSystemsTest)
#include "remote_systems_test.moc"
