// SPDX-License-Identifier: MIT
// The real program with its first page and a terminal. For a font with several
// families that nobody has passed to prepareFont(), Qt looks through all that
// are installed, which holds up the start by about a second when there are many.
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class StartupFontsTest : public QObject {
    Q_OBJECT

private slots:
    void doesNotLookThroughAllFonts()
    {
        const QTemporaryDir state;
        QProcess program;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"QT_LOGGING_RULES"_s, u"qt.qpa.fonts.debug=true"_s);
        environment.insert(u"QT_FORCE_STDERR_LOGGING"_s, u"1"_s);
        program.setProcessEnvironment(environment);
        program.setProcessChannelMode(QProcess::MergedChannels);
        program.start(QString::fromUtf8(MUXORA_APPLICATION_PATH), {u"--smoke"_s, u"--fresh"_s, u"--state-dir"_s, state.path(), u"--profile"_s, u"cmd"_s});
        QVERIFY2(program.waitForFinished(), qPrintable(program.errorString()));
        QCOMPARE(program.exitCode(), 0);
        const QByteArray log = program.readAll();
        QVERIFY(log.contains("Populate family:")); // Else it does not say what it does.
        const qsizetype search = log.indexOf("fallbacksForFamily");
        QVERIFY2(search < 0, log.sliced(std::max<qsizetype>(search, 0)).left(200).constData());
    }
};

QTEST_MAIN(StartupFontsTest)
#include "startup_fonts_test.moc"
