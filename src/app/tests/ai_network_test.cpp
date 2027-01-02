#include "ai_network.hpp"

#include "ai_access.hpp"
#include "ai_connection.hpp"
#include "ai_setting_tools.hpp"
#include "ai_window_tools.hpp"
#include "common/tests/memory_secrets.hpp"
#include "page_items.hpp"

#include "workspace_host/quick_placeholder.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTest>
#include <algorithm>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

// From the settings to an AI program that only has the address and the key.
class AiNetworkTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        kept_ = {};
        windows_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        workspace_->setContentFactory(quickPlaceholderFactory(*windows_, QuickWorkspace::engine()));
        AiAccess::declareSettings(windows_->settings());
        AiNetwork::declareSettings(windows_->settings());
        access_ = std::make_unique<AiAccess>(*windows_, *workspace_);
        addWindowTools(*access_, *windows_, *workspace_);
        addSettingTools(*access_, *windows_);
        window_ = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
        windows_->addTab(window_, {.title = u"一"_s, .contentType = u"note"_s});
        {
            // One that the system gives to nobody who does not name it.
            QTcpServer free;
            QVERIFY(QTest::qWaitFor([&] { return free.listen(QHostAddress::LocalHost, quint16(QRandomGenerator::global()->bounded(20000, 30000))); }));
            set(u"ai.port"_s, free.serverPort());
        }
        start();
    }
    void cleanup()
    {
        network_.reset();
        access_.reset();
        workspace_.reset();
        windows_.reset();
    }

    void letsInWhoHasTheKey()
    {
        openIt();
        QVERIFY(readsState(network_->key()));
        QCOMPARE(statusWith(u"another"_s), 401);
        QCOMPARE(statusWith({}), 401);
    }

    void isOpenOnlyWhileTheUserLetsAiProgramsIn()
    {
        set(u"ai.network"_s, u"local"_s);
        QVERIFY(!network_->isOpen());
        set(u"ai.access"_s, u"full"_s);
        QTRY_VERIFY2(network_->isOpen(), qPrintable(network_->error()));
        const QString key = network_->key();
        set(u"ai.access"_s, u"off"_s);
        QVERIFY(!network_->isOpen());
        QVERIFY(QTest::qWaitFor([&] { return statusWith(key) == 0; }));
    }

    // The answer has to come back the way that the call has closed.
    void answersTheCallThatClosesIt()
    {
        openIt();
        const auto [status, body] = post(network_->key(), u"setting_write"_s, {{u"values"_s, QJsonObject{{u"ai.network"_s, u"off"_s}}}});
        QCOMPARE(status, 200);
        QVERIFY2(body.contains("ai.network") && !body.contains("\"isError\":true"), body);
        QVERIFY(!network_->isOpen());

        set(u"ai.network"_s, u"local"_s);
        QTRY_VERIFY2(network_->isOpen(), qPrintable(network_->error()));
        QVERIFY(readsState(network_->key()));
    }

    void keepsTheKeyUntilTheUserChangesIt()
    {
        openIt();
        const QString old = network_->key();
        network_.reset();
        start(); // As after Muxora was closed.
        QTRY_VERIFY2(network_->isOpen(), qPrintable(network_->error()));
        QCOMPARE(network_->key(), old);

        addAiConnections(*windows_, *network_);
        const auto& rows = windows_->settings().actions();
        std::ranges::find(rows, u"ai.network.changeKey"_s, &SettingAction::id)->run();
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogNamed(u"AiNetworkKey"_s)));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        itemNamed(dialog->contentItem(), u"key"_s)->forceActiveFocus();
        QTest::keySequence(dialog, QKeySequence::SelectAll);
        type(dialog, u"not possible"_s);
        QVERIFY(!itemNamed(dialog->contentItem(), u"DialogAccept"_s)->isEnabled());
        QTest::keySequence(dialog, QKeySequence::SelectAll);
        type(dialog, u"my-own.key"_s);
        clickItem(itemNamed(dialog->contentItem(), u"DialogAccept"_s));
        QCOMPARE(network_->key(), u"my-own.key"_s);
        QTRY_VERIFY2(network_->isOpen(), qPrintable(network_->error()));
        QCOMPARE(statusWith(old), 401);
        QVERIFY(readsState(network_->key()));
    }

    void tellsWhyItCannotBeOpened()
    {
        QTcpServer other;
        QVERIFY(other.listen(QHostAddress::LocalHost));
        const int free = windows_->settings().value(u"ai.port"_s).toInt();
        set(u"ai.port"_s, other.serverPort());
        set(u"ai.access"_s, u"full"_s);
        set(u"ai.network"_s, u"local"_s);
        QTRY_VERIFY(!network_->error().isEmpty());
        QVERIFY(!network_->isOpen());
        set(u"ai.network"_s, u"off"_s);
        QCOMPARE(network_->error(), QString());

        set(u"ai.network"_s, u"local"_s);
        set(u"ai.port"_s, free);
        QTRY_VERIFY2(network_->isOpen(), qPrintable(network_->error()));
        QVERIFY(network_->error().isEmpty());
    }

    void staysClosedWithoutAKey()
    {
        kept_.failRead = true;
        set(u"ai.access"_s, u"full"_s);
        set(u"ai.network"_s, u"local"_s);
        QVERIFY(!network_->isOpen());
        QVERIFY(!network_->error().isEmpty());
    }

