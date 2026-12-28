// SPDX-License-Identifier: MIT
#include "scripting_setup.hpp"
#include "user_preferences.hpp"

#include "terminal/terminal_pane.hpp"
#include "workspace_host/quick_placeholder.hpp"
#ifdef Q_OS_WIN
#include "platform/windows/conpty_transport.hpp"
#endif

#include <lua_runtime/script_runtime.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system_lua/script_host.hpp>

#include <QHash>
#include <QQuickItem>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTestEventLoop>
#include <QThreadPool>
#include <mutex>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
using namespace muxora;
using namespace window_system;

namespace {

struct FakeEndpoint {
    std::mutex mutex;
    QByteArray sentToProgram;
    TerminalTransport::Callbacks callbacks;
    TerminalPane *pane = nullptr;
    TerminalTransport::Protocol protocol = TerminalTransport::Protocol::Local;

    void feedOutput(QByteArrayView bytes)
    {
        TerminalTransport::Callbacks current;
        {
            const std::lock_guard lock(mutex);
            current = callbacks;
        }
        if (current.received)
            current.received(bytes);
    }

    void endProgram(const TransportEnd &end)
    {
        TerminalTransport::Callbacks current;
        {
            const std::lock_guard lock(mutex);
            current = callbacks;
        }
        if (current.ended)
            current.ended(end);
    }

    QByteArray sent()
    {
        const std::lock_guard lock(mutex);
        return sentToProgram;
    }

    QByteArray takeSent()
    {
        const std::lock_guard lock(mutex);
        return std::exchange(sentToProgram, {});
    }
};

class FakeTransport final : public TerminalTransport {
public:
    explicit FakeTransport(std::shared_ptr<FakeEndpoint> endpoint)
        : endpoint_(std::move(endpoint))
    {
    }
    Protocol protocol() const override { return endpoint_->protocol; }
    bool write(QByteArrayView bytes) override
    {
        const std::lock_guard lock(endpoint_->mutex);
        endpoint_->sentToProgram += bytes;
        return true;
    }
    void resize(const terminal_core::Size &) override {}
    void close() override {}

private:
    std::shared_ptr<FakeEndpoint> endpoint_;
};

QString uuidText(const QUuid &id)
{
    return id.toString(QUuid::WithoutBraces);
}

} // namespace

class TerminalApiTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        tempDir_ = std::make_unique<QTemporaryDir>();
        QVERIFY(tempDir_->isValid());
        endpoints_.clear();
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        preferences_ = std::make_unique<UserPreferences>(tempDir_->filePath(u"User"_s));
        scripting_ = std::make_unique<AppScriptingSetup>(manager_.get(), *preferences_);
        scripting_->setWorkspace(workspace_.get());

        auto placeholder = quickPlaceholderFactory(*manager_, QuickWorkspace::engine());
        workspace_->setContentFactory([this, placeholder](const TabOptions &tab, PaneId paneId) -> QQuickItem * {
#ifdef Q_OS_WIN
            if (tab.contentType == u"terminal.local"_s && tab.state.value(u"conpty"_s).toBool()) {
                terminal_core::Options options;
                options.resizeRevealsHistory = false;
                const QString workingDir = tempDir_->path();
                auto *pane = new TerminalPane(std::make_unique<TerminalSession>(
                    options, [workingDir](const terminal_core::Size &size, TerminalTransport::Callbacks callbacks,
                                          QString *error) {
                        LocalProgram program;
                        program.commandLine = u'"' + QStringLiteral(TERMINAL_CHILD_PATH) + u'"';
                        program.workingDirectory = workingDir;
                        return ConptyTransport::start(program, size, std::move(callbacks), error);
                    }));
                TerminalBehavior behavior = pane->behavior();
                behavior.closeOnExit = TerminalBehavior::Close::Never;
                pane->setBehavior(behavior);
                return pane;
            }
#endif
            if (tab.contentType.startsWith(u"terminal."_s)) {
                auto endpoint = std::make_shared<FakeEndpoint>();
                endpoint->protocol = protocol_;
                endpoints_.insert(paneId, endpoint);
                auto *pane = new TerminalPane(std::make_unique<TerminalSession>(
                    terminal_core::Options(),
                    [endpoint](const terminal_core::Size &, TerminalTransport::Callbacks callbacks, QString *) {
                        {
                            const std::lock_guard lock(endpoint->mutex);
                            endpoint->callbacks = callbacks;
                        }
                        if (callbacks.opened)
                            callbacks.opened();
                        return std::make_unique<FakeTransport>(endpoint);
                    }));
                TerminalBehavior behavior = pane->behavior();
                behavior.closeOnExit = TerminalBehavior::Close::Never;
                pane->setBehavior(behavior);
                endpoint->pane = pane;
                return pane;
            }
            return placeholder(tab, paneId);
        });

        QSignalSpy initialized(scripting_.get(), &AppScriptingSetup::initialized);
        scripting_->start();
        QTRY_COMPARE(initialized.size(), 1);
        window_ = manager_->createWindow(WindowKind::Workbench, {u"Workbench"_s, QSize(900, 600)});
    }

    void cleanup()
    {
        scripting_.reset();
        preferences_.reset();
        workspace_.reset();
        manager_.reset();
        endpoints_.clear();
        tempDir_.reset();
    }

    void locatesCurrentAndUnshownTerminals()
    {
        const TabId firstTab = manager_->addTab(window_, {u"Primary"_s, u"terminal.local"_s});
        const PaneId firstPane = manager_->model().tab(firstTab)->activePane;
        QTRY_VERIFY(endpoints_.value(firstPane) && endpoints_.value(firstPane)->pane->started());

        // Put a second terminal in a collapsed folder without activating it, so it
        // has never been shown on screen.
        const GroupId group = manager_->model().groupForTab(firstTab);
        const TabId hiddenTab = manager_->addTab(window_, {u"Background"_s, u"terminal.ssh"_s}, group);
        const PaneId hiddenPane = manager_->model().tab(hiddenTab)->activePane;
        QVERIFY(manager_->activateTab(firstTab));
        const FolderId folder = manager_->createTabFolder({hiddenTab}, u"Back"_s);
        QVERIFY(!folder.isNull());
        TabFolderRecord folded = *manager_->model().folder(folder);
        folded.collapsed = true;
        QVERIFY(manager_->updateTabFolder(folded));

        // Force creation of a fresh unshown tab while firstTab remains active by
        // adding a placeholder tab and reactivating firstTab.
        const TabId notesTab = manager_->addTab(window_, {u"Notes"_s, u"notes"_s}, group);
        QVERIFY(!notesTab.isNull());
        QVERIFY(manager_->activateTab(firstTab));

        const TabId unshownTab = [&] {
            // Add a tab and immediately switch back before the event loop lays it out.
            const TabId tab = manager_->addTab(window_, {u"Unshown"_s, u"terminal.local"_s}, group);
            manager_->activateTab(firstTab);
            return tab;
        }();
        const PaneId unshownPane = manager_->model().tab(unshownTab)->activePane;
        QCoreApplication::sendPostedEvents(workspace_.get(), QEvent::MetaCall);
        auto unshownEndpoint = endpoints_.value(unshownPane);
        QVERIFY(unshownEndpoint && unshownEndpoint->pane);
        QVERIFY(!unshownEndpoint->pane->started());
        QVERIFY(unshownEndpoint->pane->parentItem() == nullptr);
        unshownEndpoint->pane->session().terminal()->write("unshown line\r\n");

        const auto listed = evalLua(QStringLiteral(R"lua(
            local list = muxora.terminal.list()
            local byPane = {}
            for _, item in ipairs(list) do byPane[item.pane] = item end
            local unshownText = muxora.terminal.text(%1, { from = 0, to = 1 })
            local size = muxora.terminal.size(%1)
            muxora.terminal.send(%1, 'wake')
            return {
              count = #list,
              current = muxora.terminal.current(),
              firstType = byPane[%2].type,
              hiddenType = byPane[%3].type,
              unshownStatusBefore = byPane[%1].status,
              unshownFirstLine = unshownText[1],
              unshownCols = size.cols,
              unshownStatusAfter = (function()
                for _, item in ipairs(muxora.terminal.list()) do
                  if item.pane == %1 then return item.status end
                end
              end)(),
            }
        )lua")
                                        .arg(luaQuote(uuidText(unshownPane)), luaQuote(uuidText(firstPane)),
                                             luaQuote(uuidText(hiddenPane))));
        QVERIFY2(listed.ok, qPrintable(listed.error));
        const QVariantMap map = listed.values.value(0).toMap();
        QCOMPARE(map.value(u"count"_s).toInt(), 3);
        QCOMPARE(map.value(u"current"_s).toString(), uuidText(firstPane));
        QCOMPARE(map.value(u"firstType"_s).toString(), u"local"_s);
        QCOMPARE(map.value(u"hiddenType"_s).toString(), u"ssh"_s);
        QCOMPARE(map.value(u"unshownStatusBefore"_s).toString(), u"disconnected"_s);
        QCOMPARE(map.value(u"unshownFirstLine"_s).toString(), u"unshown line"_s);
        QVERIFY(map.value(u"unshownCols"_s).toInt() > 0);
        QCOMPARE(map.value(u"unshownStatusAfter"_s).toString(), u"connected"_s);
        QCOMPARE(unshownEndpoint->takeSent(), QByteArray("wake"));

        // When a non-terminal tab is active, terminal.current() returns nil.
        QVERIFY(manager_->activateTab(notesTab));
        const auto nonTerminalCurrent = evalLua(u"return muxora.terminal.current() == nil"_s);
        QVERIFY2(nonTerminalCurrent.ok, qPrintable(nonTerminalCurrent.error));
        QCOMPARE(nonTerminalCurrent.values.value(0).toBool(), true);
    }

