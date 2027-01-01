#include "ai_access.hpp"
#include "ai_window_tools.hpp"
#include "running_instance.hpp"

#include "workspace_host/quick_placeholder.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

namespace {

// As an AI program has it: muxora-mcp on a pipe.
class AiProgram {
public:
    explicit AiProgram(const QString& stateDirectory, PaneId terminal = {})
    {
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"MUXORA_TERMINAL"_s, terminal.isNull() ? QString() : terminal.toString(QUuid::WithoutBraces));
        process_.setProcessEnvironment(environment);
        process_.start(QStringLiteral(MUXORA_MCP_PATH), {u"--state-dir"_s, stateDirectory});
        send({{u"id"_s, 0}, {u"method"_s, u"initialize"_s},
              {u"params"_s, QJsonObject{{u"protocolVersion"_s, u"2025-11-25"_s}, {u"clientInfo"_s, QJsonObject{{u"name"_s, u"test"_s}}}}}});
    }
    ~AiProgram()
    {
        process_.closeWriteChannel(); // It ends by that.
        [this] { QTRY_COMPARE(process_.state(), QProcess::NotRunning); }();
    }

    // The result of a tool: its first text, which is an object unless it is an error.
    std::pair<QString, bool> call(const QString& tool, const QJsonObject& arguments = {})
    {
        const int id = ++lastId_;
        send({{u"id"_s, id}, {u"method"_s, u"tools/call"_s}, {u"params"_s, QJsonObject{{u"name"_s, tool}, {u"arguments"_s, arguments}}}});
        // The application is this process, so events have to go on.
        [&] { QTRY_VERIFY((receive(), results_.contains(id))); }();
        const QJsonObject result = results_.take(id);
        return {result["content"_L1][0]["text"_L1].toString(), !result["isError"_L1].toBool(true)};
    }
    QJsonObject read(const QString& tool, const QJsonObject& arguments = {})
    {
        const auto [text, ok] = call(tool, arguments);
        if (!ok)
            qWarning().noquote() << tool << "failed:" << text;
        return ok ? QJsonDocument::fromJson(text.toUtf8()).object() : QJsonObject();
    }

private:
    void send(QJsonObject message)
    {
        message.insert("jsonrpc"_L1, u"2.0"_s);
        process_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    }
    void receive()
    {
        while (process_.canReadLine()) {
            const QJsonObject message = QJsonDocument::fromJson(process_.readLine()).object();
            results_.insert(message["id"_L1].toInt(), message["result"_L1].toObject());
        }
    }

    QProcess process_;
    QHash<int, QJsonObject> results_;
    int lastId_ = 0;
};

// Of what state_read lists.
QJsonObject activeOf(const QJsonValue& list)
{
    for (const QJsonValue& item : list.toArray()) {
        if (item["active"_L1].toBool())
            return item.toObject();
    }
    return {};
}

} // namespace

class AiAccessTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        instance_ = std::make_unique<RunningInstance>(directory_->path());
        QCOMPARE(instance_->start({}), RunningInstance::Start::First);
        windows_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        workspace_->setContentFactory(quickPlaceholderFactory(*windows_, QuickWorkspace::engine()));
        AiAccess::declareSettings(windows_->settings());
        access_ = std::make_unique<AiAccess>(windows_->settings());
        addWindowTools(*access_, *windows_, *workspace_);
        window_ = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
        tab_ = windows_->addTab(window_, {.title = u"一"_s, .contentType = u"note"_s});
    }
    void cleanup()
    {
        access_.reset();
        workspace_.reset();
        windows_.reset();
        instance_.reset();
    }

    void letsNobodyInUnasked()
    {
        AiProgram program(directory_->path());
        const auto [text, ok] = program.call(u"state_read"_s);
        QVERIFY(!ok);
        QVERIFY2(text.contains("settings"_L1), qPrintable(text));
    }

    void saysThatMuxoraIsNotRunning()
    {
        QTemporaryDir other;
        AiProgram program(other.path());
        const auto [text, ok] = program.call(u"state_read"_s);
        QVERIFY(!ok);
        QVERIFY2(text.contains("app_start"_L1), qPrintable(text));
    }

    void onlyLooksWhenThatIsAllowed()
    {
        allow(u"read"_s);
        AiProgram program(directory_->path());
        QVERIFY(!program.read(u"state_read"_s).isEmpty());
        QVERIFY(!program.call(u"command_run"_s, {{u"command"_s, u"pane.split.right"_s}}).second);
        QCOMPARE(windows_->model().panes(tab_).size(), 1);
    }

    // Also for those that are connected already.
    void stopsWhenTheUserForbidsIt()
    {
        allow(u"full"_s);
        AiProgram program(directory_->path());
        QVERIFY(program.call(u"state_read"_s).second);
        allow(u"off"_s);
        QVERIFY(!program.call(u"state_read"_s).second);
        allow(u"full"_s);
        QVERIFY(program.call(u"state_read"_s).second);
    }

    void showsWhatIsOpen()
    {
        allow(u"read"_s);
        const TabId second = windows_->addTab(window_, {.title = u"two"_s, .contentType = u"note"_s});
        const PaneId pane = windows_->model().panes(tab_).first();
        AiProgram program(directory_->path(), pane);
        const QJsonObject state = program.read(u"state_read"_s);
        const QJsonObject group = activeOf(activeOf(state["windows"_L1])["groups"_L1]);
        const QJsonArray tabs = group["tabs"_L1].toArray();
        QCOMPARE(tabs.size(), 2);
        QCOMPARE(tabs[0]["title"_L1].toString(), u"一"_s);
        QCOMPARE(activeOf(tabs)["title"_L1].toString(), windows_->model().tab(second)->title);
        QCOMPARE(tabs[0]["panes"_L1][0]["id"_L1], state["here"_L1]);
    }

    void runsACommandWhereItIsTold()
    {
        allow(u"full"_s);
        const TabId second = windows_->addTab(window_, {.title = u"two"_s, .contentType = u"note"_s});
        AiProgram program(directory_->path());
        const QJsonObject state = program.read(u"state_read"_s);
        const QString first = activeOf(activeOf(state["windows"_L1])["groups"_L1])["tabs"_L1][0]["id"_L1].toString();

        const QJsonArray found = program.read(u"command_list"_s, {{u"query"_s, u"split right pane"_s}, {u"target"_s, first}})["commands"_L1].toArray();
        QCOMPARE(found.size(), 1);
        QVERIFY(found[0]["available"_L1].toBool());
        QVERIFY(program.call(u"command_run"_s, {{u"command"_s, found[0]["id"_L1]}, {u"target"_s, first}}).second);
        QCOMPARE(windows_->model().panes(tab_).size(), 2);
        QCOMPARE(windows_->model().panes(second).size(), 1);
    }

    // The terminal it runs in, not the one the user has gone to since.
    void meansItsOwnPlaceByDefault()
    {
        allow(u"full"_s);
        const TabId second = windows_->addTab(window_, {.title = u"two"_s, .contentType = u"note"_s});
        AiProgram program(directory_->path(), windows_->model().panes(tab_).first());
        QVERIFY(program.call(u"command_run"_s, {{u"command"_s, u"pane.split.right"_s}}).second);
        QCOMPARE(windows_->model().panes(tab_).size(), 2);
        QCOMPARE(windows_->model().panes(second).size(), 1);
    }

    void explainsWhatCannotBeDone_data()
    {
        QTest::addColumn<QJsonObject>("arguments");
        QTest::addColumn<QString>("named");
        QTest::newRow("unknown command") << QJsonObject{{u"command"_s, u"no.such"_s}} << u"no.such"_s;
        QTest::newRow("gone") << QJsonObject{{u"command"_s, u"pane.split.right"_s}, {u"target"_s, u"ffffffffff"_s}} << u"ffffffffff"_s;
        QTest::newRow("wrong argument") << QJsonObject{{u"command"_s, u"pane.split.right"_s}, {u"where"_s, u"a"_s}} << u"where"_s;
    }
    void explainsWhatCannotBeDone()
    {
        QFETCH(QJsonObject, arguments);
        QFETCH(QString, named);
        allow(u"full"_s);
        AiProgram program(directory_->path());
        const auto [text, ok] = program.call(u"command_run"_s, arguments);
        QVERIFY(!ok);
        QVERIFY2(text.contains(named), qPrintable(text));
    }

    void servesSeveralAtOnce()
    {
        allow(u"full"_s);
        AiProgram one(directory_->path());
        AiProgram other(directory_->path());
        QVERIFY(one.call(u"state_read"_s).second);
        QVERIFY(other.call(u"state_read"_s).second);
        QVERIFY(one.call(u"state_read"_s).second);
    }

private:
    void allow(const QString& what) { QVERIFY(windows_->settings().setValue(u"ai.access"_s, what)); }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<RunningInstance> instance_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<AiAccess> access_;
    WindowId window_;
    TabId tab_;
};

QTEST_MAIN(AiAccessTest)
#include "ai_access_test.moc"
