// SPDX-License-Identifier: MIT
// Terminal command autocomplete popup, inline hint, keyboard shortcuts, settings,
// suppression rules, slow echo safety and history commands in a real workspace.
#include "terminal_autocomplete.hpp"
#include "completion/command_history.hpp"
#include "terminal/session_log.hpp"
#include "tests/page_items.hpp"

#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/window_manager.hpp>

#include <QDir>
#include <QFile>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <functional>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

namespace {

// Minimal line-editing echo transport with optional deferred/chunked echo so tests
// can observe exact keystrokes and deterministically test slow echo handling.
class FakeShell final : public TerminalTransport {
public:
    struct State {
        TerminalTransport::Callbacks callbacks;
        QByteArray received;
        QByteArray pendingEcho;
        bool echo = false;
        bool deferEcho = false;
        bool closed = false;
        QString line;

        void flushEcho(qsizetype maxBytes = -1)
        {
            if (closed || !callbacks.received || pendingEcho.isEmpty())
                return;
            const qsizetype count = (maxBytes < 0 || maxBytes >= pendingEcho.size()) ? pendingEcho.size() : maxBytes;
            const QByteArray chunk = pendingEcho.left(count);
            pendingEcho.remove(0, count);
            callbacks.received(chunk);
        }
    };

    explicit FakeShell(std::shared_ptr<State> state)
        : state_(std::move(state))
    {
    }

    bool write(QByteArrayView bytes) override
    {
        state_->received += bytes;
        if (!state_->echo || !state_->callbacks.received)
            return true;
        QByteArray echoed;
        for (qsizetype i = 0; i < bytes.size(); ++i) {
            const unsigned char ch = static_cast<unsigned char>(bytes[i]);
            if (ch == 0x7f || ch == 0x08) {
                if (!state_->line.isEmpty()) {
                    const auto ucs4 = state_->line.toUcs4();
                    const char32_t removed = ucs4.last();
                    const int width = (removed >= 0x1100 && removed <= 0x115f)
                        || (removed >= 0x2e80 && removed <= 0xa4cf)
                        || (removed >= 0xac00 && removed <= 0xd7a3)
                        || (removed >= 0xf900 && removed <= 0xfaff)
                        || (removed >= 0x1f300 && removed <= 0x1faff)
                        ? 2 : 1;
                    state_->line.chop((state_->line.size() >= 2 && state_->line.back().isLowSurrogate()
                                       && state_->line.at(state_->line.size() - 2).isHighSurrogate()) ? 2 : 1);
                    for (int w = 0; w < width; ++w)
                        echoed += "\b \b";
                }
            } else if (ch == 0x1b) {
                if (i + 1 < bytes.size() && (bytes[i + 1] == '[' || bytes[i + 1] == 'O')) {
                    i += 2;
                    while (i < bytes.size() && static_cast<unsigned char>(bytes[i]) < 0x40)
                        ++i;
                }
            } else if (ch == '\r' || ch == '\n') {
                state_->line.clear();
                echoed += "\r\n";
            } else if (ch >= 0x20) {
                qsizetype len = 1;
                if ((ch & 0xe0) == 0xc0) len = 2;
                else if ((ch & 0xf0) == 0xe0) len = 3;
                else if ((ch & 0xf8) == 0xf0) len = 4;
                const QByteArray slice = bytes.sliced(i, std::min(len, bytes.size() - i)).toByteArray();
                i += slice.size() - 1;
                state_->line += QString::fromUtf8(slice);
                echoed += slice;
            }
        }
        if (!echoed.isEmpty()) {
            if (state_->deferEcho) {
                state_->pendingEcho += echoed;
            } else {
                // Deliver echoed bytes asynchronously like a real PTY/SSH reader thread;
                // SharedTerminal holds its mutex while calling write().
                QMetaObject::invokeMethod(qApp, [state = state_, echoed] {
                    if (!state->closed && state->callbacks.received)
                        state->callbacks.received(echoed);
                }, Qt::QueuedConnection);
            }
        }
        return true;
    }

    void resize(const terminal_core::Size&) override {}
    void close() override { state_->closed = true; }

private:
    std::shared_ptr<State> state_;
};

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray readAllHistoryFiles(const QString& dirPath)
{
    QByteArray joined;
    for (const QString& name : QDir(dirPath).entryList({u"host-*.json"_s}, QDir::Files)) {
        QFile f(QDir(dirPath).filePath(name));
        if (f.open(QIODevice::ReadOnly))
            joined += f.readAll();
    }
    return joined;
}

} // namespace

class TerminalAutocompleteTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        historyDir_ = std::make_unique<QTemporaryDir>();
        QVERIFY(historyDir_->isValid());

        ownSettings_ = {};
        hostName_ = u"ssh:dev@box:22"_s;
        directoryEntries_.clear();
        listDirectoryHandler_ = {};
        fetchRemoteHistoryHandler_ = {};
        commandHandler_ = {};
        hostCredentials_.clear();
        credentialsEnabled_ = false;
        makeSessionCalls_ = 0;
        shellState_.reset();
        pane_ = nullptr;

        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        TerminalAutocomplete::declareSettings(manager_->settings());
        autocomplete_ = std::make_unique<TerminalAutocomplete>(
            *manager_, *workspace_, QuickWorkspace::engine(), historyDir_->path());
        autocomplete_->registerProvider(u"terminal.ssh"_s, [this](TerminalPane*, PaneId) {
            TerminalAutocomplete::PaneBinding binding{
                .ownSettings = ownSettings_,
                .host = hostName_,
                .makeSession = [this]() -> CommandCompletion::Session {
                    ++makeSessionCalls_;
                    return {
                        .host = [this] { return hostName_; },
                        .listDirectory = [this](const QString& dir, const QString& prefix, const std::stop_token& stop, auto done) {
                            if (listDirectoryHandler_)
                                listDirectoryHandler_(dir, prefix, stop, std::move(done));
                            else
                                done({.entries = directoryEntries_});
                        },
                        .fetchRemoteHistory = [this](const std::stop_token& stop, auto done) {
                            if (fetchRemoteHistoryHandler_)
                                fetchRemoteHistoryHandler_(stop, std::move(done));
                            else
                                done({});
                        },
                        .runCommand = [this](const QStringList& cmd, const QString& dir, const std::stop_token& stop, auto done) {
                            if (commandHandler_)
                                commandHandler_(cmd, dir, stop, std::move(done));
                            else
                                done({});
                        },
                    };
                },
            };
            if (credentialsEnabled_) {
                binding.listCredentials = [this]() -> QList<TerminalAutocomplete::SavedCredential> {
                    QList<TerminalAutocomplete::SavedCredential> out;
                    for (const StoredCredential& c : hostCredentials_.value(hostName_))
                        out.append(c.meta);
                    return out;
                };
                binding.sendCredential = [this](const QString& id) -> bool {
                    if (!pane_)
                        return false;
                    for (const StoredCredential& c : hostCredentials_.value(hostName_)) {
                        if (c.meta.id == id)
                            return pane_->session().sendSecret(c.secret.toUtf8());
                    }
                    return false;
                };
            }
            return binding;
        });

        workspace_->setContentFactory([this](const TabOptions&, PaneId paneId) {
            auto state = std::make_shared<FakeShell::State>();
            shellState_ = state;
            auto* pane = new TerminalPane(std::make_unique<TerminalSession>(
                terminal_core::Options(),
                [state](const terminal_core::Size&, TerminalTransport::Callbacks callbacks, QString*) {
                    state->callbacks = std::move(callbacks);
                    if (state->callbacks.opened)
                        state->callbacks.opened();
                    return std::make_unique<FakeShell>(state);
                }));
            TerminalBehavior behavior = pane->behavior();
            behavior.closeOnExit = TerminalBehavior::Close::Never;
            pane->setBehavior(behavior);
            pane_ = pane;
            paneId_ = paneId;
            autocomplete_->syncPane(pane, paneId);
            return pane;
        });

        window_ = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
        manager_->addTab(window_, {u"Terminal"_s, u"terminal.ssh"_s});
        QTRY_VERIFY(shellState_ && shellState_->callbacks.received && pane_ && pane_->window());
        QTRY_VERIFY(pane_->view().hasActiveFocus());
    }

    void cleanup()
    {
        autocomplete_.reset();
        workspace_.reset();
        manager_.reset();
        shellState_.reset();
        historyDir_.reset();
    }

    void staysDormantWhenDisabledAndPassesEveryKeyThroughVerbatim()
    {
        QVERIFY(!manager_->settings().value(u"terminal.autocomplete.enabled"_s).toBool());

        // Seed a corrupt host file on disk to prove disabled autocomplete never reads history files.
        {
            CommandHistory seed(historyDir_->path());
            QVERIFY(seed.record(hostName_, {.command = u"git status"_s}));
        }
        const QStringList seededFiles = QDir(historyDir_->path()).entryList({u"host-*.json"_s}, QDir::Files);
        QCOMPARE(seededFiles.size(), 1);
        QVERIFY(writeBytes(historyDir_->filePath(seededFiles.first()), "{ broken json"));

        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        typeText(u"git"_s);
        QTest::qWait(150);

        QCOMPARE(makeSessionCalls_, 0);
        QVERIFY(!popup());
        QVERIFY(!hint());
        QVERIFY(QDir(historyDir_->path()).entryList({u"invalid-*.json"_s}, QDir::Files).isEmpty());
        QVERIFY(!pane_->contextKeys().contains(u"terminalAutocompleteVisible"_s));
        QVERIFY(!pane_->contextKeys().contains(u"terminalAutocompleteInlineHint"_s));

        // Verify every shortcut key individually passes its exact byte sequence through untouched.
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        verifyKeyBytes(Qt::Key_Tab, Qt::NoModifier, "\t"_ba);
        verifyKeyBytes(Qt::Key_Down, Qt::NoModifier, "\x1b[B"_ba);
        verifyKeyBytes(Qt::Key_Up, Qt::NoModifier, "\x1b[A"_ba);
        verifyKeyBytes(Qt::Key_Escape, Qt::NoModifier, "\x1b"_ba);
        verifyKeyBytes(Qt::Key_Right, Qt::NoModifier, "\x1b[C"_ba);
        verifyKeyBytes(Qt::Key_Return, Qt::NoModifier, "\r"_ba);
        QCOMPARE(makeSessionCalls_, 0);
    }

    void perPaneOverrideLoadsLazilyAndUnloadsWhenDisabled()
    {
        QSignalSpy releasedSpy(autocomplete_.get(), &TerminalAutocomplete::released);

        // Global false, per-pane true: still does not allocate a completion session until needed.
        ownSettings_.insert(u"terminal.autocomplete.enabled"_s, true);
        autocomplete_->refreshSettings();
        QCOMPARE(makeSessionCalls_, 0);

        recordCommand(u"git status"_s, u"/work"_s, 0);
        QTRY_COMPARE(makeSessionCalls_, 1);

        // Turning off per-pane releases the session and signals providers to free lazy resources.
        ownSettings_.insert(u"terminal.autocomplete.enabled"_s, false);
        autocomplete_->refreshSettings();
        QCOMPARE(releasedSpy.count(), 1);
        QVERIFY(!popup());

        // Global true, per-pane false: stays off for this pane and creates no session.
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        emitPrompt(u"/work"_s);
        shellState_->echo = true;
        typeText(u"git"_s);
        QTest::qWait(150);
        QCOMPARE(makeSessionCalls_, 1);
        QVERIFY(!popup());
    }

    void autoPopupClampsNavigationInlineHintStaysOnTopAndKeysPassThroughWhenClosed()
    {
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        setSetting(u"terminal.autocomplete.inlineHint"_s, true);
        setSetting(u"terminal.autocomplete.sources"_s, QJsonArray{u"history"_s});
        recordCommand(u"git status"_s, u"/work"_s, 0);
        recordCommand(u"git stash"_s, u"/work"_s, 0);
        QTRY_VERIFY(makeSessionCalls_ >= 1);

        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        typeText(u"git st"_s);

        QTRY_VERIFY(popup() && popup()->isVisible());
        QTRY_VERIFY(hint() && hint()->isVisible());
        QVERIFY(pane_->view().hasActiveFocus());
        QCOMPARE(pane_->contextKeys().value(u"terminalAutocompleteVisible"_s).toBool(), true);
        QCOMPARE(popup()->property("current").toInt(), 0);
        const QVariantList rows = popup()->property("rows").toList();
        QVERIFY(rows.size() >= 2);
        const QString firstText = rows.at(0).toMap().value(u"text"_s).toString();
        const QString secondText = rows.at(1).toMap().value(u"text"_s).toString();
        QVERIFY(firstText != secondText);
        const QString topSuffix = hint()->property("text").toString();
        QVERIFY(!topSuffix.isEmpty());

        // Up at top clamps to 0 (no wrap-around); Down at bottom clamps to last row;
        // inline hint stays on the top candidate regardless of popup selection.
        shellState_->received.clear();
        QTest::keyClick(pane_->window(), Qt::Key_Up);
        QCOMPARE(popup()->property("current").toInt(), 0);
        QTest::keyClick(pane_->window(), Qt::Key_Down);
        QCOMPARE(popup()->property("current").toInt(), 1);
        QCOMPARE(hint()->property("text").toString(), topSuffix);
        for (int i = 0; i < rows.size() + 2; ++i)
            QTest::keyClick(pane_->window(), Qt::Key_Down);
        QCOMPARE(popup()->property("current").toInt(), int(rows.size()) - 1);
        QCOMPARE(shellState_->received, QByteArray());

        // Escape closes popup; every navigation/accept key then passes exact bytes to the shell.
        QTest::keyClick(pane_->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());
        QVERIFY(!hint());
        verifyKeyBytes(Qt::Key_Tab, Qt::NoModifier, "\t"_ba);
        verifyKeyBytes(Qt::Key_Down, Qt::NoModifier, "\x1b[B"_ba);
        verifyKeyBytes(Qt::Key_Up, Qt::NoModifier, "\x1b[A"_ba);
        verifyKeyBytes(Qt::Key_Escape, Qt::NoModifier, "\x1b"_ba);
        verifyKeyBytes(Qt::Key_Right, Qt::NoModifier, "\x1b[C"_ba);

        // Manual reopen + Enter closes popup and sends Return without replacing typed text.
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());
        verifyKeyBytes(Qt::Key_Return, Qt::NoModifier, "\r"_ba);
        QTRY_VERIFY(!popup());

        // Enabled with no matching candidates: all keys pass through verbatim.
        emitPrompt(u"/work"_s);
        typeText(u"zzz-no-match"_s);
        QTest::qWait(120);
        QVERIFY(!popup());
        QVERIFY(!hint());
        verifyKeyBytes(Qt::Key_Tab, Qt::NoModifier, "\t"_ba);
        verifyKeyBytes(Qt::Key_Down, Qt::NoModifier, "\x1b[B"_ba);
        verifyKeyBytes(Qt::Key_Right, Qt::NoModifier, "\x1b[C"_ba);

        // Re-type, navigate to second item, accept with Tab: sends only suffix, never Enter.
        emitPrompt(u"/work"_s);
        typeText(u"git st"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QTest::keyClick(pane_->window(), Qt::Key_Down);
        QCOMPARE(popup()->property("current").toInt(), 1);
        shellState_->received.clear();
        QTest::keyClick(pane_->window(), Qt::Key_Tab);
        QTRY_VERIFY(!popup());
        QVERIFY(!shellState_->received.contains('\r'));
        QVERIFY(!shellState_->received.contains('\n'));
        QCOMPARE(shellState_->line, secondText);
        QVERIFY(pane_->view().hasActiveFocus());

        // Click on a popup row accepts without stealing focus from the terminal.
        emitPrompt(u"/work"_s);
        typeText(u"git st"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QQuickItem* row0 = nullptr;
        QTRY_VERIFY((row0 = itemNamed(popup(), u"TerminalAutocompleteRow/0"_s)) && row0->width() > 0 && row0->height() > 0);
        QVERIFY(QQuickTest::qWaitForPolish(pane_->window()));
        const QPoint center = row0->mapToScene(QPointF(row0->width() / 2, row0->height() / 2)).toPoint();
        QTest::mouseClick(pane_->window(), Qt::LeftButton, Qt::NoModifier, center);
        QTRY_VERIFY(!popup());
        QCOMPARE(shellState_->line, firstText);
        QVERIFY(pane_->view().hasActiveFocus());
    }

    void slowAndChunkedEchoNeverAcceptsStaleCandidate()
    {
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        setSetting(u"terminal.autocomplete.sources"_s, QJsonArray{u"history"_s});
        recordCommand(u"git status"_s, u"/work"_s, 0);
        recordCommand(u"git stash"_s, u"/work"_s, 0);

        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        typeText(u"git st"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());

        // Freeze echo, type `a`, and immediately hit Tab before `a` echoes back:
        // stale candidates for `git st` must NOT be accepted.
        shellState_->deferEcho = true;
        shellState_->received.clear();
        typeText(u"a"_s);
        QTest::keyClick(pane_->window(), Qt::Key_Tab);
        QVERIFY(!shellState_->received.contains("atus"));
        QVERIFY(!shellState_->received.contains("ash"));
        QCOMPARE(shellState_->received, "a\t"_ba);
        shellState_->pendingEcho.clear();
        shellState_->deferEcho = false;

        // Same while clicking a stale row before echo arrives: click must be ignored.
        emitPrompt(u"/work"_s);
        typeText(u"git st"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QQuickItem* row0 = nullptr;
        QTRY_VERIFY((row0 = itemNamed(popup(), u"TerminalAutocompleteRow/0"_s)) && row0->width() > 0 && row0->height() > 0);
        QVERIFY(QQuickTest::qWaitForPolish(pane_->window()));
        const QPoint center = row0->mapToScene(QPointF(row0->width() / 2, row0->height() / 2)).toPoint();

        shellState_->deferEcho = true;
        shellState_->received.clear();
        typeText(u"a"_s);
        QTest::mouseClick(pane_->window(), Qt::LeftButton, Qt::NoModifier, center);
        QCOMPARE(shellState_->received, "a"_ba);
        shellState_->pendingEcho.clear();
        shellState_->deferEcho = false;

        // Rapid typing with slow, chunked echo: waits until full echo arrives, then accepts cleanly.
        emitPrompt(u"/work"_s);
        shellState_->deferEcho = true;
        typeText(u"git st"_s);
        QTest::qWait(120);
        QVERIFY(!popup()); // Still waiting for echo.

        shellState_->flushEcho(4); // Partial chunk "git "
        QTest::qWait(60);
        QVERIFY(!popup()); // Still missing "st".

        shellState_->flushEcho(); // Final chunk "st"
        QTRY_VERIFY(popup() && popup()->isVisible());
        shellState_->deferEcho = false;
        QTest::keyClick(pane_->window(), Qt::Key_Tab);
        QTRY_VERIFY(!popup());
        QVERIFY(shellState_->line == u"git status" || shellState_->line == u"git stash");

        // Accepting while echo is deferred blocks immediate Ctrl+Space re-open/re-accept
        // until the accepted text has actually echoed back.
        emitPrompt(u"/work"_s);
        typeText(u"git st"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());
        const QString expectedAccepted = popup()->property("rows").toList().first().toMap().value(u"text"_s).toString();
        shellState_->deferEcho = true;
        shellState_->received.clear();
        QTest::keyClick(pane_->window(), Qt::Key_Tab);
        QTRY_VERIFY(!popup());
        const QByteArray firstSent = shellState_->received;
        QVERIFY(!firstSent.isEmpty());

        // Before echo arrives, manual Ctrl+Space must not reopen and re-accept on stale `git st`.
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTest::qWait(60);
        QVERIFY(!popup());
        QCOMPARE(shellState_->line, expectedAccepted);

        // Once the acceptance echo arrives, the line matches and manual open works again.
        shellState_->flushEcho();
        shellState_->deferEcho = false;
        QTRY_VERIFY(pane_->session().terminal()->access([&](const terminal_core::Terminal& t) {
            const auto cl = t.commandLine(false);
            return cl && cl->text == expectedAccepted;
        }));
    }

    void imePreeditDismissesCandidatesAndResumesOnCommit()
    {
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        setSetting(u"terminal.autocomplete.inlineHint"_s, true);
        setSetting(u"terminal.autocomplete.sources"_s, QJsonArray{u"history"_s});
        recordCommand(u"git status"_s, u"/work"_s, 0);

        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        typeText(u"git s"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QTRY_VERIFY(hint() && hint()->isVisible());

        // Entering IME preedit immediately closes popup and inline hint and blocks reopening.
        QInputMethodEvent preedit(u"ti"_s, {});
        QCoreApplication::sendEvent(&pane_->view(), &preedit);
        QTRY_VERIFY(!popup());
        QVERIFY(!hint());
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTest::qWait(60);
        QVERIFY(!popup());

        // Committing the IME text clears preedit and resumes autocomplete after echo.
        QInputMethodEvent commit;
        commit.setCommitString(u"t"_s);
        QCoreApplication::sendEvent(&pane_->view(), &commit);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QCOMPARE(popup()->property("rows").toList().first().toMap().value(u"text"_s).toString(), u"git status"_s);
    }

    void midWordAndBeforeClosingQuoteDoNotOpenOrCorrupt()
    {
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        recordCommand(u"git status"_s, u"/work"_s, 0);
        directoryEntries_ = {{.name = u"my file.txt"_s, .isDirectory = false}};

        // Cursor in the middle of a word (`git st|atus`): Ctrl+Space passes NUL through and opens nothing.
        emitPrompt(u"/work"_s);
        shellState_->callbacks.received("git status\x1b[4D");
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());

        // Cursor right before a closing quote (`cat "my f|"`): Ctrl+Space passes NUL through and opens nothing.
        emitPrompt(u"/work"_s);
        shellState_->callbacks.received("cat \"my f\"\x1b[1D");
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());
    }

    void autoTriggeredAsyncArrivalOpensPopupAndInlineHint()
    {
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        shellState_->echo = true;

        // 1. Auto-triggered path listing starts with 0 sync candidates and opens popup when async finishes.
        setSetting(u"terminal.autocomplete.sources"_s, QJsonArray{u"paths"_s});
        std::function<void(CommandCompletion::DirectoryResult)> deliverDir;
        listDirectoryHandler_ = [&](const QString&, const QString&, const std::stop_token&, auto done) {
            deliverDir = std::move(done);
        };
        emitPrompt(u"/work"_s);
        typeText(u"cat re"_s);
        QTRY_VERIFY(bool(deliverDir));
        QVERIFY(!popup());

        // While waiting for async results with popup closed, keys pass through untouched?
        // First deliver and verify popup opens automatically without retyping.
        deliverDir({.entries = {{.name = u"readme.md"_s, .isDirectory = false}}});
        QTRY_VERIFY(popup() && popup()->isVisible());
        QCOMPARE(popup()->property("rows").toList().first().toMap().value(u"text"_s).toString(), u"readme.md"_s);
        listDirectoryHandler_ = {};

        // 2. Auto-triggered dynamic spec command starts with 0 sync candidates and opens popup on arrival.
        std::function<void(CommandCompletion::CommandResult)> deliverTags;
        commandHandler_ = [&](const QStringList&, const QString&, const std::stop_token&, auto done) {
            deliverTags = std::move(done);
        };
        setSetting(u"terminal.autocomplete.sources"_s, QJsonArray{u"specs"_s});
        emitPrompt(u"/work"_s);
        typeText(u"git tag v9"_s);
        QTRY_VERIFY(bool(deliverTags));
        QVERIFY(!popup());
        deliverTags({.lines = {u"v9.0.0"_s}});
        QTRY_VERIFY(popup() && popup()->isVisible());
        QCOMPARE(popup()->property("rows").toList().first().toMap().value(u"text"_s).toString(), u"v9.0.0"_s);
        commandHandler_ = {};

        // 3. Inline-hint-only (`trigger=manual`, `inlineHint=true`) with async remote history.
        setSetting(u"terminal.autocomplete.trigger"_s, u"manual"_s);
        setSetting(u"terminal.autocomplete.inlineHint"_s, true);
        setSetting(u"terminal.autocomplete.sources"_s, QJsonArray{u"remoteHistory"_s});
        std::function<void(CommandCompletion::RemoteHistoryResult)> deliverRemote;
        fetchRemoteHistoryHandler_ = [&](const std::stop_token&, auto done) {
            deliverRemote = std::move(done);
        };
        emitPrompt(u"/work"_s);
        typeText(u"deploy "_s);
        QTRY_VERIFY(bool(deliverRemote));
        QVERIFY(!popup());
        QVERIFY(!hint());

        deliverRemote({.entries = {{.command = u"deploy production"_s, .count = 1, .order = 0}}});
        QTRY_VERIFY(hint() && hint()->isVisible());
        QVERIFY(!popup());
        QCOMPARE(hint()->property("text").toString(), u"production"_s);

        // In inline-hint-only mode, Tab/Down/Up/Esc still pass verbatim to the shell.
        verifyKeyBytes(Qt::Key_Tab, Qt::NoModifier, "\t"_ba);
        QTRY_VERIFY(!hint());
    }

    void keystrokeAcceptanceHandlesFuzzyCjkSpacesAndQuotes_data()
    {
        QTest::addColumn<QString>("recorded");
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("expectedLine");
        QTest::addColumn<bool>("pathCase");

        QTest::newRow("fuzzy history replaces whole token via backspaces")
            << u"git status"_s << u"gst"_s << u"git status"_s << false;
        QTest::newRow("cjk and non-bmp emoji backspace by code point")
            << u"echo 测试🚀世界"_s << u"echo 测🚀"_s << u"echo 测试🚀世界"_s << false;
        QTest::newRow("path with spaces and apostrophe closes single quote for file")
            << QString() << u"cat 'o"_s << u"cat 'o'\\''hare file.txt'"_s << true;
    }

    void keystrokeAcceptanceHandlesFuzzyCjkSpacesAndQuotes()
    {
        QFETCH(QString, recorded);
        QFETCH(QString, typed);
        QFETCH(QString, expectedLine);
        QFETCH(bool, pathCase);

        setSetting(u"terminal.autocomplete.enabled"_s, true);
        if (pathCase) {
            setSetting(u"terminal.autocomplete.sources"_s, QJsonArray{u"paths"_s});
            directoryEntries_ = {{.name = u"o'hare file.txt"_s, .isDirectory = false}};
        } else {
            setSetting(u"terminal.autocomplete.sources"_s, QJsonArray{u"history"_s});
            recordCommand(recorded, u"/work"_s, 0);
        }

        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        shellState_->line = typed;
        shellState_->callbacks.received(typed.toUtf8());
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());

        shellState_->received.clear();
        QTest::keyClick(pane_->window(), Qt::Key_Tab);
        QTRY_VERIFY(!popup());
        QVERIFY(!shellState_->received.contains('\x15'));
        QCOMPARE(shellState_->line, expectedLine);
    }

    void snippetTakesThePlaceOfWhatWasTyped()
    {
        autocomplete_->setSnippets({
            .list = [](const TerminalPane&) { return QList<Snippet>{{.name = u"disk space"_s, .text = u"df -h"_s}}; },
            .insert = [this](PaneId, const Snippet& snippet, qsizetype replaced) {
                pane_->submit(snippet.text, false, replaced);
                return true;
            },
        });
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        typeText(u"disk"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QTest::keyClick(pane_->window(), Qt::Key_Tab);
        QTRY_VERIFY(!popup());
        QCOMPARE(shellState_->line, u"df -h"_s);
    }

    void inlineHintAcceptsWithRightOnlyWhenVisibleAtLineEnd()
    {
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        setSetting(u"terminal.autocomplete.trigger"_s, u"manual"_s);
        setSetting(u"terminal.autocomplete.inlineHint"_s, true);
        recordCommand(u"git status"_s, u"/work"_s, 0);

        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        typeText(u"git st"_s);

        QTRY_VERIFY(hint() && hint()->isVisible());
        QVERIFY(!popup());
        QCOMPARE(hint()->property("text").toString(), u"atus"_s);
        QCOMPARE(pane_->contextKeys().value(u"terminalAutocompleteInlineHint"_s).toBool(), true);

        // Moving cursor left off line end hides the inline hint so Right goes to the shell.
        shellState_->callbacks.received("\x1b[D");
        QTRY_VERIFY(!hint());
        QCOMPARE(pane_->contextKeys().value(u"terminalAutocompleteInlineHint"_s).toBool(), false);
        verifyKeyBytes(Qt::Key_Right, Qt::NoModifier, "\x1b[C"_ba);

        // Return cursor to end of line, re-trigger hint, accept with Right.
        shellState_->callbacks.received("\x1b[C");
        typeText(u"a"_s);
        QTRY_VERIFY(hint() && hint()->isVisible());
        QCOMPARE(hint()->property("text").toString(), u"tus"_s);
        QTest::keyClick(pane_->window(), Qt::Key_Right);
        QTRY_VERIFY(!hint());
        QCOMPARE(shellState_->line, u"git status"_s);

        // When cursor sits at the right edge so the hint has no visible width, Right must pass through.
        const int cols = pane_->view().gridSize().columns;
        const QString longPrefix = QString(std::max(1, cols - 3), u'x');
        recordCommand(longPrefix + u"tail"_s, u"/work"_s, 0);
        emitPrompt(u"/work"_s);
        shellState_->line = longPrefix;
        shellState_->callbacks.received(longPrefix.toUtf8());
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QTest::keyClick(pane_->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());
        // If hint is clipped to zero width near the right edge, Right sends arrow to shell.
        if (hint() && !hint()->isVisible())
            verifyKeyBytes(Qt::Key_Right, Qt::NoModifier, "\x1b[C"_ba);
    }

    void popupAnchorsToCursorFlipsAboveNearBottomAndFollowsScroll()
    {
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        for (int i = 0; i < 6; ++i)
            recordCommand(u"git branch-item-%1"_s.arg(i), u"/work"_s, 0);

        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        typeText(u"git b"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());

        const QRectF topCursor = popup()->property("cursor").toRectF();
        QVERIFY(topCursor.height() > 0);
        QVERIFY(popup()->y() >= topCursor.bottom());
        QVERIFY(popup()->x() >= 0 && popup()->x() + popup()->width() <= pane_->width());
        QVERIFY(popup()->y() + popup()->height() <= pane_->height());

        // Move cursor to the bottom row so there is no room below: popup must flip above cursor.
        QTest::keyClick(pane_->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());
        const int rows = pane_->view().gridSize().rows;
        QByteArray pushDown;
        for (int i = 0; i < rows + 5; ++i)
            pushDown += "line " + QByteArray::number(i) + "\r\n";
        shellState_->callbacks.received(pushDown);
        emitPrompt(u"/work"_s);
        typeText(u"git b"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());

        const QRectF bottomCursor = popup()->property("cursor").toRectF();
        QVERIFY(popup()->y() + popup()->height() <= bottomCursor.top());
        QVERIFY(popup()->y() >= 0);
        QVERIFY(popup()->x() >= 0 && popup()->x() + popup()->width() <= pane_->width());

        // Scrolling the cursor offscreen dismisses the popup.
        QTRY_VERIFY(pane_->view().scrollable());
        pane_->view().scrollTo(0.0);
        QTRY_VERIFY(!popup());
    }

    void suppressesPopupAndRecordsNeitherPasswordPromptNorEchoOff()
    {
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        setSetting(u"terminal.autocomplete.sources"_s, QJsonArray{u"history"_s});

        // 1. Password prompt in manual mode (never seen OSC 133): Ctrl+Space passes NUL through, no popup.
        shellState_->callbacks.received("\r\n[sudo] password for dev: ");
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());

        // Record a normal command so history is non-empty for subsequent suppression checks.
        recordCommand(u"git status"_s, u"/work"_s, 0);
        shellState_->echo = true;

        // 2. Alternate screen: Ctrl+Space sends NUL verbatim and does not open popup.
        shellState_->callbacks.received("\x1b[?1049hgit ");
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());
        shellState_->callbacks.received("\x1b[?1049l");

        // 3. Running command (between 133;C and 133;D): Ctrl+Space sends NUL verbatim and does not open popup.
        emitPrompt(u"/work"_s);
        shellState_->callbacks.received("sleep 10\x1b]133;C\x07git ");
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());
        shellState_->callbacks.received("\x1b]133;D;0\x07");

        // 4. Integrated OSC-133 password prompt with explicit 133;C cmdline_url command text:
        //    Ctrl+Space passes NUL through, popup never opens, and secret is never recorded to memory or disk.
        shellState_->callbacks.received("\r\n\x1b]133;A\x07[sudo] password for dev: \x1b]133;B\x07");
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());
        shellState_->callbacks.received("\x1b]133;C;cmdline_url=pw-prompt-secret\x07\r\n\x1b]133;D;0\x07");
        QCoreApplication::processEvents();

        // 5. Echo-off input on a normal `$ ` prompt: user types printable characters without echo,
        //    followed by explicit 133;C cmdline_url command text -> never recorded to memory or disk.
        emitPrompt(u"/work"_s);
        shellState_->echo = false;
        typeText(u"echo-off-secret"_s);
        shellState_->callbacks.received("\x1b]133;C;cmdline_url=echo-off-secret\x07\r\n\x1b]133;D;0\x07");
        QCoreApplication::processEvents();
        shellState_->echo = true;

        // 6. Mark mode dismisses an open popup and passes Ctrl+Space out of autocomplete.
        emitPrompt(u"/work"_s);
        typeText(u"git"_s);
        QTRY_VERIFY(popup() && popup()->isVisible());
        pane_->view().startMarking();
        QTRY_VERIFY(!popup());
        pane_->view().stopMarking();

        // 7. Broadcasting suppresses popup, lets Ctrl+Space pass NUL through, and never records commands.
        TerminalPane other(std::make_unique<TerminalSession>(
            terminal_core::Options(),
            [](const terminal_core::Size&, TerminalTransport::Callbacks, QString*) { return nullptr; }));
        pane_->setCompanions({pane_, &other});
        QVERIFY(pane_->session().broadcasting());
        emitPrompt(u"/work"_s);
        shellState_->callbacks.received("secret-broadcast-cmd\x1b]133;C\x07\r\n\x1b]133;D;0\x07");
        emitPrompt(u"/work"_s);
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());
        pane_->setCompanions({});

        // Verify none of the three secrets appear in memory or in persisted history files on disk.
        for (const QString& prefix : {u"pw-prompt"_s, u"echo-off"_s, u"secret-broadcast"_s}) {
            emitPrompt(u"/work"_s);
            shellState_->callbacks.received(prefix.toUtf8());
            QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
            QTest::qWait(60);
            QVERIFY2(!popup(), qPrintable(prefix));
        }
        // Record a normal command, flush history cleanly before reading files on Windows
        // (polling a file while JsonFileWriter replaces it can trigger a sharing violation).
        recordCommand(u"normal-visible-cmd"_s, u"/work"_s, 0);
        emitPrompt(u"/work"_s);
        shellState_->callbacks.received("normal-vis");
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QSignalSpy releasedSpy(autocomplete_.get(), &TerminalAutocomplete::released);
        ownSettings_.insert(u"terminal.autocomplete.enabled"_s, false);
        autocomplete_->refreshSettings();
        QCOMPARE(releasedSpy.count(), 1);
        QTRY_VERIFY(readAllHistoryFiles(historyDir_->path()).contains("normal-visible-cmd"));
        const QByteArray onDisk = readAllHistoryFiles(historyDir_->path());
        QVERIFY(!onDisk.contains("pw-prompt-secret"));
        QVERIFY(!onDisk.contains("echo-off-secret"));
        QVERIFY(!onDisk.contains("secret-broadcast-cmd"));
    }

    void disconnectReleasesSessionAndCancelsInFlightQueries()
    {
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        QSignalSpy releasedSpy(autocomplete_.get(), &TerminalAutocomplete::released);

        std::stop_token inFlightStop;
        commandHandler_ = [&](const QStringList&, const QString&, const std::stop_token& stop, auto) {
            inFlightStop = stop;
        };
        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        typeText(u"git tag "_s);
        QTRY_VERIFY(inFlightStop.stop_possible());
        QVERIFY(!inFlightStop.stop_requested());

        // Disconnecting releases the completion session and cancels the in-flight query.
        shellState_->callbacks.ended({std::nullopt, u"Connection lost"_s, TransportEnd::Network::Lost});
        QTRY_COMPARE(releasedSpy.count(), 1);
        QVERIFY(inFlightStop.stop_requested());
    }

    void manualWithoutOsc133AndAsyncDynamicSpecCommand()
    {
        {
            CommandHistory seed(historyDir_->path());
            QVERIFY(seed.record(hostName_, {.command = u"docker compose ps"_s, .directory = u"/work"_s}));
        }
        setSetting(u"terminal.autocomplete.enabled"_s, true);

        // Without OSC 133: auto does not pop up, Ctrl+Space loads history asynchronously and opens popup.
        shellState_->callbacks.received("\r\ndev@box:~$ docker ");
        QTest::qWait(150);
        QVERIFY(!popup());
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QCOMPARE(popup()->property("rows").toList().first().toMap().value(u"text"_s).toString(),
                 u"docker compose ps"_s);
        QTest::keyClick(pane_->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());

        // Dynamic spec command (`git tag `) runs asynchronously through runCommand and never writes to terminal.
        std::function<void(CommandCompletion::CommandResult)> deliverTags;
        QStringList ranCommand;
        commandHandler_ = [&](const QStringList& cmd, const QString&, const std::stop_token&, auto done) {
            ranCommand = cmd;
            deliverTags = std::move(done);
        };
        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        shellState_->received.clear();
        shellState_->line = u"git tag v"_s;
        shellState_->callbacks.received("git tag v");
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(bool(deliverTags));
        QCOMPARE(ranCommand.first(), u"git"_s);
        QCOMPARE(shellState_->received, QByteArray());

        deliverTags({.lines = {u"v2.0.0"_s, u"v1.9.0"_s}});
        QTRY_VERIFY(popup() && popup()->isVisible());
        const QVariantList tagRows = popup()->property("rows").toList();
        QCOMPARE(tagRows.size(), 2);
        QCOMPARE(tagRows.at(0).toMap().value(u"text"_s).toString(), u"v2.0.0"_s);
    }

    void commandsStayOutOfMainMenuAndClearHistory()
    {
        for (const QString& id : {u"terminal.autocomplete.open"_s,
                                  u"terminal.autocomplete.clearHistory"_s,
                                  u"terminal.autocomplete.clearHostHistory"_s}) {
            const Command* cmd = manager_->commands().find(id);
            QVERIFY2(cmd != nullptr, qPrintable(id));
            QVERIFY2(cmd->menuPath.isEmpty(), qPrintable(id));
        }

        setSetting(u"terminal.autocomplete.enabled"_s, true);
        hostName_ = u"ssh:host-a:22"_s;
        recordCommand(u"alpha-only-cmd"_s, u"/a"_s, 0);
        hostName_ = u"ssh:host-b:22"_s;
        recordCommand(u"beta-only-cmd"_s, u"/b"_s, 0);
        QTRY_VERIFY(readAllHistoryFiles(historyDir_->path()).contains("alpha-only-cmd")
                    && readAllHistoryFiles(historyDir_->path()).contains("beta-only-cmd"));

        // Clear current host (host-b) only; wait for async completion status before checking disk
        // so Windows file reads never race with background deletion.
        QSignalSpy statusSpy(manager_.get(), SIGNAL(statusChanged(WindowId)));
        QVERIFY(statusSpy.isValid());
        QVERIFY(manager_->execute(u"terminal.autocomplete.clearHostHistory"_s, {}, window_));
        QTRY_COMPARE(statusSpy.count(), 1);
        const QByteArray afterHostClear = readAllHistoryFiles(historyDir_->path());
        QVERIFY(!afterHostClear.contains("beta-only-cmd"));
        QVERIFY(afterHostClear.contains("alpha-only-cmd"));
        emitPrompt(u"/b"_s);
        shellState_->callbacks.received("beta-only");
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTest::qWait(60);
        QVERIFY(!popup());

        // host-a still has its history until clearHistory clears all hosts.
        hostName_ = u"ssh:host-a:22"_s;
        emitPrompt(u"/a"_s);
        shellState_->callbacks.received("alpha-only");
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QTest::keyClick(pane_->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());

        statusSpy.clear();
        QVERIFY(manager_->execute(u"terminal.autocomplete.clearHistory"_s, {}, window_));
        QTRY_COMPARE(statusSpy.count(), 1);
        QVERIFY(QDir(historyDir_->path()).entryList({u"host-*.json"_s}, QDir::Files).isEmpty());
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTest::qWait(60);
        QVERIFY(!popup());
    }

    void shellIntegrationOffIgnoresOsc133AndUsesManualOnly()
    {
        {
            CommandHistory seed(historyDir_->path());
            QVERIFY(seed.record(hostName_, {.command = u"git status"_s, .directory = u"/work"_s}));
        }
        bool listedDirectory = false;
        listDirectoryHandler_ = [&](const QString&, const QString&, const std::stop_token&, auto done) {
            listedDirectory = true;
            done({.entries = {{.name = u"git-notes.txt"_s, .isDirectory = false}}});
        };
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        setSetting(u"terminal.autocomplete.inlineHint"_s, true);
        setSetting(u"terminal.autocomplete.shellIntegration"_s, u"off"_s);

        // Even with OSC 133 prompt marks, Off suppresses auto-popup, inline hint and history recording.
        shellState_->echo = true;
        emitPrompt(u"/work"_s);
        typeText(u"git st"_s);
        QTest::qWait(150);
        QVERIFY(!popup());
        QVERIFY(!hint());

        // Finished OSC 133 command must not be recorded when shellIntegration is Off.
        recordCommand(u"never-recorded-when-off"_s, u"/work"_s, 0);
        QTest::qWait(60);
        QVERIFY(!readAllHistoryFiles(historyDir_->path()).contains("never-recorded-when-off"));

        // Manual Ctrl+Space still works using the cursor row without listing paths or specs.
        emitPrompt(u"/work"_s);
        shellState_->line = u"git st"_s;
        shellState_->callbacks.received("git st");
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());
        const QVariantList rows = popup()->property("rows").toList();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().toMap().value(u"text"_s).toString(), u"git status"_s);
        QVERIFY(!listedDirectory);
        QTest::keyClick(pane_->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());

        // While an OSC 133 command is running (between 133;C and 133;D), Off must not open
        // ordinary history completion even on manual Ctrl+Space.
        emitPrompt(u"/work"_s);
        shellState_->callbacks.received("sleep 10\x1b]133;C\x07git st");
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());

        // Off must also disable automatic password popups while still allowing manual Ctrl+Space.
        credentialsEnabled_ = true;
        hostCredentials_[hostName_] = {{{u"password/dev@box:22"_s, u"dev@box"_s, u"Saved password"_s}, u"OffModeSecret"_s}};
        autocomplete_->syncPane(pane_, paneId_);
        shellState_->callbacks.received("\r\nPassword: ");
        QTest::qWait(220);
        QVERIFY(!popup());
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QCOMPARE(popup()->property("rows").toList().first().toMap().value(u"text"_s).toString(), u"dev@box"_s);
    }

    void passwordPromptNeverAutoSendsAndHidesPlaintextFromUiAndLogs()
    {
        const QString firstSecret = u"VaultPass-Alpha-7419!"_s;
        const QString secondSecret = u"VaultPass-Beta-8520!"_s;
        credentialsEnabled_ = true;
        hostCredentials_[hostName_] = {
            {{u"password/dev@box:22"_s, u"dev@box"_s, u"Saved password"_s}, firstSecret},
            {{u"password/root@box:22"_s, u"root@box"_s, u"Saved password"_s}, secondSecret},
        };
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        setSetting(u"terminal.autocomplete.inlineHint"_s, true);
        autocomplete_->syncPane(pane_, paneId_);

        // Capture all Qt logs to verify plaintext never reaches debug/info/warning output.
        static QStringList* capturedLogsPtr = nullptr;
        QStringList capturedLogs;
        capturedLogsPtr = &capturedLogs;
        const QtMessageHandler prevHandler = qInstallMessageHandler([](QtMsgType, const QMessageLogContext&, const QString& msg) {
            if (capturedLogsPtr)
                capturedLogsPtr->append(msg);
        });
        const auto restoreHandler = qScopeGuard([prevHandler] {
            qInstallMessageHandler(prevHandler);
            capturedLogsPtr = nullptr;
        });

        // Start text session log first.
        QTemporaryDir logDir;
        QVERIFY(logDir.isValid());
        const QString textLogPath = logDir.filePath(u"session-text.log"_s);
        QString logErr;
        QVERIFY2(pane_->session().startLog({.path = textLogPath, .raw = false}, &logErr), qPrintable(logErr));

        // Simulate `sudo` printing a password prompt after 133;C.
        emitPrompt(u"/work"_s);
        shellState_->callbacks.received("sudo ls\r\n\x1b]133;C\x07[sudo] password for dev: ");
        QTRY_VERIFY(popup() && popup()->isVisible());
        QVERIFY(!hint());

        // Popup must list credential names only; plaintext must never appear anywhere in UI rows.
        const QVariantList rows = popup()->property("rows").toList();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toMap().value(u"text"_s).toString(), u"dev@box"_s);
        QCOMPARE(rows.at(0).toMap().value(u"symbol"_s).toString(), u"key"_s);
        QCOMPARE(rows.at(1).toMap().value(u"text"_s).toString(), u"root@box"_s);
        for (const QVariant& item : rows) {
            const QVariantMap map = item.toMap();
            for (auto it = map.cbegin(); it != map.cend(); ++it) {
                const QString value = it.value().toString();
                QVERIFY(!value.contains(firstSecret));
                QVERIFY(!value.contains(secondSecret));
            }
        }

        // Never auto-sends: waiting, Esc, Enter, typing, or losing focus must not send the secret.
        shellState_->received.clear();
        QTest::qWait(200);
        QVERIFY(shellState_->received.isEmpty());

        QTest::keyClick(pane_->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());
        QVERIFY(shellState_->received.isEmpty());

        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());
        QTest::keyClick(pane_->window(), Qt::Key_Return);
        QTRY_VERIFY(!popup());
        QCOMPARE(shellState_->received, "\r"_ba);

        shellState_->received.clear();
        QTest::keyClick(pane_->window(), Qt::Key_Space, Qt::ControlModifier);
        QTRY_VERIFY(popup() && popup()->isVisible());
        typeText(u"z"_s);
        QTRY_VERIFY(!popup());
        QCOMPARE(shellState_->received, "z"_ba);

        shellState_->received.clear();
        shellState_->callbacks.received("\r\n[sudo] password for dev: ");
        QTRY_VERIFY(popup() && popup()->isVisible());
        QFocusEvent focusOut(QEvent::FocusOut);
        QCoreApplication::sendEvent(&pane_->view(), &focusOut);
        QTRY_VERIFY(!popup());
        QVERIFY(shellState_->received.isEmpty());
        pane_->view().forceActiveFocus();

        // Nothing is chosen in a list that came by itself: Tab belongs to the program.
        shellState_->callbacks.received("\r\n[sudo] password for dev: ");
        QTRY_VERIFY(popup() && popup()->isVisible());
        verifyKeyBytes(Qt::Key_Tab, Qt::NoModifier, "\t"_ba);
        QTRY_VERIFY(!popup());

        // A chosen one is written by Tab, without Enter.
        shellState_->callbacks.received("\r\n[sudo] password for dev: ");
        QTRY_VERIFY(popup() && popup()->isVisible());
        QTest::keyClick(pane_->window(), Qt::Key_Down);
        shellState_->received.clear();
        QTest::keyClick(pane_->window(), Qt::Key_Tab);
        QTRY_VERIFY(!popup());
        QVERIFY(shellState_->received == firstSecret.toUtf8());
        QVERIFY(!shellState_->received.contains('\r'));
        QTest::qWait(200);
        QVERIFY(!popup());

        // Switch to raw session log and verify explicit click selection on second credential.
        pane_->session().stopLog();
        const QString rawLogPath = logDir.filePath(u"session-raw.log"_s);
        QVERIFY2(pane_->session().startLog({.path = rawLogPath, .raw = true}, &logErr), qPrintable(logErr));

        shellState_->callbacks.received("\r\nPassword: ");
        QTRY_VERIFY(popup() && popup()->isVisible());
        QQuickItem* row1 = nullptr;
        QTRY_VERIFY((row1 = itemNamed(popup(), u"TerminalAutocompleteRow/1"_s)) && row1->width() > 0 && row1->height() > 0);
        QVERIFY(QQuickTest::qWaitForPolish(pane_->window()));
        shellState_->received.clear();
        const QPoint center = row1->mapToScene(QPointF(row1->width() / 2, row1->height() / 2)).toPoint();
        QTest::mouseClick(pane_->window(), Qt::LeftButton, Qt::NoModifier, center);
        QTRY_VERIFY(!popup());
        QVERIFY(shellState_->received == secondSecret.toUtf8());

        // Flush logs and verify zero plaintext leakage across session logs, history files, and Qt logs.
        shellState_->callbacks.received("\r\n\x1b]133;D;0\x07");
        pane_->session().stopLog();
        const auto readBytes = [](const QString& path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const QByteArray textLog = readBytes(textLogPath);
        const QByteArray rawLog = readBytes(rawLogPath);
        QVERIFY(textLog.contains("[sudo] password for dev:"));
        QVERIFY(rawLog.contains("Password:"));
        const QByteArray historyFiles = readAllHistoryFiles(historyDir_->path());
        const QString allQtLogs = capturedLogs.join(u'\n');
        for (const QString& secret : {firstSecret, secondSecret}) {
            const QByteArray secretUtf8 = secret.toUtf8();
            QVERIFY(!textLog.contains(secretUtf8));
            QVERIFY(!rawLog.contains(secretUtf8));
            QVERIFY(!historyFiles.contains(secretUtf8));
            QVERIFY(!allQtLogs.contains(secret));
        }
    }

    void passwordPromptDoesNotListCredentialsFromOtherHost()
    {
        const QString hostA = u"ssh:alice@host-a:22"_s;
        const QString hostB = u"ssh:bob@host-b:22"_s;
        const QString secretA = u"HostA-Only-Secret-111"_s;
        const QString secretB = u"HostB-Only-Secret-222"_s;
        credentialsEnabled_ = true;
        hostCredentials_[hostA] = {{{u"password/alice@host-a:22"_s, u"alice@host-a"_s, u"Saved password"_s}, secretA}};
        setSetting(u"terminal.autocomplete.enabled"_s, true);

        // On Host B (no saved credentials), even a prompt naming Host A must not list Host A's credential.
        hostName_ = hostB;
        autocomplete_->syncPane(pane_, paneId_);
        shellState_->callbacks.received("\r\nalice@host-a's password: ");
        QTest::qWait(220);
        QVERIFY(!popup());
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());

        // ssh from Host B to another server: what is saved for Host B is not meant for it.
        hostCredentials_[hostB] = {{{u"password/bob@host-b:22"_s, u"bob@host-b"_s, u"Saved password"_s}, secretB}};
        shellState_->callbacks.received("\r\nalice@host-a's password: ");
        QTest::qWait(220);
        QVERIFY(!popup());
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());

        // Only what belongs to Host B appears.
        shellState_->callbacks.received("\r\nPassword: ");
        QTRY_VERIFY(popup() && popup()->isVisible());
        const QVariantList rows = popup()->property("rows").toList();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().toMap().value(u"text"_s).toString(), u"bob@host-b"_s);
        QTest::keyClick(pane_->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());

        // If the host changes while a password popup is open, accepting refuses to send.
        hostName_ = hostA;
        autocomplete_->syncPane(pane_, paneId_);
        shellState_->callbacks.received("\r\nPassword: ");
        QTRY_VERIFY(popup() && popup()->isVisible());
        QCOMPARE(popup()->property("rows").toList().first().toMap().value(u"text"_s).toString(), u"alice@host-a"_s);
        QTest::keyClick(pane_->window(), Qt::Key_Down);
        hostName_ = hostB;
        shellState_->received.clear();
        QTest::keyClick(pane_->window(), Qt::Key_Tab);
        QTRY_VERIFY(!popup());
        QVERIFY(shellState_->received.isEmpty());
    }

    void passwordPromptSuppressesWhenEchoIsOn()
    {
        credentialsEnabled_ = true;
        hostCredentials_[hostName_] = {{{u"password/dev@box:22"_s, u"dev@box"_s, u"Saved password"_s}, u"EchoGuard-Secret"_s}};
        setSetting(u"terminal.autocomplete.enabled"_s, true);
        autocomplete_->syncPane(pane_, paneId_);

        // 1. Active OSC 133 shell prompt (echo is on at normal shell prompts).
        shellState_->callbacks.received("\r\n\x1b]133;A\x07[sudo] password for dev: \x1b]133;B\x07");
        QTest::qWait(220);
        QVERIFY(!popup());
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());

        // 2. ANSI local echo mode (SRM reset = local echo on) suppresses listing; turning it off allows it.
        shellState_->callbacks.received("\x1b]133;C\x07\x1b[12l\r\nPassword: ");
        QTest::qWait(220);
        QVERIFY(!popup());
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());

        shellState_->callbacks.received("\x1b[12h\r\nPassword: ");
        QTRY_VERIFY(popup() && popup()->isVisible());
        QTest::keyClick(pane_->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup());

        // 3. Observed echoed typing on the current row (e.g. user typing into `cat` with echo on).
        shellState_->echo = true;
        shellState_->callbacks.received("\r\n");
        typeText(u"password: "_s);
        QTest::qWait(220);
        QVERIFY(!popup());
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());
        shellState_->echo = false;

        // 4. Non-integrated line with shell prompt prefix (`$ echo password: `).
        shellState_->callbacks.received("\r\ndev@box:~$ echo password: ");
        QTest::qWait(220);
        QVERIFY(!popup());
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());

        // 5. Text after cursor suppresses listing.
        shellState_->callbacks.received("\r\nPassword: abc\x1b[3D");
        QTest::qWait(220);
        QVERIFY(!popup());
        verifyKeyBytes(Qt::Key_Space, Qt::ControlModifier, QByteArray("\0", 1));
        QVERIFY(!popup());
    }