#ifdef Q_OS_WIN
    void executesAndReadsLocalConptyTerminal()
    {
        TabOptions options{u"Local"_s, u"terminal.local"_s};
        options.state.insert(u"conpty"_s, true);
        const TabId tab = manager_->addTab(window_, options);
        const PaneId paneId = manager_->model().tab(tab)->activePane;

        const auto run = evalLua(QStringLiteral(R"lua(
            local pane = %1
            muxora.terminal.on_exit(pane, function(ev)
              _G.conptyExitCode = ev.exit_code
            end)
            local ready = muxora.terminal.expect(pane, '^ready$', 10000)
            assert(ready == 'ready', 'expected ready banner')

            muxora.terminal.send(pane, 'print 120')
            muxora.terminal.send_keys(pane, 'enter')
            local done = muxora.terminal.expect(pane, '^printed$', 10000)
            assert(done == 'printed', 'expected printed marker')

            local sizeBefore = muxora.terminal.size(pane)
            local historySlice = muxora.terminal.text(pane, { from = -sizeBefore.history, to = -1 })
            local found = muxora.terminal.find(pane, 'line 0')
            local screenBeforeClear = muxora.terminal.screen(pane)

            muxora.terminal.scroll(pane, -3)
            muxora.terminal.clear(pane)
            local sizeAfterClear = muxora.terminal.size(pane)
            local screenAfterClear = muxora.terminal.screen(pane)
            muxora.terminal.send(pane, 'print 1')
            muxora.terminal.send_keys(pane, 'enter')
            assert(muxora.terminal.expect(pane, '^printed$', 10000))
            local printedAgain = muxora.terminal.find(pane, '^printed$', { regex = true })

            muxora.terminal.paste(pane, 'exit 7\r')
            return {
              hadHistory = sizeBefore.history > 0,
              historyNonEmpty = #historySlice > 0,
              foundCount = #found,
              hadPrintedOnScreen = screenBeforeClear:find('printed', 1, true) ~= nil,
              clearedHistory = sizeAfterClear.history,
              clearedScreenTrimmed = screenAfterClear:gsub('%s+', ''),
              printedAgainRow = printedAgain[1].row,
            }
        )lua")
                                     .arg(luaQuote(uuidText(paneId))));
        QVERIFY2(run.ok, qPrintable(run.error));
        const QVariantMap result = run.values.value(0).toMap();
        QCOMPARE(result.value(u"hadHistory"_s).toBool(), true);
        QCOMPARE(result.value(u"historyNonEmpty"_s).toBool(), true);
        QVERIFY(result.value(u"foundCount"_s).toInt() >= 1);
        QCOMPARE(result.value(u"hadPrintedOnScreen"_s).toBool(), true);
        QCOMPARE(result.value(u"clearedHistory"_s).toInt(), 0);
        QCOMPARE(result.value(u"clearedScreenTrimmed"_s).toString(), QString());
        // Below the command and its line, and not where the console has it
        // that knows nothing of the clearing.
        QCOMPARE(result.value(u"printedAgainRow"_s).toInt(), 2);

        QTRY_COMPARE(evalLua(u"return _G.conptyExitCode"_s).values.value(0).toInt(), 7);
    }
