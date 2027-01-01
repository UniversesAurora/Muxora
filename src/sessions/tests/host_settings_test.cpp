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

    void savesRenamesAndClearsFavorite()
    {
        const SshHosts hosts(path(u"config"_s));
        HostSettings settings(directory_->path(), hosts);
        QString error;
        QVERIFY2(settings.setFavorite(u"a"_s, true, &error), qPrintable(error));
        QVERIFY(settings.favorite(u"a"_s));
        QVERIFY(HostSettings(directory_->path(), hosts).favorite(u"a"_s));
        QVERIFY(read(settings_).contains("// Mine"));

        QVERIFY2(settings.rename(u"a"_s, u"c"_s, &error), qPrintable(error));
        QVERIFY(!settings.favorite(u"a"_s));
        QVERIFY(settings.favorite(u"c"_s));

        QVERIFY2(settings.setFavorite(u"c"_s, false, &error), qPrintable(error));
        QVERIFY(!settings.favorite(u"c"_s));
        QVERIFY(!read(settings_).contains("'favorite'"));

        QVERIFY2(settings.setFavorite(u"b"_s, true, &error), qPrintable(error));
        write(u"config"_s, "Host a\n");
        QTRY_VERIFY(!settings.favorite(u"b"_s));
    }

    void savesRenamesAndClearsColor()
    {
        const SshHosts hosts(path(u"config"_s));
        HostSettings settings(directory_->path(), hosts);
        QString error;
        QVERIFY2(settings.setColor(u"a"_s, u"green"_s, &error), qPrintable(error));
        QCOMPARE(settings.color(u"a"_s), u"green"_s);
        QCOMPARE(HostSettings(directory_->path(), hosts).color(u"a"_s), u"green"_s);
        QVERIFY(read(settings_).contains("// Mine"));

        QVERIFY2(settings.rename(u"a"_s, u"c"_s, &error), qPrintable(error));
        QCOMPARE(settings.color(u"a"_s), QString());
        QCOMPARE(settings.color(u"c"_s), u"green"_s);

        QVERIFY2(settings.setColor(u"c"_s, {}, &error), qPrintable(error));
        QCOMPARE(settings.color(u"c"_s), QString());
        QVERIFY(!read(settings_).contains("'color'"));

        QVERIFY2(settings.setColor(u"b"_s, u"purple"_s, &error), qPrintable(error));
        write(u"config"_s, "Host a\n");
        QTRY_COMPARE(settings.color(u"b"_s), QString());
    }

    // Prevents per-host single-setting edits from overwriting concurrent external
    // edits on other keys or losing JSONC comments inside "settings".
    void savesAndClearsSettingsWhileKeepingComments()
    {
        write(settings_, "{\n  // Mine\n  'a': {\n    'settings': {\n      // Inner\n      'keep': 1\n    }\n  },\n"
                         "  'b': {'settings': {'x': 2}}\n}\n");
        const SshHosts hosts(path(u"config"_s));
        HostSettings settings(directory_->path(), hosts);
        QCOMPARE(settings.of(u"a"_s), (QJsonObject{{u"keep"_s, 1}}));

        // Simulate an external edit to another key before the watcher refreshes.
        write(settings_, "{\n  // Mine\n  'a': {\n    'settings': {\n      // Inner\n      'keep': 1,\n      'external': 2\n    }\n  },\n"
                         "  'b': {'settings': {'x': 2}}\n}\n");
        QString error;
        QVERIFY2(settings.setSetting(u"a"_s, u"terminal.fontSize"_s, 15.0, &error), qPrintable(error));
        QCOMPARE(settings.of(u"a"_s), (QJsonObject{{u"keep"_s, 1}, {u"external"_s, 2}, {u"terminal.fontSize"_s, 15.0}}));
        QVERIFY(read(settings_).contains("// Mine"));
        QVERIFY(read(settings_).contains("// Inner"));
        QCOMPARE(HostSettings(directory_->path(), hosts).of(u"a"_s), settings.of(u"a"_s));

        // External edit adding another key before clearing terminal.fontSize must also survive.
        write(settings_, "{\n  // Mine\n  'a': {\n    'settings': {\n      // Inner\n      'keep': 1,\n      'external': 2,\n"
                         "      'external2': 3,\n      'terminal.fontSize': 15\n    }\n  },\n"
                         "  'b': {'settings': {'x': 2}}\n}\n");
        QVERIFY2(settings.setSetting(u"a"_s, u"terminal.fontSize"_s, QJsonValue::Undefined, &error), qPrintable(error));
        QCOMPARE(settings.of(u"a"_s), (QJsonObject{{u"keep"_s, 1}, {u"external"_s, 2}, {u"external2"_s, 3}}));
        QVERIFY(read(settings_).contains("// Mine"));
        QVERIFY(read(settings_).contains("// Inner"));

        // Clearing all remaining settings removes the now-empty host entry cleanly.
        for (const QString& key : {u"keep"_s, u"external"_s, u"external2"_s})
            QVERIFY2(settings.setSetting(u"a"_s, key, QJsonValue::Undefined, &error), qPrintable(error));
        QCOMPARE(settings.of(u"a"_s), QJsonObject());
        QVERIFY(read(settings_).contains("// Mine"));
        QVERIFY(!read(settings_).contains("'a'"));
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
