// SPDX-License-Identifier: MIT
#include "sessions/host_settings.hpp"
#include "sessions/ssh_hosts.hpp"

#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

class HostSettingsTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        write(u"config"_s, "Host a b\n");
        write(settings_, "{\n  // Mine\n  'a': {'settings': {'x': 1}},\n  'b': {'settings': {'x': 2}}\n}\n");
    }

    void followsItsFile()
    {
        const SshHosts hosts(path(u"config"_s));
        const HostSettings settings(directory_->path(), hosts);
        QCOMPARE(settings.of(u"a"_s), (QJsonObject{{u"x"_s, 1}}));
        QCOMPARE(settings.of(u"c"_s), QJsonObject());
        write(settings_, "{'a': {'settings': {'x': 3}}");
        QTRY_VERIFY(!settings.problem().isEmpty());
        QCOMPARE(settings.of(u"a"_s), (QJsonObject{{u"x"_s, 1}})); // As before.
        write(settings_, "{'a': {'settings': {'x': 3}}}");
        QTRY_COMPARE(settings.of(u"a"_s), (QJsonObject{{u"x"_s, 3}}));
        QCOMPARE(settings.problem(), QString());
    }

    // A new host of the same name starts afresh.
    void forgetsHostsThatAreGone()
    {
        const SshHosts hosts(path(u"config"_s));
        const HostSettings settings(directory_->path(), hosts);
        write(u"config"_s, "Host b\n");
        QTRY_COMPARE(settings.of(u"a"_s), QJsonObject());
        QCOMPARE(settings.of(u"b"_s), (QJsonObject{{u"x"_s, 2}}));
        QVERIFY(!read(settings_).contains("'a'"));
        QVERIFY(read(settings_).contains("// Mine"));
    }

    void renamesInWhatIsThereNow()
    {
        const SshHosts hosts(path(u"config"_s));
        HostSettings settings(directory_->path(), hosts);
        write(settings_, "{'a': {'settings': {'x': 3}}, 'b': {'settings': {'x': 4}}}"); // By another program, just now.
        QString error;
        QVERIFY2(settings.rename(u"a"_s, u"c"_s, &error), qPrintable(error));
        QCOMPARE(settings.of(u"c"_s), (QJsonObject{{u"x"_s, 3}}));
        QVERIFY(read(settings_).contains("'x': 4"));
    }

    void keepsThemWithoutAnyConfiguration()
    {
        QVERIFY(QFile::remove(path(u"config"_s)));
        const QByteArray before = read(settings_);
        const SshHosts hosts(path(u"config"_s));
        const HostSettings settings(directory_->path(), hosts);
        QCOMPARE(read(settings_), before);
    }

    void savesRenamesAndClearsIcon()
    {
        const SshHosts hosts(path(u"config"_s));
        HostSettings settings(directory_->path(), hosts);
        QString error;
        QVERIFY2(settings.setIcon(u"a"_s, u"os/ubuntu"_s, &error), qPrintable(error));
        QCOMPARE(settings.icon(u"a"_s), u"os/ubuntu"_s);
        QCOMPARE(settings.of(u"a"_s), (QJsonObject{{u"x"_s, 1}}));
        QVERIFY(read(settings_).contains("// Mine"));
        QCOMPARE(HostSettings(directory_->path(), hosts).icon(u"a"_s), u"os/ubuntu"_s);

        QVERIFY2(settings.rename(u"a"_s, u"c"_s, &error), qPrintable(error));
        QCOMPARE(settings.icon(u"a"_s), QString());
        QCOMPARE(settings.icon(u"c"_s), u"os/ubuntu"_s);

        QVERIFY2(settings.setIcon(u"c"_s, {}, &error), qPrintable(error));
        QCOMPARE(settings.icon(u"c"_s), QString());
        QCOMPARE(settings.of(u"c"_s), (QJsonObject{{u"x"_s, 1}}));
        QVERIFY(!read(settings_).contains("'icon'"));

        QVERIFY2(settings.setIcon(u"b"_s, u"rocket"_s, &error), qPrintable(error));
        write(u"config"_s, "Host a\n");
        QTRY_COMPARE(settings.icon(u"b"_s), QString());
    }

private:
    QString path(const QString& name) const { return directory_->filePath(name); }
    // Quotes are ' in the text, which moc can read, and " in the file.
    void write(const QString& name, QByteArray text)
    {
        QFile file(path(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text.replace('\'', '"'));
    }
    QByteArray read(const QString& name) const
    {
        QFile file(path(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll().replace('"', '\'') : QByteArray();
    }

    const QString settings_ = u"ssh-alias-overrides.json"_s;
    std::unique_ptr<QTemporaryDir> directory_;
};

QTEST_GUILESS_MAIN(HostSettingsTest)
#include "host_settings_test.moc"
