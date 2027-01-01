#include "mcp/mcp_server.hpp"
#include "mcp/tool_catalog.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

const QJsonObject stateless{{u"io.modelcontextprotocol/protocolVersion"_s, u"2026-07-28"_s},
                            {u"io.modelcontextprotocol/clientCapabilities"_s, QJsonObject()},
                            {u"io.modelcontextprotocol/clientInfo"_s, QJsonObject{{u"name"_s, u"helper"_s}, {u"version"_s, u"1"_s}}}};

} // namespace

// The rules are those of modelcontextprotocol.io for the versions named here.
class McpServerTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        sent_.clear();
        calls_.clear();
        cancelled_ = 0;
        server_ = std::make_unique<McpServer>(u"1.0"_s, McpServer::Host{
            .send = [this](const QJsonObject& message) { sent_.append(message); },
            .call = [this](const McpCall& call, const McpServer::Finish& finish) {
                calls_.append({call, finish});
                return [this] { ++cancelled_; };
            }});
    }

    void answersClientsWithoutAHandshake()
    {
        const QJsonObject found = ask(u"server/discover"_s, {{u"_meta"_s, stateless}})["result"_L1].toObject();
        QCOMPARE(found["resultType"_L1], u"complete"_s);
        QVERIFY(found["supportedVersions"_L1].toArray().contains(u"2026-07-28"_s));
        QVERIFY(found["capabilities"_L1].toObject().contains("tools"_L1));
        QCOMPARE(ask(u"tools/list"_s, {{u"_meta"_s, stateless}})["result"_L1]["tools"_L1].toArray(), mcpTools());
    }

    void agreesOnAVersionWithOlderClients_data()
    {
        QTest::addColumn<QString>("wanted");
        QTest::addColumn<QString>("agreed");
        QTest::newRow("newest") << u"2025-11-25"_s << u"2025-11-25"_s;
        QTest::newRow("older") << u"2025-06-18"_s << u"2025-06-18"_s;
        QTest::newRow("unknown") << u"2019-01-01"_s << u"2025-11-25"_s;
    }
    void agreesOnAVersionWithOlderClients()
    {
        QFETCH(QString, wanted);
        QFETCH(QString, agreed);
        const QJsonObject parameters{{u"protocolVersion"_s, wanted}, {u"clientInfo"_s, QJsonObject{{u"name"_s, u"helper"_s}}}};
        QCOMPARE(ask(u"initialize"_s, parameters)["result"_L1]["protocolVersion"_L1].toString(), agreed);
        take({{u"jsonrpc"_s, u"2.0"_s}, {u"method"_s, u"notifications/initialized"_s}});
        QVERIFY(sent_.isEmpty());
        QCOMPARE(ask(u"tools/list"_s, {})["result"_L1]["tools"_L1].toArray(), mcpTools());
        QVERIFY(ask(u"ping"_s, {})["result"_L1].isObject());
        ask(u"tools/call"_s, {{u"name"_s, u"state_read"_s}});
        QCOMPARE(calls_.constLast().first.client, u"helper"_s);
    }

    void refuses_data()
    {
        QTest::addColumn<QByteArray>("line");
        QTest::addColumn<int>("code");
        const auto with = [](const QString& method, QJsonObject parameters, const QJsonObject& meta) {
            parameters.insert("_meta"_L1, meta);
            return QJsonDocument(QJsonObject{{u"jsonrpc"_s, u"2.0"_s}, {u"id"_s, 1}, {u"method"_s, method}, {u"params"_s, parameters}}).toJson(QJsonDocument::Compact);
        };
        QJsonObject other = stateless;
        other["io.modelcontextprotocol/protocolVersion"_L1] = u"2099-01-01"_s;
        QJsonObject withoutCapabilities = stateless;
        withoutCapabilities.remove("io.modelcontextprotocol/clientCapabilities"_L1);
        QTest::newRow("not JSON") << "{"_ba << -32700;
        QTest::newRow("no request") << R"({"jsonrpc":"2.0","id":1})"_ba << -32600;
        QTest::newRow("no JSON-RPC 2.0") << R"({"id":1,"method":"ping"})"_ba << -32600;
        QTest::newRow("id that is none") << R"({"jsonrpc":"2.0","id":null,"method":"ping"})"_ba << -32600;
        QTest::newRow("initialize without a version") << R"({"jsonrpc":"2.0","id":1,"method":"initialize"})"_ba << -32602;
        QTest::newRow("arguments in a list") << with(u"tools/call"_s, {{u"name"_s, u"state_read"_s}, {u"arguments"_s, QJsonArray{1}}}, stateless) << -32602;
        QTest::newRow("unknown method") << with(u"prompts/list"_s, {}, stateless) << -32601;
        QTest::newRow("no version") << with(u"tools/list"_s, {}, {}) << -32602;
        QTest::newRow("no capabilities") << with(u"tools/list"_s, {}, withoutCapabilities) << -32602;
        QTest::newRow("unknown version") << with(u"tools/list"_s, {}, other) << -32022;
        QTest::newRow("unknown tool") << with(u"tools/call"_s, {{u"name"_s, u"nothing"_s}}, stateless) << -32602;
    }
    void refuses()
    {
        QFETCH(QByteArray, line);
        QFETCH(int, code);
        server_->take(line);
        QCOMPARE(sent_.size(), 1);
        QCOMPARE(sent_.first()["error"_L1]["code"_L1].toInt(), code);
        QVERIFY(calls_.isEmpty());
    }

    // Each gets its own answer, in whatever order they come.
    void keepsCallsApart()
    {
        call(u"first"_s);
        call(2);
        QCOMPARE(calls_.size(), 2);
        calls_[1].second({{u"content"_s, u"b"_s}});
        calls_[0].second({{u"content"_s, u"a"_s}});
        QCOMPARE(sent_.size(), 2);
        QCOMPARE(sent_[0]["id"_L1], 2);
        QCOMPARE(sent_[0]["result"_L1]["content"_L1], u"b"_s);
        QCOMPARE(sent_[1]["id"_L1], u"first"_s);
        QCOMPARE(sent_[1]["result"_L1]["content"_L1], u"a"_s);
    }

    void refusesAnIdThatIsInUse()
    {
        call(1);
        call(1);
        QCOMPARE(calls_.size(), 1);
        QCOMPARE(sent_.first()["error"_L1]["code"_L1].toInt(), -32600);
    }

    void givesNoAnswerToWhatWasCancelled()
    {
        call(1);
        const QJsonObject cancel{{u"jsonrpc"_s, u"2.0"_s}, {u"method"_s, u"notifications/cancelled"_s}, {u"params"_s, QJsonObject{{u"requestId"_s, 1}}}};
        take(cancel);
        QCOMPARE(cancelled_, 1);
        calls_.first().second({{u"content"_s, u"late"_s}});
        take(cancel); // It came too late.
        QCOMPARE(cancelled_, 1);
        QVERIFY(sent_.isEmpty());

        // Nor does another get it, with the same id.
        call(1);
        calls_.first().second({{u"content"_s, u"late"_s}});
        QVERIFY(sent_.isEmpty());
        calls_.last().second({{u"content"_s, u"new"_s}});
        QCOMPARE(sent_.first()["result"_L1]["content"_L1], u"new"_s);
    }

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

private:
    void take(const QJsonObject& message) { server_->take(QJsonDocument(message).toJson(QJsonDocument::Compact)); }
    void call(const QJsonValue& id)
    {
        take({{u"jsonrpc"_s, u"2.0"_s}, {u"id"_s, id}, {u"method"_s, u"tools/call"_s},
              {u"params"_s, QJsonObject{{u"name"_s, u"state_read"_s}, {u"_meta"_s, stateless}}}});
    }
    QJsonObject ask(const QString& method, const QJsonObject& parameters)
    {
        take({{u"jsonrpc"_s, u"2.0"_s}, {u"id"_s, 1}, {u"method"_s, method}, {u"params"_s, parameters}});
        return sent_.isEmpty() ? QJsonObject() : sent_.takeLast();
    }

    std::unique_ptr<McpServer> server_;
    QList<QJsonObject> sent_;
    QList<std::pair<McpCall, McpServer::Finish>> calls_;
    int cancelled_ = 0;
};

QTEST_GUILESS_MAIN(McpServerTest)
#include "mcp_server_test.moc"
