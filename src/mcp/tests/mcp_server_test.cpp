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
    }

    void explainsWrongArguments_data()
    {
        QTest::addColumn<QJsonObject>("arguments");
        QTest::addColumn<QString>("named");
        QTest::newRow("right") << QJsonObject{{u"command"_s, u"a"_s}, {u"arguments"_s, QJsonObject()}} << QString();
        QTest::newRow("missing") << QJsonObject{} << u"command"_s;
        QTest::newRow("unknown") << QJsonObject{{u"command"_s, u"a"_s}, {u"pane"_s, u"b"_s}} << u"pane"_s;
        QTest::newRow("other type") << QJsonObject{{u"command"_s, 1}} << u"command"_s;
    }
    void explainsWrongArguments()
    {
        QFETCH(QJsonObject, arguments);
        QFETCH(QString, named);
        const QString wrong = wrongArguments(mcpTool(u"command_run"_s), arguments);
        QCOMPARE(wrong.isEmpty(), named.isEmpty());
        QVERIFY(wrong.contains(named));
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
