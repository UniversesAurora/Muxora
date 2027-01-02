#include "ai_access.hpp"
#include "ai_program.hpp"
#include "ai_targets.hpp"
#include "ai_window_tools.hpp"
#include "page_items.hpp"
#include "running_instance.hpp"

#include "workspace_host/quick_placeholder.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

namespace {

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
        access_ = std::make_unique<AiAccess>(*windows_, *workspace_);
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

    void keepsToWhatEachPermissionAllows()
    {
        allow(u"limited"_s);
        set(u"ai.control"_s, u"never"_s);
        set(u"ai.seeWindows"_s, u"always"_s);
        AiProgram program(directory_->path());
        const QJsonObject split{{u"command"_s, u"pane.split.right"_s}};
        QVERIFY(!program.read(u"state_read"_s).isEmpty());
        QVERIFY(program.call(u"screenshot"_s).second);
        QVERIFY(program.call(u"command_run"_s, split).first.contains("does not allow"_L1));
        QCOMPARE(windows_->model().panes(tab_).size(), 1);

        set(u"ai.control"_s, u"always"_s);
        set(u"ai.seeWindows"_s, u"never"_s);
        QVERIFY(program.call(u"command_run"_s, split).second);
        QVERIFY(!program.call(u"screenshot"_s).second);

        allow(u"full"_s); // Whatever the permissions are.
        QVERIFY(program.call(u"screenshot"_s).second);
    }