private:
    void start() { network_ = std::make_unique<AiNetwork>(windows_->settings(), std::make_unique<MemorySecrets>(kept_), QStringLiteral(MUXORA_MCP_PATH)); }
    void set(const QString& id, const QJsonValue& value) { QVERIFY(windows_->settings().setValue(id, value)); }
    void openIt()
    {
        set(u"ai.access"_s, u"full"_s);
        set(u"ai.network"_s, u"local"_s);
        QTRY_VERIFY2(network_->isOpen(), qPrintable(network_->error()));
    }

    // Calls a tool in the way that needs no handshake.
    std::pair<int, QByteArray> post(const QString& key, const QString& tool = u"state_read"_s, const QJsonObject& arguments = {})
    {
        QNetworkRequest request(QUrl(network_->addresses().first()));
        request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
        request.setRawHeader("Accept", "application/json, text/event-stream");
        request.setRawHeader("MCP-Protocol-Version", "2026-07-28");
        request.setRawHeader("Mcp-Method", "tools/call");
        request.setRawHeader("Mcp-Name", tool.toLatin1());
        if (!key.isEmpty())
            request.setRawHeader("Authorization", "Bearer " + key.toLatin1());
        const QJsonObject meta{{u"io.modelcontextprotocol/protocolVersion"_s, u"2026-07-28"_s},
                               {u"io.modelcontextprotocol/clientCapabilities"_s, QJsonObject()},
                               {u"io.modelcontextprotocol/clientInfo"_s, QJsonObject{{u"name"_s, u"test"_s}, {u"version"_s, u"1"_s}}}};
        const QJsonObject call{{u"jsonrpc"_s, u"2.0"_s}, {u"id"_s, 1}, {u"method"_s, u"tools/call"_s},
                               {u"params"_s, QJsonObject{{u"name"_s, tool}, {u"arguments"_s, arguments}, {u"_meta"_s, meta}}}};
        QNetworkAccessManager client;
        const std::unique_ptr<QNetworkReply> reply(client.post(request, QJsonDocument(call).toJson()));
        [&] { QTRY_VERIFY(reply->isFinished()); }();
        return {reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), reply->readAll()};
    }
    int statusWith(const QString& key) { return post(key).first; } // 0 if nobody answers.
    bool readsState(const QString& key)
    {
        const auto [status, body] = post(key);
        const bool read = status == 200 && body.contains("Workbench");
        if (!read)
            qWarning() << status << body;
        return read;
    }

    MemorySecrets::Kept kept_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<AiAccess> access_;
    std::unique_ptr<AiNetwork> network_;
    WindowId window_;
};

QTEST_MAIN(AiNetworkTest)
#include "ai_network_test.moc"
