#include "common/state_paths.hpp"
#include "mcp/tool_catalog.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

QString runWhere(const QString& program, const QStringList& extraArguments = {})
{
    QProcess process;
    QStringList arguments = extraArguments;
    arguments << u"--where"_s;
    process.start(program, arguments);
    if (!process.waitForFinished() || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return {};
    return QDir::cleanPath(QDir::fromNativeSeparators(QString::fromUtf8(process.readAllStandardOutput()).trimmed()));
}

} // namespace

class ToolCatalogTest : public QObject {
    Q_OBJECT

private slots:
    void explainsWrongArguments_data()
    {
        QTest::addColumn<QString>("tool");
        QTest::addColumn<QJsonObject>("arguments");
        QTest::addColumn<QString>("named");
        QTest::newRow("right") << u"command_run"_s << QJsonObject{{u"command"_s, u"a"_s}, {u"arguments"_s, QJsonObject{{u"any"_s, 1}}}} << QString();
        QTest::newRow("missing") << u"command_run"_s << QJsonObject{} << u"command"_s;
        QTest::newRow("unknown") << u"command_run"_s << QJsonObject{{u"command"_s, u"a"_s}, {u"pane"_s, u"b"_s}} << u"pane"_s;
        QTest::newRow("other type") << u"command_run"_s << QJsonObject{{u"command"_s, 1}} << u"command"_s;
        QTest::newRow("nested steps right")
            << u"terminal_input"_s
            << QJsonObject{{u"steps"_s, QJsonArray{
                                            QJsonObject{{u"wait"_s, u"prompt"_s}, {u"seconds"_s, 2}},
                                            QJsonObject{{u"click"_s, QJsonObject{{u"row"_s, 1}, {u"column"_s, 2}, {u"button"_s, u"left"_s}, {u"modifiers"_s, QJsonArray{u"Ctrl"_s}}}}}}}}
            << QString();
        QTest::newRow("array item type")
            << u"terminal_input"_s << QJsonObject{{u"keys"_s, QJsonArray{1}}} << u"keys[0]"_s;
        QTest::newRow("object array item type")
            << u"terminal_input"_s << QJsonObject{{u"steps"_s, QJsonArray{u"Enter"_s}}} << u"steps[0]"_s;
        QTest::newRow("object array unknown field")
            << u"terminal_input"_s << QJsonObject{{u"steps"_s, QJsonArray{QJsonObject{{u"bogus"_s, 1}}}}} << u"bogus"_s;
        QTest::newRow("nested missing required")
            << u"terminal_input"_s
            << QJsonObject{{u"steps"_s, QJsonArray{QJsonObject{{u"click"_s, QJsonObject{{u"row"_s, 1}}}}}}}
            << u"steps[0].click.column"_s;
        QTest::newRow("nested field type")
            << u"terminal_input"_s
            << QJsonObject{{u"steps"_s, QJsonArray{QJsonObject{{u"click"_s, QJsonObject{{u"row"_s, u"1"_s}, {u"column"_s, 0}}}}}}}
            << u"steps[0].click.row"_s;
        QTest::newRow("nested enum")
            << u"terminal_input"_s
            << QJsonObject{{u"steps"_s, QJsonArray{QJsonObject{{u"click"_s, QJsonObject{{u"row"_s, 1}, {u"column"_s, 0}, {u"button"_s, u"side"_s}}}}}}}
            << u"steps[0].click.button"_s;
        QTest::newRow("nested unknown field")
            << u"terminal_input"_s
            << QJsonObject{{u"steps"_s, QJsonArray{QJsonObject{{u"scroll"_s, QJsonObject{{u"row"_s, 1}, {u"column"_s, 0}, {u"lines"_s, 2}, {u"fast"_s, true}}}}}}}
            << u"fast"_s;
        QTest::newRow("nested array item type")
            << u"terminal_input"_s
            << QJsonObject{{u"steps"_s, QJsonArray{QJsonObject{{u"click"_s, QJsonObject{{u"row"_s, 1}, {u"column"_s, 0}, {u"modifiers"_s, QJsonArray{true}}}}}}}}
            << u"steps[0].click.modifiers[0]"_s;
    }
    void explainsWrongArguments()
    {
        QFETCH(QString, tool);
        QFETCH(QJsonObject, arguments);
        QFETCH(QString, named);
        const QString wrong = wrongArguments(mcpTool(tool), arguments);
        QCOMPARE(wrong.isEmpty(), named.isEmpty());
        QVERIFY2(wrong.contains(named), qPrintable(wrong));
    }

    // AI programs ask the user or not by these, and Muxora allows by them.
    void everyToolSaysWhatItDoes()
    {
        QSet<QString> names;
        for (const QJsonValue& tool : mcpTools()) {
            const QString name = tool["name"_L1].toString();
            QVERIFY2(!name.isEmpty() && !names.contains(name), qPrintable(name));
            names.insert(name);
            QVERIFY2(!tool["description"_L1].toString().isEmpty(), qPrintable(name));
            QVERIFY2(tool["annotations"_L1]["readOnlyHint"_L1].isBool(), qPrintable(name));
            const QJsonObject properties = tool["inputSchema"_L1]["properties"_L1].toObject();
            for (const QJsonValue& property : properties)
                QVERIFY2(property["type"_L1].isString() && property["description"_L1].isString(), qPrintable(name));
            for (const QJsonValue& required : tool["inputSchema"_L1]["required"_L1].toArray())
                QVERIFY2(properties.contains(required.toString()), qPrintable(name));
        }
    }

    void resolvesTheSameStateDirectory()
    {
        const bool wasTestMode = QStandardPaths::isTestModeEnabled();
        const QString wasOrg = QCoreApplication::organizationName();
        const QString wasApp = QCoreApplication::applicationName();
        const auto restore = qScopeGuard([&] {
            QStandardPaths::setTestModeEnabled(wasTestMode);
            QCoreApplication::setOrganizationName(wasOrg);
            QCoreApplication::setApplicationName(wasApp);
        });
        QStandardPaths::setTestModeEnabled(false);
        QCoreApplication::setOrganizationName(u"Muxora"_s);
        QCoreApplication::setApplicationName(u"Muxora"_s);

        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const QString source = QStringLiteral(MUXORA_MCP_PATH);
        const QString copied = temporary.filePath(QFileInfo(source).fileName());
        QVERIFY(QFile::copy(source, copied));

        const auto expected = [&](const QString& explicitDirectory) {
            return QDir::cleanPath(QDir::fromNativeSeparators(resolveStateDirectory(explicitDirectory, temporary.path())));
        };

        QCOMPARE(runWhere(copied), expected({}));

        QFile dataFile(temporary.filePath(u"data"_s));
        QVERIFY(dataFile.open(QIODevice::WriteOnly));
        dataFile.close();
        QCOMPARE(runWhere(copied), expected({}));
        QVERIFY(dataFile.remove());

        QVERIFY(QDir(temporary.path()).mkdir(u"data"_s));
        QCOMPARE(runWhere(copied), expected({}));

        const QString explicitDirectory = temporary.filePath(u"custom-state"_s);
        QCOMPARE(runWhere(copied, {u"--state-dir"_s, explicitDirectory}), expected(explicitDirectory));
    }
};

QTEST_GUILESS_MAIN(ToolCatalogTest)
#include "tool_catalog_test.moc"