private:
    void setSetting(const QString& id, const QJsonValue& value)
    {
        QString error;
        QVERIFY2(manager_->settings().setValue(id, value, &error), qPrintable(error));
    }

    void emitPrompt(const QString& dir)
    {
        shellState_->line.clear();
        shellState_->callbacks.received(
            "\r\n\x1b]7;file://box" + dir.toUtf8() + "\x07\x1b]133;A\x07$ \x1b]133;B\x07");
    }

    void recordCommand(const QString& command, const QString& dir, int exitCode)
    {
        emitPrompt(dir);
        shellState_->callbacks.received(
            command.toUtf8() + "\x1b]133;C\x07\r\n\x1b]133;D;" + QByteArray::number(exitCode) + "\x07");
        QCoreApplication::processEvents();
    }

    void typeText(const QString& text)
    {
        for (const QChar ch : text) {
            const Qt::Key key = static_cast<Qt::Key>(ch.toUpper().unicode());
            QTest::keyClick(pane_->window(), key, ch.isUpper() ? Qt::ShiftModifier : Qt::NoModifier);
        }
    }

    void verifyKeyBytes(Qt::Key key, Qt::KeyboardModifiers mods, const QByteArray& expected)
    {
        shellState_->received.clear();
        QTest::keyClick(pane_->window(), key, mods);
        QCOMPARE(shellState_->received, expected);
    }

    [[nodiscard]] QQuickItem* popup() const { return itemNamed(pane_, u"TerminalAutocompletePopup"_s); }
    [[nodiscard]] QQuickItem* hint() const { return itemNamed(pane_, u"TerminalAutocompleteHint"_s); }

    std::unique_ptr<QTemporaryDir> historyDir_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<TerminalAutocomplete> autocomplete_;
    std::shared_ptr<FakeShell::State> shellState_;
    QJsonObject ownSettings_;
    QString hostName_;
    QList<CommandCompletion::DirectoryEntry> directoryEntries_;
    CommandCompletion::ListDirectory listDirectoryHandler_;
    CommandCompletion::FetchRemoteHistory fetchRemoteHistoryHandler_;
    CommandCompletion::RunCommand commandHandler_;
    struct StoredCredential {
        TerminalAutocomplete::SavedCredential meta;
        QString secret;
    };
    QHash<QString, QList<StoredCredential>> hostCredentials_;
    bool credentialsEnabled_ = false;
    int makeSessionCalls_ = 0;
    WindowId window_;
    PaneId paneId_;
    TerminalPane* pane_ = nullptr;
};

QTEST_MAIN(TerminalAutocompleteTest)
#include "terminal_autocomplete_test.moc"
