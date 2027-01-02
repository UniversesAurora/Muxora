#include "ai_access.hpp"
#include "ai_program.hpp"
#include "ai_script_tools.hpp"
#include "ai_setting_tools.hpp"
#include "ai_window_tools.hpp"
#include "mcp/tool_catalog.hpp"
#include "page_items.hpp"
#include "running_instance.hpp"

#include "workspace_host/quick_placeholder.hpp"

#include <window_system/interface_appearance.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system_lua/script_host.hpp>

#include <QLocalSocket>
#include <QTemporaryDir>

using namespace muxora;
using namespace window_system;

class AiSettingsTest : public QObject {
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
        scripts_ = std::make_unique<window_system_lua::ScriptHost>(windows_.get());
        AiAccess::declareSettings(windows_->settings());
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"full"_s));
        access_ = std::make_unique<AiAccess>(*windows_, *workspace_);
        addWindowTools(*access_, *windows_, *workspace_);
        addSettingTools(*access_, *windows_);
        addScriptTools(*access_, *windows_, *scripts_);
        window_ = windows_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
        windows_->addTab(window_, {.title = u"one"_s, .contentType = u"note"_s});
        program_ = std::make_unique<AiProgram>(directory_->path());
    }
    void cleanup()
    {
        program_.reset();
        access_.reset();
        scripts_.reset();
        workspace_.reset();
        windows_.reset();
        instance_.reset();
    }

    void findsAndChangesASetting()
    {
        const QJsonValue found = program_->read(u"setting_read"_s, {{u"query"_s, u"tabs multiline"_s}})["settings"_L1][0];
        QCOMPARE(found["id"_L1].toString(), u"tabs.multiline"_s);
        const bool before = found["value"_L1].toBool();
        QCOMPARE(windows_->tabAppearance().multiline, before);

        const auto write = [&](const QJsonValue& value) { return program_->read(u"setting_write"_s, {{u"values"_s, QJsonObject{{u"tabs.multiline"_s, value}}}}); };
        QCOMPARE(write(!before)["values"_L1]["tabs.multiline"_L1].toBool(), !before);
        QCOMPARE(windows_->tabAppearance().multiline, !before);
        write(QJsonValue::Null);
        QCOMPARE(windows_->tabAppearance().multiline, TabAppearance().multiline);
    }

    // Which is not kept where the others are.
    void changesTheInterfaceFont()
    {
        InterfaceAppearanceController look;
        QVERIFY(program_->call(u"setting_write"_s, {{u"values"_s, QJsonObject{{u"workbench.fontSize"_s, 15}}}}).second);
        QCOMPARE(look.appearance().fontSize, 15);
        const QJsonValue found = program_->read(u"setting_read"_s, {{u"query"_s, u"workbench.fontSize"_s}})["settings"_L1][0];
        QCOMPARE(found["value"_L1].toInt(), 15);
        QCOMPARE(found["maximum"_L1].toInt(), InterfaceAppearance::maximumFontSize);
    }

    void changesNothingWhenOneIsWrong_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QJsonValue>("value");
        QTest::newRow("unknown") << u"no.such"_s << QJsonValue(1);
        QTest::newRow("type") << u"tabs.showNumbers"_s << QJsonValue(u"yes"_s);
        QTest::newRow("range") << u"tabs.minimumTabWidth"_s << QJsonValue(-5);
    }
    void changesNothingWhenOneIsWrong()
    {
        QFETCH(QString, id);
        QFETCH(QJsonValue, value);
        const bool before = windows_->tabAppearance().multiline;
        const auto [text, ok] = program_->call(u"setting_write"_s, {{u"values"_s, QJsonObject{{u"tabs.multiline"_s, !before}, {id, value}}}});
        QVERIFY(!ok);
        QVERIFY2(text.contains(id), qPrintable(text));
        QCOMPARE(windows_->tabAppearance().multiline, before);
    }

    // It has full control, that over its own access too, and is told so before
    // the connection ends.
    void turnsItselfOff()
    {
        const auto [text, ok] = program_->call(u"setting_write"_s, {{u"values"_s, QJsonObject{{u"ai.access"_s, u"off"_s}}}});
        QVERIFY2(ok, qPrintable(text));
        QCOMPARE(windows_->settings().value(u"ai.access"_s), QJsonValue(u"off"_s));
        QVERIFY(!program_->call(u"setting_read"_s).second);
    }

    void asksBeforeItAllowsItselfMore()
    {
        QVERIFY(windows_->settings().setValue(u"ai.access"_s, u"limited"_s));
        QVERIFY(windows_->settings().setValue(u"ai.changeSettings"_s, u"always"_s));
        const auto write = [&](const QString& id, const QJsonValue& value) { return program_->start(u"setting_write"_s, {{u"values"_s, QJsonObject{{id, value}}}}); };
        QVERIFY(program_->reply(write(u"tabs.multiline"_s, !windows_->tabAppearance().multiline)).ok);

        const int more = write(u"ai.useTerminals"_s, u"always"_s);
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogNamed(u"AiRequest"_s)));
        clickItem(itemNamed(dialog->contentItem(), u"DialogCancel"_s));
        QVERIFY(!program_->reply(more).ok);
        QCOMPARE(windows_->settings().value(u"ai.useTerminals"_s), QJsonValue(u"ask"_s));
    }

    void staysOffForWhatHasBeenSentAlready()
    {
        // Straight to Muxora, which keeps to the order; muxora-mcp passes calls on side by side.
        QLocalSocket program;
        program.connectToServer(aiPipeName(QCoreApplication::applicationPid()));
        QVERIFY(program.waitForConnected());
        const auto call = [](int id, const QString& access) {
            const QJsonObject arguments{{u"values"_s, QJsonObject{{u"ai.access"_s, access}}}};
            return QJsonDocument(QJsonObject{{u"id"_s, id}, {u"tool"_s, u"setting_write"_s}, {u"arguments"_s, arguments}}).toJson(QJsonDocument::Compact) + '\n';
        };
        program.write(call(1, u"off"_s) + call(2, u"full"_s));
        QList<bool> failed;
        QVERIFY(QTest::qWaitFor([&] {
            while (program.canReadLine())
                failed << QJsonDocument::fromJson(program.readLine()).object()["isError"_L1].toBool();
            return failed.size() == 2;
        }));
        QCOMPARE(failed, (QList<bool>{false, true}));
        QCOMPARE(windows_->settings().value(u"ai.access"_s), QJsonValue(u"off"_s));
    }

    void runsAScript()
    {
        const auto reply = program_->ask(u"lua_run"_s, {{u"code"_s, u"print('looking'); return #muxora.windows.list(), {a=1}"_s}});
        QVERIFY2(reply.ok, qPrintable(reply.texts.join(u'\n')));
        QCOMPARE(reply.facts()["returned"_L1].toArray(), (QJsonArray{1, QJsonObject{{u"a"_s, 1}}}));
        QCOMPARE(reply.text(), u"looking"_s);
    }

    void tellsWhereAScriptFailed()
    {
        const auto [text, ok] = program_->call(u"lua_run"_s, {{u"code"_s, u"print('before')\nerror('broken')"_s}});
        QVERIFY(!ok);
        QVERIFY2(text.contains("2: broken"_L1) && text.contains("before"_L1), qPrintable(text));
    }

    void explainsTheApi()
    {
        QVERIFY(program_->call(u"lua_run"_s, {{u"help"_s, u""_s}}).first.contains("muxora.settings.update("_L1));
        const QString found = program_->call(u"lua_run"_s, {{u"help"_s, u"settings.update"_s}}).first;
        QVERIFY2(found.contains("---@param"_L1) && !found.contains("muxora.windows.list"_L1), qPrintable(found));
    }

    void showsAWindowAndAPane()
    {
        const auto picture = [&](const QString& part) { return program_->ask(u"screenshot"_s, {{u"part"_s, part}}).picture; };
        const QImage window = picture(u"window"_s), pane = picture(u"pane"_s);
        QVERIFY(!window.isNull());
        QVERIFY(!pane.isNull() && pane.height() < window.height());
    }

private:
    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<RunningInstance> instance_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<window_system_lua::ScriptHost> scripts_;
    std::unique_ptr<AiAccess> access_;
    std::unique_ptr<AiProgram> program_;
    WindowId window_;
};

QTEST_MAIN(AiSettingsTest)
#include "ai_settings_test.moc"
