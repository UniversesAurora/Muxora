// SPDX-License-Identifier: MIT
#include "platform/windows/system_probe.hpp"
#include "terminal/shell_integration/shell_integration.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

const auto git = u"\"C:\\Program Files\\Git\\bin\\bash.exe\" -i -l"_s;

class HomeSystem final : public SystemProbe {
public:
    explicit HomeSystem(QString home) : home_(std::move(home)) {}
    QString environment(const QString& name) const override { return name == u"USERPROFILE" ? home_ : QString(); }

private:
    QString home_;
};

// Runs a step and returns the error it ends with.
QString finished(const std::function<void(ShellIntegration::Done)>& step)
{
    std::optional<QString> result;
    step([&](const QString& error) { result = error; });
    return QTest::qWaitFor([&] { return result.has_value(); }, 30000) ? *result : u"nothing came"_s;
}

} // namespace

class ShellIntegrationTest : public QObject {
    Q_OBJECT

private slots:
    void leavesTheRestAlone_data()
    {
        QTest::addColumn<QByteArray>("text");
        QTest::newRow("empty") << QByteArray();
        QTest::newRow("lines") << QByteArray("a\nb\n");
        QTest::newRow("no last line break") << QByteArray("a\nb");
        QTest::newRow("blank lines") << QByteArray("a\n\n\n");
        QTest::newRow("windows") << QByteArray("a\r\nb\r\n");
        QTest::newRow("windows, no last line break") << QByteArray("a\r\nb");
        QTest::newRow("old macintosh") << QByteArray("a\rb\r");
        QTest::newRow("marks within lines") << QByteArray("echo '# >>> Muxora shell integration >>>'\n");
        QTest::newRow("not utf-8") << QByteArray("caf\xe9\n");
    }
    void leavesTheRestAlone()
    {
        QFETCH(QByteArray, text);
        const QByteArray with = ShellIntegration::with(text, "one\ntwo\n");
        QVERIFY(with.startsWith(text));
        QVERIFY(with.contains("two"));
        QCOMPARE(with.contains("two\r\n"), text.contains("\r\n"));
        QCOMPARE(ShellIntegration::without(with), text);
        // Again, with others, after the user wrote more.
        const QByteArray more = with + "c\n";
        const QByteArray again = ShellIntegration::with(more, "three\n");
        QVERIFY(!again.contains("two") && again.contains("three"));
        QVERIFY(again.endsWith("c\n"));
        QCOMPARE(ShellIntegration::without(again), text + "c\n");
        QCOMPARE(ShellIntegration::without(text), text);
    }

    void refusesDamagedMarks()
    {
        const QByteArray whole = ShellIntegration::with("a\n", "one\n");
        const QByteArray start = whole.first(whole.indexOf("one"));
        QVERIFY(ShellIntegration::intact("a\n") && ShellIntegration::intact(whole));
        QVERIFY(!ShellIntegration::intact(whole.chopped(5)));
        QVERIFY(!ShellIntegration::intact(start + "mine\n" + whole));
        QVERIFY(!ShellIntegration::intact(whole + whole));
        QVERIFY(!ShellIntegration::intact(whole.sliced(start.size()) + start));

        const QTemporaryDir home;
        QFile file(home.filePath(u".bashrc"_s));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(start) > 0);
        file.close();
        const auto shell = ShellIntegration::create(git, HomeSystem(home.path()));
        QVERIFY(!finished([&](auto done) { shell->load(done); }).isEmpty());
    }

    void keepsWhatWasWrittenMeanwhile()
    {
        const QTemporaryDir home;
        const auto shell = ShellIntegration::create(git, HomeSystem(home.path()));
        QCOMPARE(finished([&](auto done) { shell->load(done); }), QString());
        QFile file(home.filePath(u".bashrc"_s));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("new\n") > 0);
        file.close();
        QVERIFY(!finished([&](auto done) { shell->install(done); }).isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), "new\n");
    }

    void changesTheFile()
    {
        const QTemporaryDir home;
        const QString path = home.filePath(u".bashrc"_s);
        const auto bytes = [&path] {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("alias l=ls\n") > 0);
        file.close();
        const auto shell = ShellIntegration::create(git, HomeSystem(home.path()));
        QVERIFY(shell);
        QCOMPARE(finished([&](auto done) { shell->load(done); }), QString());
        QCOMPARE(shell->file(), path);
        QVERIFY(!shell->installed());
        QCOMPARE(bytes(), "alias l=ls\n"); // Not before it is told to.
        QCOMPARE(finished([&](auto done) { shell->install(done); }), QString());
        QVERIFY(shell->installed());
        QVERIFY(bytes().contains("PROMPT_COMMAND"));
        const auto later = ShellIntegration::create(git, HomeSystem(home.path()));
        QCOMPARE(finished([&](auto done) { later->load(done); }), QString());
        QVERIFY(later->installed());
        QCOMPARE(finished([&](auto done) { later->remove(done); }), QString());
        QCOMPARE(bytes(), "alias l=ls\n");
    }

    void asksPowerShellForItsFile()
    {
        const auto shell = ShellIntegration::create(u"powershell.exe -NoLogo"_s, SystemProbe());
        QVERIFY(shell);
        const QString error = finished([&](auto done) { shell->load(done); });
        // Its default is to run no scripts at all.
        if (error.isEmpty())
            QVERIFY2(shell->file().endsWith(u".ps1"_s), qPrintable(shell->file()));
        else
            QVERIFY2(shell->file().isEmpty() && !error.contains(u"nothing came"_s), qPrintable(error));
    }

    void knowsWhichProgramsAreShells()
    {
        QVERIFY(ShellIntegration::create(u"wsl.exe -d Debian --cd ~"_s, SystemProbe()));
        QVERIFY(ShellIntegration::create(u"\"C:\\x\\pwsh.exe\" -NoLogo"_s, SystemProbe()));
        QVERIFY(!ShellIntegration::create(u"cmd.exe"_s, SystemProbe())); // Reports without a file.
        QVERIFY(!ShellIntegration::create(u"python.exe"_s, SystemProbe()));
        QVERIFY(!ShellIntegration::create({}, SystemProbe()));
    }

    void saysWhenTheProgramIsMissing()
    {
        const auto shell = ShellIntegration::create(u"C:\\no\\such\\pwsh.exe"_s, SystemProbe());
        QVERIFY(!finished([&](auto done) { shell->load(done); }).isEmpty());
    }
};

QTEST_GUILESS_MAIN(ShellIntegrationTest)
#include "shell_integration_test.moc"