#endif

    void readsWideAndCombinedCharacters_data()
    {
        QTest::addColumn<QByteArray>("written");
        QTest::addColumn<int>("inspectCol");
        QTest::addColumn<QString>("expectedCellText");
        QTest::addColumn<int>("expectedWidth");
        QTest::addColumn<QString>("expectedLine");
        QTest::addColumn<int>("regionCol");
        QTest::addColumn<int>("regionCols");
        QTest::addColumn<QString>("expectedRegion");

        QTest::newRow("wide head cell")
            << QStringLiteral("a中文b").toUtf8() << 1 << u"中"_s << 2 << u"a中文b"_s << 1 << 4 << u"中文"_s;
        QTest::newRow("wide spacer tail cell returns empty string")
            << QStringLiteral("a中文b").toUtf8() << 2 << QString() << 0 << u"a中文b"_s << 2 << 3 << u"文"_s;
        QTest::newRow("combining acute accent cluster")
            << QStringLiteral("ce\u0301d").toUtf8() << 1 << u"e\u0301"_s << 1 << u"ce\u0301d"_s << 0 << 3
            << u"ce\u0301d"_s;
    }

    void readsWideAndCombinedCharacters()
    {
        QFETCH(QByteArray, written);
        QFETCH(int, inspectCol);
        QFETCH(QString, expectedCellText);
        QFETCH(int, expectedWidth);
        QFETCH(QString, expectedLine);
        QFETCH(int, regionCol);
        QFETCH(int, regionCols);
        QFETCH(QString, expectedRegion);

        const PaneId paneId = openFakeTerminal();
        endpoints_.value(paneId)->feedOutput(written + "\r\n");

        const auto reply = evalLua(QStringLiteral(R"lua(
            local pane = %1
            local c = muxora.terminal.cell(pane, 0, %2)
            local lines = muxora.terminal.text(pane, { from = 0, to = 0 })
            local reg = muxora.terminal.region(pane, { row = 0, col = %3, rows = 1, cols = %4 })
            return { text = c.text, width = c.width, line = lines[1], region = reg }
        )lua")
                                       .arg(luaQuote(uuidText(paneId)))
                                       .arg(inspectCol)
                                       .arg(regionCol)
                                       .arg(regionCols));
        QVERIFY2(reply.ok, qPrintable(reply.error));
        const QVariantMap map = reply.values.value(0).toMap();
        QCOMPARE(map.value(u"text"_s).toString(), expectedCellText);
        QCOMPARE(map.value(u"width"_s).toInt(), expectedWidth);
        QCOMPARE(map.value(u"line"_s).toString(), expectedLine);
        QCOMPARE(map.value(u"region"_s).toString(), expectedRegion);
    }

    void readsCellStylesColorsSelectionAndCursor()
    {
        const PaneId paneId = openFakeTerminal();
        auto endpoint = endpoints_.value(paneId);
        endpoint->feedOutput(
            "D"
            "\x1b[1;3;9;4:3;38;2;18;52;86;48;2;120;90;60;58;2;255;0;128mS\x1b[0m"
            "\x1b]8;;https://example.com/docs\x07L\x1b]8;;\x07"
            "\x1b[?25l");
        endpoint->pane->session().terminal()->access([](terminal_core::Terminal &terminal) {
            terminal.selectAll();
        });

        const auto reply = evalLua(QStringLiteral(R"lua(
            local pane = %1
            local d = muxora.terminal.cell(pane, 0, 0)
            local s = muxora.terminal.cell(pane, 0, 1)
            local l = muxora.terminal.cell(pane, 0, 2)
            local out = muxora.terminal.cell(pane, 999, 0)
            local cur = muxora.terminal.cursor(pane)
            local sel = muxora.terminal.selection(pane)
            return {
              defaultFg = d.fg,
              defaultBg = d.bg,
              styledFg = s.fg,
              styledBg = s.bg,
              styledUlColor = s.underline_color,
              styledUl = s.underline,
              bold = s.bold,
              italic = s.italic,
              strike = s.strikethrough,
              link = l.hyperlink,
              outOfBoundsNil = out == nil,
              cursorRow = cur.row,
              cursorCol = cur.col,
              cursorVisible = cur.visible,
              selection = sel,
            }
        )lua")
                                       .arg(luaQuote(uuidText(paneId))));
        QVERIFY2(reply.ok, qPrintable(reply.error));
        const QVariantMap map = reply.values.value(0).toMap();
        QCOMPARE(map.value(u"defaultFg"_s).toString(), u"foreground"_s);
        QCOMPARE(map.value(u"defaultBg"_s).toString(), u"background"_s);
        QCOMPARE(map.value(u"styledFg"_s).toString(), u"#123456"_s);
        QCOMPARE(map.value(u"styledBg"_s).toString(), u"#785a3c"_s);
        QCOMPARE(map.value(u"styledUlColor"_s).toString(), u"#ff0080"_s);
        QCOMPARE(map.value(u"styledUl"_s).toString(), u"curly"_s);
        QCOMPARE(map.value(u"bold"_s).toBool(), true);
        QCOMPARE(map.value(u"italic"_s).toBool(), true);
        QCOMPARE(map.value(u"strike"_s).toBool(), true);
        QCOMPARE(map.value(u"link"_s).toString(), u"https://example.com/docs"_s);
        QCOMPARE(map.value(u"outOfBoundsNil"_s).toBool(), true);
        QCOMPARE(map.value(u"cursorRow"_s).toInt(), 0);
        QCOMPARE(map.value(u"cursorCol"_s).toInt(), 3);
        QCOMPARE(map.value(u"cursorVisible"_s).toBool(), false);
        QCOMPARE(map.value(u"selection"_s).toString(), u"DSL"_s);
    }

    void findsTextAndRegexAcrossHistory_data()
    {
        QTest::addColumn<QString>("pattern");
        QTest::addColumn<QString>("optionsLua");
        QTest::addColumn<int>("expectedCount");
        QTest::addColumn<QString>("firstText");
        QTest::addColumn<int>("firstSpanCols");

        QTest::newRow("case insensitive literal across history and screen")
            << u"token"_s << u"{}"_s << 2 << u"TOKEN"_s << 5;
        QTest::newRow("case sensitive literal")
            << u"token"_s << u"{ case = true }"_s << 1 << u"token"_s << 5;
        QTest::newRow("regex capture")
            << u"err-[0-9]+"_s << u"{ regex = true }"_s << 1 << u"err-404"_s << 7;
        QTest::newRow("from active screen skips scrollback")
            << u"token"_s << u"{ from = 0 }"_s << 1 << u"token"_s << 5;
        QTest::newRow("wide character span")
            << u"中文"_s << u"{}"_s << 1 << u"中文"_s << 4;
    }

    void findsTextAndRegexAcrossHistory()
    {
        QFETCH(QString, pattern);
        QFETCH(QString, optionsLua);
        QFETCH(int, expectedCount);
        QFETCH(QString, firstText);
        QFETCH(int, firstSpanCols);

        const PaneId paneId = openFakeTerminal();
        auto endpoint = endpoints_.value(paneId);
        QByteArray payload("first TOKEN in history\r\n");
        for (int i = 0; i < 120; ++i)
            payload += "filler\r\n";
        payload += "active token err-404 " + QStringLiteral("中文").toUtf8() + "\r\n";
        endpoint->feedOutput(payload);

        const auto reply = evalLua(QStringLiteral(R"lua(
            local matches = muxora.terminal.find(%1, %2, %3)
            local first = matches[1]
            return {
              count = #matches,
              text = first and first.text or '',
              span = first and (first.end_col - first.col) or 0,
            }
        )lua")
                                       .arg(luaQuote(uuidText(paneId)), luaQuote(pattern), optionsLua));
        QVERIFY2(reply.ok, qPrintable(reply.error));
        const QVariantMap map = reply.values.value(0).toMap();
        QCOMPARE(map.value(u"count"_s).toInt(), expectedCount);
        QCOMPARE(map.value(u"text"_s).toString(), firstText);
        QCOMPARE(map.value(u"span"_s).toInt(), firstSpanCols);
    }

    void encodesSendKeysAndBracketedPaste_data()
    {
        QTest::addColumn<QByteArray>("setupModes");
        QTest::addColumn<QString>("luaCall");
        QTest::addColumn<QByteArray>("expectedBytes");

        QTest::newRow("ctrl+c control byte")
            << QByteArray() << u"muxora.terminal.send_keys(pane, 'ctrl+c')"_s << QByteArray("\x03");
        QTest::newRow("arrow key in normal cursor mode")
            << QByteArray() << u"muxora.terminal.send_keys(pane, 'up')"_s << QByteArray("\x1b[A");
        QTest::newRow("arrow key in application cursor mode")
            << QByteArray("\x1b[?1h") << u"muxora.terminal.send_keys(pane, 'up')"_s << QByteArray("\x1bOA");
        QTest::newRow("sequence array with enter")
            << QByteArray() << u"muxora.terminal.send_keys(pane, { 'a', 'shift+b', 'enter' })"_s << QByteArray("aB\r");
        QTest::newRow("paste without bracketed mode")
            << QByteArray() << u"muxora.terminal.paste(pane, 'line1\\nline2')"_s << QByteArray("line1\rline2"); // As Enter.
        QTest::newRow("paste with bracketed mode active")
            << QByteArray("\x1b[?2004h") << u"muxora.terminal.paste(pane, 'safe')"_s
            << QByteArray("\x1b[200~safe\x1b[201~");
    }

    void encodesSendKeysAndBracketedPaste()
    {
        QFETCH(QByteArray, setupModes);
        QFETCH(QString, luaCall);
        QFETCH(QByteArray, expectedBytes);

        const PaneId paneId = openFakeTerminal();
        auto endpoint = endpoints_.value(paneId);
        if (!setupModes.isEmpty())
            endpoint->feedOutput(setupModes);
        endpoint->takeSent();

        const auto reply = evalLua(QStringLiteral("local pane = %1; return %2")
                                       .arg(luaQuote(uuidText(paneId)), luaCall));
        QVERIFY2(reply.ok, qPrintable(reply.error));
        QCOMPARE(endpoint->takeSent(), expectedBytes);
    }

    void batchesMatchedOutputLines()
    {
        const PaneId paneId = openFakeTerminal();
        auto endpoint = endpoints_.value(paneId);

        const auto subReply = evalLua(QStringLiteral(R"lua(
            _G.batches = {}
            return muxora.terminal.on_output(%1, function(ev)
              _G.batches[#_G.batches + 1] = ev
            end, { pattern = '^ERR:' })
        )lua")
                                          .arg(luaQuote(uuidText(paneId))));
        QVERIFY2(subReply.ok, qPrintable(subReply.error));

        QThreadPool::globalInstance()->start([endpoint] {
            endpoint->feedOutput("INFO: skip 1\r\nERR: one\r\nINFO: skip 2\r\nERR: two\r\nERR: three\r\n");
        });

        QTRY_COMPARE(evalLua(u"return #_G.batches"_s).values.value(0).toInt(), 1);
        const auto check = evalLua(uR"lua(
            local b = _G.batches[1]
            return { count = #b.lines, first = b.lines[1], third = b.lines[3], dropped = b.dropped_batches }
        )lua"_s);
        QVERIFY2(check.ok, qPrintable(check.error));
        const QVariantMap map = check.values.value(0).toMap();
        QCOMPARE(map.value(u"count"_s).toInt(), 3);
        QCOMPARE(map.value(u"first"_s).toString(), u"ERR: one"_s);
        QCOMPARE(map.value(u"third"_s).toString(), u"ERR: three"_s);
        QCOMPARE(map.value(u"dropped"_s).toInt(), 0);
    }

    void mergesOutputForMoreCallbacksThanScriptsCanFollow()
    {
        constexpr int callbacks = 60; // More than get a batch at once.
        const PaneId paneId = openFakeTerminal();
        const auto setup = evalLua(QStringLiteral(R"lua(
            _G.batches, _G.lines, _G.merged = 0, 0, 0
            for _ = 1, %2 do
              muxora.terminal.on_output(%1, function(ev)
                _G.batches = _G.batches + 1
                _G.lines = _G.lines + #ev.lines
                _G.merged = _G.merged + ev.dropped_batches
              end)
            end
        )lua")
                                       .arg(luaQuote(uuidText(paneId)))
                                       .arg(callbacks));
        QVERIFY2(setup.ok, qPrintable(setup.error));

        endpoints_.value(paneId)->feedOutput("first\r\n");
        QTRY_VERIFY(evalLua(u"return _G.batches > 0"_s).values.value(0).toBool());
        endpoints_.value(paneId)->feedOutput("second\r\n");
        QTRY_COMPARE(evalLua(u"return _G.lines"_s).values.value(0).toInt(), callbacks * 2);
        const auto counts = evalLua(u"return _G.batches, _G.merged"_s);
        QVERIFY(counts.values.value(1).toInt() > 0);
        QCOMPARE(counts.values.value(0).toInt() + counts.values.value(1).toInt(), callbacks * 2);
    }

    void subscribesToCommandTitleCwdBellAndExit()
    {
        const PaneId paneId = openFakeTerminal();
        auto endpoint = endpoints_.value(paneId);

        const auto sub = evalLua(QStringLiteral(R"lua(
            local pane = %1
            _G.observed = { bells = 0 }
            muxora.terminal.on_command(pane, function(ev)
              _G.observed.cmd = ev
              if ev.output then
                _G.observed.cmdLines = muxora.terminal.text(pane, ev.output)
              end
            end)
            muxora.terminal.on_title(pane, function(ev) _G.observed.title = ev.title end)
            muxora.terminal.on_cwd(pane, function(ev) _G.observed.cwd = ev.cwd end)
            muxora.terminal.on_bell(pane, function() _G.observed.bells = _G.observed.bells + 1 end)
            muxora.terminal.on_exit(pane, function(ev) _G.observed.exit = ev end)
            return true
        )lua")
                                     .arg(luaQuote(uuidText(paneId))));
        QVERIFY2(sub.ok, qPrintable(sub.error));

        endpoint->feedOutput(
            "\x1b]2;Build Runner\x07"
            "\x1b]7;file://localhost/tmp/project%20dir\x07"
            "\x07"
            "\x1b]133;A\x07$ \x1b]133;B\x07make test\r\n"
            "\x1b]133;C\x07out-1\r\nout-2\r\n\x1b]133;D;42\x07");
        endpoint->endProgram({42, {}, {}});

        QTRY_VERIFY(evalLua(u"return _G.observed.exit ~= nil and _G.observed.cmdLines ~= nil"_s).values.value(0).toBool());
        const auto check = evalLua(uR"lua(
            return {
              title = _G.observed.title,
              cwd = _G.observed.cwd,
              bells = _G.observed.bells,
              command = _G.observed.cmd.command,
              cmdExit = _G.observed.cmd.exit_code,
              line1 = _G.observed.cmdLines[1],
              line2 = _G.observed.cmdLines[2],
              lineCount = #_G.observed.cmdLines,
              sessionExit = _G.observed.exit.exit_code,
            }
        )lua"_s);
        QVERIFY2(check.ok, qPrintable(check.error));
        const QVariantMap map = check.values.value(0).toMap();
        QCOMPARE(map.value(u"title"_s).toString(), u"Build Runner"_s);
        QCOMPARE(map.value(u"cwd"_s).toString(), u"/tmp/project dir"_s);
        QCOMPARE(map.value(u"bells"_s).toInt(), 1);
        QCOMPARE(map.value(u"command"_s).toString(), u"make test"_s);
        QCOMPARE(map.value(u"cmdExit"_s).toInt(), 42);
        QCOMPARE(map.value(u"lineCount"_s).toInt(), 2);
        QCOMPARE(map.value(u"line1"_s).toString(), u"out-1"_s);
        QCOMPARE(map.value(u"line2"_s).toString(), u"out-2"_s);
        QCOMPARE(map.value(u"sessionExit"_s).toInt(), 42);
    }

    void expectsMatchingOutputAndTimesOut()
    {
        const PaneId paneId = openFakeTerminal();
        auto endpoint = endpoints_.value(paneId);

        QTimer::singleShot(40, this, [endpoint] { endpoint->feedOutput("Password: "); });
        const auto promptMatch = evalLua(QStringLiteral(R"lua(
            local line, captures = muxora.terminal.expect(%1, '^Password:$', 3000)
            return { line = line, captured = captures[1] }
        )lua")
                                             .arg(luaQuote(uuidText(paneId))));
        QVERIFY2(promptMatch.ok, qPrintable(promptMatch.error));
        QCOMPARE(promptMatch.values.value(0).toMap().value(u"line"_s).toString(), u"Password:"_s);

        const auto timedOut = evalLua(QStringLiteral(R"lua(
            local line, reason = muxora.terminal.expect(%1, 'never-arrives', 120)
            return { isNil = line == nil, reason = reason }
        )lua")
                                          .arg(luaQuote(uuidText(paneId))));
        QVERIFY2(timedOut.ok, qPrintable(timedOut.error));
        QCOMPARE(timedOut.values.value(0).toMap().value(u"isNil"_s).toBool(), true);
        QCOMPARE(timedOut.values.value(0).toMap().value(u"reason"_s).toString(), u"timeout"_s);
    }

    void enforcesLimitsAndCleansUpOnCloseAndReload()
    {
        const TabId tab1 = manager_->addTab(window_, {u"One"_s, u"terminal.local"_s});
        const PaneId pane1 = manager_->model().tab(tab1)->activePane;
        const GroupId group = manager_->model().groupForTab(tab1);
        const TabId tab2 = manager_->addTab(window_, {u"Two"_s, u"terminal.local"_s}, group);
        const PaneId pane2 = manager_->model().tab(tab2)->activePane;
        QCoreApplication::sendPostedEvents(workspace_.get(), QEvent::MetaCall);

        const auto limits = evalLua(QStringLiteral(R"lua(
            local p1, p2 = %1, %2
            local okText = pcall(muxora.terminal.text, p1, { from = -5000, to = 5000 })
            local okRegion = pcall(muxora.terminal.region, p1, { row = 0, col = 0, rows = 10001, cols = 10 })

            local firstId = muxora.terminal.on_bell(p1, function() end)
            assert(muxora.terminal.off(firstId) == true)

            _G.closedNotice = false
            muxora.terminal.on_exit(p1, function(ev)
              if ev.closed then _G.closedNotice = true end
            end)
            for i = 1, 199 do
              muxora.terminal.on_bell(p1, function() end)
            end
            for i = 1, 56 do
              muxora.terminal.on_bell(p2, function() end)
            end
            local ok257 = pcall(muxora.terminal.on_bell, p2, function() end)
            return {
              textRejected = not okText,
              regionRejected = not okRegion,
              cap257Rejected = not ok257,
            }
        )lua")
                                        .arg(luaQuote(uuidText(pane1)), luaQuote(uuidText(pane2))));
        QVERIFY2(limits.ok, qPrintable(limits.error));
        const QVariantMap map = limits.values.value(0).toMap();
        QCOMPARE(map.value(u"textRejected"_s).toBool(), true);
        QCOMPARE(map.value(u"regionRejected"_s).toBool(), true);
        QCOMPARE(map.value(u"cap257Rejected"_s).toBool(), true);
        QCOMPARE(scripting_->host()->runtime()->retainedCallbacks(), 256);

        // Closing tab1 fires on_exit(closed=true), removes its 200 subscriptions,
        // and releases all 200 callbacks.
        QVERIFY(manager_->closeTab(tab1));
        QTRY_COMPARE(evalLua(u"return _G.closedNotice"_s).values.value(0).toBool(), true);
        QTRY_COMPARE(scripting_->host()->runtime()->retainedCallbacks(), 56);

        // Reloading reclaims the remaining 56 subscriptions to zero.
        QSignalSpy reloaded(scripting_.get(), &AppScriptingSetup::initialized);
        QVERIFY(scripting_->reload());
        QTRY_COMPARE(reloaded.size(), 1);
        QTRY_COMPARE(scripting_->host()->runtime()->retainedCallbacks(), 0);
    }

    // What is saved may be edited, and is not looked at.
    void namesTheProtocolThatIsUsed()
    {
        openFakeTerminal(TerminalTransport::Protocol::Telnet);
        const auto listed = evalLua(u"return muxora.terminal.list()[1].type"_s);
        QVERIFY2(listed.ok, qPrintable(listed.error));
        QCOMPARE(listed.values, QVariantList{u"telnet"_s});
    }

    // Without a pane it is the current one of the window the script came from,
    // and never one of another window.
    void staysInItsWindowWhileItWaits()
    {
        const PaneId first = openFakeTerminal(), second = openFakeTerminal();
        const WindowId otherWindow = manager_->createWindow(WindowKind::Workbench, {u"Other"_s, QSize(800, 500)});
        const PaneId other = manager_->model().tab(manager_->addTab(otherWindow, {u"Other"_s, u"terminal.local"_s}))->activePane;
        QCoreApplication::sendPostedEvents(workspace_.get(), QEvent::MetaCall);
        endpoints_.value(other)->pane->setSize(TerminalPane::unseenSize);
        QVERIFY(manager_->activateTab(manager_->model().tabForPane(first)));

        QVERIFY(scripting_->host()->run(QStringLiteral(R"lua(
            local other = %1
            assert(muxora.terminal.expect(other, '^one$', 30000))
            muxora.terminal.send(nil, 'current')
            assert(muxora.terminal.expect(other, '^two$', 30000))
            local ok = pcall(muxora.terminal.send, nil, 'gone')
            muxora.terminal.send(other, ok and 'sent' or 'failed')
        )lua").arg(luaQuote(uuidText(other))), u"@test"_s, manager_->context(window_)));
        QTRY_COMPARE(scripting_->host()->runtime()->suspendedJobs(), 1);
        QVERIFY(manager_->activateTab(manager_->model().tabForPane(second)));
        endpoints_.value(other)->feedOutput("one\r\n");
        QTRY_COMPARE(endpoints_.value(second)->sent(), "current"_ba);
        QCOMPARE(endpoints_.value(first)->sent(), QByteArray());

        QTRY_COMPARE(scripting_->host()->runtime()->suspendedJobs(), 1);
        QVERIFY(manager_->requestCloseWindow(window_));
        endpoints_.value(other)->feedOutput("two\r\n");
        QTRY_COMPARE(endpoints_.value(other)->sent(), "failed"_ba);
    }

    void tellsWhenNothingWasSent()
    {
        const PaneId pane = openFakeTerminal();
        endpoints_.value(pane)->feedOutput("rz\r**\x18" "B00000000000000\r\x8a\x11"); // Files come.
        const auto sent = evalLua(QStringLiteral("local pane = %1 return muxora.terminal.send(pane, 'a'), muxora.terminal.send_keys(pane, 'enter'), "
                                                 "muxora.terminal.paste(pane, 'b')").arg(luaQuote(uuidText(pane))));
        QVERIFY2(sent.ok, qPrintable(sent.error));
        QCOMPARE(sent.values, (QVariantList{false, false, false}));
        QCOMPARE(endpoints_.value(pane)->takeSent(), QByteArray());
    }

    // The next one may have written much before the callback for the first runs.
    void readsTheOutputOfACommandThatScrolledAway()
    {
        const PaneId pane = openFakeTerminal();
        const auto subscribed = evalLua(QStringLiteral("local pane, outputs = %1, {} muxora.terminal.on_command(pane, function(event) "
                                                       "outputs[#outputs + 1] = table.concat(muxora.terminal.text(pane, event.output), ',') end) "
                                                       "_G.outputs = outputs").arg(luaQuote(uuidText(pane))));
        QVERIFY2(subscribed.ok, qPrintable(subscribed.error));
        endpoints_.value(pane)->feedOutput("\x1b]133;A\x07$ \x1b]133;B\x07one\r\n\x1b]133;C\x07" "1\r\n2\r\n\x1b]133;D;0\x07"
                                           + QByteArray("more\r\n").repeated(60));
        QTRY_COMPARE(evalLua(u"return outputs[1]"_s).values, QVariantList{u"1,2"_s});
    }

private:
    PaneId openFakeTerminal(TerminalTransport::Protocol protocol = TerminalTransport::Protocol::Local)
    {
        protocol_ = protocol;
        const TabId tab = manager_->addTab(window_, {u"Term"_s, u"terminal.local"_s});
        const PaneId paneId = manager_->model().tab(tab)->activePane;
        QCoreApplication::sendPostedEvents(workspace_.get(), QEvent::MetaCall);
        auto endpoint = endpoints_.value(paneId);
        Q_ASSERT(endpoint && endpoint->pane);
        if (!endpoint->pane->started())
            endpoint->pane->setSize(TerminalPane::unseenSize);
        return paneId;
    }

    static QString luaQuote(const QString &value)
    {
        QString escaped = value;
        escaped.replace(u'\\', u"\\\\"_s);
        escaped.replace(u'\'', u"\\'"_s);
        return u'\'' + escaped + u'\'';
    }

    lua_runtime::ScriptResult evalLua(const QString &source)
    {
        lua_runtime::ScriptRuntime *runtime = scripting_->host()->runtime();
        std::optional<lua_runtime::ScriptResult> outcome;
        QTestEventLoop loop; // At once, where qWaitFor() would look only now and then.
        quint64 expectedJob = 0;
        const auto conn = connect(runtime, &lua_runtime::ScriptRuntime::finished, this,
                                  [&](quint64 jobId, const lua_runtime::ScriptResult &result) {
                                      if (jobId == expectedJob) {
                                          outcome = result;
                                          loop.exitLoop();
                                      }
                                  });
        expectedJob = scripting_->host()->run(source, u"@test"_s, manager_->context(window_));
        if (expectedJob == 0) {
            disconnect(conn);
            return {false, {}, u"Failed to enqueue Lua job"_s};
        }
        loop.enterLoop(15s);
        disconnect(conn);
        return outcome ? *outcome : lua_runtime::ScriptResult{false, {}, u"Timed out waiting for Lua job"_s};
    }

    std::unique_ptr<QTemporaryDir> tempDir_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<UserPreferences> preferences_;
    std::unique_ptr<AppScriptingSetup> scripting_;
    QHash<PaneId, std::shared_ptr<FakeEndpoint>> endpoints_;
    TerminalTransport::Protocol protocol_ = TerminalTransport::Protocol::Local; // Of the next one.
    WindowId window_;
};

QTEST_MAIN(TerminalApiTest)
#include "terminal_api_test.moc"