    void forgetsWhatWasAllowedWhenTheUserChangesThePermissions()
    {
        allow(u"limited"_s);
        AiProgram program(directory_->path());
        const QJsonObject rename{{u"command"_s, u"group.rename"_s}, {u"arguments"_s, QJsonObject{{u"name"_s, u"new"_s}}}};
        const int first = program.start(u"command_run"_s, rename);
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogNamed(u"AiRequest"_s)));
        clickItem(itemNamed(dialog->contentItem(), u"DialogDiscard"_s));
        QVERIFY(program.reply(first).ok);
        QTRY_VERIFY(!dialogNamed(u"AiRequest"_s));
        QVERIFY(program.call(u"command_run"_s, rename).second);

        set(u"ai.control"_s, u"never"_s);
        set(u"ai.control"_s, u"ask"_s);
        program.start(u"command_run"_s, rename);
        QTRY_VERIFY(dialogNamed(u"AiRequest"_s));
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

    void nothingIsPossibleWhileMuxoraIsLocked()
    {
        allow(u"full"_s);
        AiProgram program(directory_->path());
        QVERIFY(program.call(u"state_read"_s).second);
        access_->setLocked(true);
        QVERIFY(program.call(u"state_read"_s).first.contains("locked"_L1));
        access_->setLocked(false);
        QVERIFY(program.call(u"state_read"_s).second);
    }

    void showsWhatIsOpen()
    {
        allow(u"limited"_s);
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

    void tellsWhetherSomethingIsOn()
    {
        allow(u"full"_s);
        AiProgram program(directory_->path());
        const auto on = [&] { return program.read(u"command_list"_s, {{u"query"_s, u"statusBar.toggle"_s}})["commands"_L1][0]["on"_L1].toBool(); };
        const bool before = on();
        QVERIFY(program.call(u"command_run"_s, {{u"command"_s, u"window.statusBar.toggle"_s}}).second);
        QCOMPARE(on(), !before);
    }

    void findsCommandsByMostOfTheWords()
    {
        allow(u"limited"_s);
        AiProgram program(directory_->path());
        const QJsonObject found = program.read(u"command_list"_s, {{u"query"_s, u"tab.close nonsense"_s}});
        QVERIFY(!found["note"_L1].toString().isEmpty());
        QVERIFY(std::ranges::any_of(found["commands"_L1].toArray(), [](const QJsonValue& one) { return one["id"_L1] == "workspace.closeTab"_L1; }));
        QVERIFY(program.read(u"command_list"_s, {{u"query"_s, u"nonsense"_s}})["commands"_L1].toArray().isEmpty());
    }

    void saysThatTheUserIsAsked()
    {
        allow(u"full"_s);
        AiProgram program(directory_->path());
        const QJsonObject rename{{u"command"_s, u"group.rename"_s}};
        QVERIFY(program.read(u"command_run"_s, rename).contains("asks_user"_L1));
        const QJsonObject done{{u"command"_s, u"group.rename"_s}, {u"arguments"_s, QJsonObject{{u"name"_s, u"servers"_s}}}};
        QVERIFY(!program.read(u"command_run"_s, done).contains("asks_user"_L1));
    }

    // With ids as state_read gives them.
    void givesCommandsTheirArguments()
    {
        allow(u"full"_s);
        const TabId second = windows_->addTab(window_, {.title = u"two"_s, .contentType = u"note"_s});
        AiProgram program(directory_->path());
        const QJsonArray tabs = activeOf(activeOf(program.read(u"state_read"_s)["windows"_L1])["groups"_L1])["tabs"_L1].toArray();
        const QJsonValue found = program.read(u"command_list"_s, {{u"query"_s, u"pane.moveToTab"_s}})["commands"_L1][0];
        QCOMPARE(found["id"_L1].toString(), u"pane.moveToTab"_s);
        const QJsonArray arguments = found["arguments"_L1].toArray();
        QVERIFY(std::ranges::any_of(arguments, [](const QJsonValue& one) { return one["name"_L1] == "targetTab"_L1 && one["type"_L1] == "string"_L1; }));
        QVERIFY(program.call(u"command_run"_s, {{u"command"_s, found["id"_L1]}, {u"target"_s, tabs[0]["id"_L1]},
                                                {u"arguments"_s, QJsonObject{{u"targetTab"_s, tabs[1]["id"_L1]}, {u"placement"_s, 2}}}}).second);
        QCOMPARE(windows_->model().panes(second).size(), 2);

        // Also in a list, and in the steps of several commands.
        const TabId third = windows_->addTab(window_, {.title = u"three"_s, .contentType = u"note"_s});
        const QJsonObject folder{{u"tabs"_s, QJsonArray{tabs[1]["id"_L1], shortId(third)}}, {u"name"_s, u"both"_s}};
        QVERIFY(program.call(u"command_run"_s, {{u"command"_s, u"runCommands"_s}, {u"arguments"_s, QJsonObject{
            {u"commands"_s, QJsonArray{QJsonObject{{u"command"_s, u"tabFolder.new"_s}, {u"args"_s, folder}}}}}}}).second);
        QVERIFY(!windows_->model().tab(second)->folder.isNull());
        QCOMPARE(windows_->model().tab(second)->folder, windows_->model().tab(third)->folder);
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
        const auto place = [](const QJsonObject& arguments) {
            return QJsonObject{{u"command"_s, u"presentation.setCentralPlacement"_s}, {u"arguments"_s, arguments}};
        };
        QTest::newRow("argument the command does not have") << place({{u"position"_s, u"top"_s}, {u"side"_s, 1}}) << u"side"_s;
        QTest::newRow("argument of another type") << place({{u"position"_s, 1}}) << u"position"_s;
        QTest::newRow("value that is not offered") << place({{u"position"_s, u"middle"_s}}) << u"bottom"_s;
        QTest::newRow("argument left out") << place({}) << u"position"_s;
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

    void asksBeforeItActs()
    {
        allow(u"limited"_s);
        AiProgram program(directory_->path());
        const auto rename = [&](const QString& name) {
            return program.start(u"command_run"_s, {{u"command"_s, u"group.rename"_s}, {u"arguments"_s, QJsonObject{{u"name"_s, name}}}});
        };
        const auto name = [&] { return windows_->model().group(windows_->context().group)->name; };

        const int refused = rename(u"no"_s);
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogNamed(u"AiRequest"_s)));
        // What the user types somewhere else just then is no answer.
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        QTest::keyClick(dialog, Qt::Key_Return);
        QVERIFY(!program.hasReply(refused));
        clickItem(itemNamed(dialog->contentItem(), u"DialogCancel"_s));
        const auto reply = program.reply(refused);
        QVERIFY(!reply.ok && reply.texts.first().contains("does not allow"_L1));
        QCOMPARE(name(), QString());

        const int once = rename(u"once"_s);
        QTRY_VERIFY((dialog = dialogNamed(u"AiRequest"_s)));
        clickItem(itemNamed(dialog->contentItem(), u"DialogAccept"_s));
        QVERIFY(program.reply(once).ok);
        QCOMPARE(name(), u"once"_s);

        const int always = rename(u"always"_s);
        QTRY_VERIFY((dialog = dialogNamed(u"AiRequest"_s)));
        clickItem(itemNamed(dialog->contentItem(), u"DialogDiscard"_s));
        QVERIFY(program.reply(always).ok);
        QVERIFY(program.reply(rename(u"again"_s)).ok);
        QCOMPARE(name(), u"again"_s);
    }

    void asksNoLongerWhenNobodyWaits()
    {
        allow(u"limited"_s);
        {
            AiProgram program(directory_->path());
            program.start(u"command_run"_s, {{u"command"_s, u"group.rename"_s}, {u"arguments"_s, QJsonObject{{u"name"_s, u"late"_s}}}});
            QTRY_VERIFY(dialogNamed(u"AiRequest"_s));
        }
        QTRY_VERIFY(!dialogNamed(u"AiRequest"_s));
    }

    void stopsWhenTheUserPauses()
    {
        allow(u"limited"_s);
        AiProgram program(directory_->path());
        const QJsonObject rename{{u"command"_s, u"group.rename"_s}, {u"arguments"_s, QJsonObject{{u"name"_s, u"new"_s}}}};
        const int waiting = program.start(u"command_run"_s, rename);
        QTRY_VERIFY(dialogNamed(u"AiRequest"_s));
        QVERIFY(windows_->execute(u"ai.pause"_s));
        QVERIFY(program.reply(waiting).texts.first().contains("paused"_L1));
        QTRY_VERIFY(!dialogNamed(u"AiRequest"_s));

        allow(u"full"_s);
        QVERIFY(program.call(u"command_run"_s, rename).first.contains("paused"_L1));
        QVERIFY(program.call(u"state_read"_s).second);
        QVERIFY(windows_->execute(u"ai.pause"_s));
        QVERIFY(program.call(u"command_run"_s, rename).second);
    }

    void letsAnAiProgramPauseItself()
    {
        allow(u"full"_s);
        AiProgram program(directory_->path());
        const QJsonObject pause{{u"command"_s, u"ai.pause"_s}};
        QVERIFY(program.call(u"command_run"_s, pause).second);
        QVERIFY(program.call(u"command_run"_s, pause).first.contains("paused"_L1));
    }

    void doesWhatWasAllowedWhereItWas()
    {
        allow(u"limited"_s);
        AiProgram program(directory_->path());
        const int call = program.start(u"command_run"_s, {{u"command"_s, u"workspace.closeTab"_s}});
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogNamed(u"AiRequest"_s)));
        const TabId other = windows_->addTab(window_, {.title = u"二"_s, .contentType = u"note"_s});
        QCOMPARE(windows_->context().tab, other);
        clickItem(itemNamed(dialog->contentItem(), u"DialogAccept"_s));
        QVERIFY(program.reply(call).ok);
        QCOMPARE(windows_->model().tabs().keys(), QList{other});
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
    void allow(const QString& what) { set(u"ai.access"_s, what); }
    void set(const QString& id, const QString& value) { QVERIFY(windows_->settings().setValue(id, value)); }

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
