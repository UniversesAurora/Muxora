#include "page_items.hpp"
#include "snippet_bar.hpp"
#include "terminal_macros.hpp"
#include "terminal_snippets.hpp"

#include "terminal/terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>

#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QtQuickTest/quicktest.h>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

namespace {

struct Endpoint {
    TerminalPane* pane = nullptr;
    TerminalTransport::Callbacks callbacks;
    QByteArray received;
    bool takes = true;
};

class FakeProgram final : public TerminalTransport {
public:
    explicit FakeProgram(Endpoint& endpoint) : endpoint_(endpoint) {}
    Protocol protocol() const override { return Protocol::Local; }
    bool write(QByteArrayView bytes) override
    {
        if (endpoint_.takes)
            endpoint_.received += bytes;
        return endpoint_.takes;
    }
    void resize(const terminal_core::Size&) override {}
    void close() override {}

private:
    Endpoint& endpoint_;
};

} // namespace

class TerminalSnippetsTest final : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        write({{{u"name"_s, u"disk"_s}, {u"text"_s, u"df -h"_s}},
               {{u"name"_s, u"restart"_s}, {u"text"_s, u"service ${service:api} restart"_s}, {u"folder"_s, u"ops"_s}},
               {{u"name"_s, u"draft"_s}, {u"text"_s, u"git commit"_s}, {u"enter"_s, false}},
               {{u"name"_s, u"queue"_s}, {u"text"_s, u"squeue"_s}, {u"hosts"_s, QJsonArray{u"cluster"_s}}}});
        windows_ = std::make_unique<WindowManager>();
        TerminalSnippets::declareSettings(windows_->settings());
        workspace_ = std::make_unique<QuickWorkspace>(*windows_);
        // The title of the tab stands for the host.
        workspace_->setContentFactory([this](const TabOptions& options, PaneId id) -> QQuickItem* {
            auto endpoint = std::make_shared<Endpoint>();
            endpoints_.insert(id, endpoint);
            auto* pane = new TerminalPane(std::make_unique<TerminalSession>(
                terminal_core::Options(), [endpoint](const terminal_core::Size&, TerminalTransport::Callbacks callbacks, QString*) {
                    endpoint->callbacks = std::move(callbacks);
                    if (endpoint->callbacks.opened)
                        endpoint->callbacks.opened();
                    return std::make_unique<FakeProgram>(*endpoint);
                }));
            pane->setProperty("host", options.title);
            endpoint->pane = pane;
            return pane;
        });
        snippets_ = std::make_unique<TerminalSnippets>(*windows_, *workspace_, QuickWorkspace::engine(), directory_->path(),
                                                       [](const TerminalPane& pane) {
                                                           const QString host = pane.property("host").toString();
                                                           return TerminalSnippets::Place{{host}, host};
                                                       });
        window_ = windows_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(900, 600)});
    }

    void cleanup()
    {
        workspace_.reset();
        snippets_.reset();
        windows_.reset();
        endpoints_.clear();
        directory_.reset();
    }

    void sendsTheSnippetThatIsNamed_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("with Enter") << u"disk"_s << "df -h\r"_ba;
        QTest::newRow("without Enter") << u"draft"_s << "git commit"_ba;
        QTest::newRow("unknown") << u"nothing"_s << QByteArray();
    }

    void sendsTheSnippetThatIsNamed()
    {
        QFETCH(QString, name);
        QFETCH(QByteArray, expected);
        const PaneId pane = openTerminal(u"local"_s);
        windows_->execute(u"terminal.sendSnippet"_s, {{u"snippet"_s, name}}, window_);
        QCOMPARE(endpoints_.value(pane)->received, expected);
    }

    void asksForWhatIsMissingBeforeItSends()
    {
        const PaneId pane = openTerminal(u"local"_s);
        QVERIFY(windows_->execute(u"terminal.sendSnippet"_s, {{u"snippet"_s, u"ops/restart"_s}}, window_));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = openDialog(u"SnippetValuesDialog"_s)));
        QCOMPARE(endpoints_.value(pane)->received, QByteArray());
        accept(dialog);
        QTRY_COMPARE(endpoints_.value(pane)->received, "service api restart\r"_ba);
    }

    // It may be another computer by then.
    void sendsNothingToAConnectionThatIsNew()
    {
        const PaneId pane = openTerminal(u"local"_s);
        QVERIFY(windows_->execute(u"terminal.sendSnippet"_s, {{u"snippet"_s, u"ops/restart"_s}}, window_));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = openDialog(u"SnippetValuesDialog"_s)));
        TerminalSession& session = endpoints_.value(pane)->pane->session();
        session.hangUp();
        session.start(endpoints_.value(pane)->pane->view().gridSize());
        QVERIFY(session.running());
        accept(dialog);
        QTRY_VERIFY(!openDialog(u"SnippetValuesDialog"_s));
        QCOMPARE(endpoints_.value(pane)->received, QByteArray());
    }

    // The typed text has to stay until it is clear what comes in its place.
    void replacesWhatWasTypedOnceEverythingIsFilledIn()
    {
        const PaneId pane = openTerminal(u"local"_s);
        QVERIFY(snippets_->send(pane, {.name = u"restart"_s, .text = u"service ${service:api} restart"_s}, false, 3));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = openDialog(u"SnippetValuesDialog"_s)));
        QCOMPARE(endpoints_.value(pane)->received, QByteArray());
        accept(dialog);
        QTRY_COMPARE(endpoints_.value(pane)->received, "\x7f\x7f\x7fservice api restart"_ba);
    }

    // Otherwise a command for one machine is a click away on another.
    void barHasOnlyWhatIsForTheTerminalInFront()
    {
        openTerminal(u"local"_s);
        SnippetBar* bar = showBar();
        QVERIFY(bar);
        QTRY_COMPARE(shownBy(*bar), (QStringList{u"disk"_s, u"restart"_s, u"draft"_s}));
        openTerminal(u"cluster"_s);
        QTRY_COMPARE(shownBy(*bar), (QStringList{u"disk"_s, u"restart"_s, u"draft"_s, u"queue"_s}));
        bar->setGroup(u"ops"_s);
        QTRY_COMPARE(shownBy(*bar), (QStringList{u"restart"_s}));
    }

    void clickInTheBarSends()
    {
        const PaneId pane = openTerminal(u"local"_s);
        QVERIFY(showBar());
        QQuickItem* button = nullptr;
        QTRY_VERIFY((button = item(u"Snippet/disk"_s)) && button->isVisible() && button->width() > 0);
        QVERIFY(QQuickTest::qWaitForPolish(workspace_->window(window_)));
        QTest::mouseClick(workspace_->window(window_), Qt::LeftButton, {}, button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_COMPARE(endpoints_.value(pane)->received, "df -h\r"_ba);
    }

    void contextMenuInTheBarInsertsWithoutEnter()
    {
        const PaneId pane = openTerminal(u"local"_s);
        QVERIFY(showBar());
        QQuickItem* button = nullptr;
        QTRY_VERIFY((button = item(u"Snippet/disk"_s)) && button->isVisible() && button->width() > 0);
        QQuickWindow* view = workspace_->window(window_);
        QVERIFY(QQuickTest::qWaitForPolish(view));
        QTest::mouseClick(view, Qt::RightButton, {}, button->mapToScene(button->boundingRect().center()).toPoint());
        auto* menu = view->contentItem()->findChild<QObject*>(u"SnippetMenu"_s);
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem* entry = itemNamed(menu->property("contentItem").value<QQuickItem*>(), u"SnippetInsert"_s);
        QVERIFY(entry);
        QTRY_VERIFY(entry->window() && QQuickTest::qWaitForPolish(entry->window()));
        QTest::mouseClick(entry->window(), Qt::LeftButton, {}, entry->mapToScene(entry->boundingRect().center()).toPoint());
        QTRY_COMPARE(endpoints_.value(pane)->received, "df -h"_ba);
    }

    // Programs use these keys too.
    void keysOfTheBarAreForTheProgramWhileItIsHidden()
    {
        const PaneId pane = openTerminal(u"local"_s);
        Endpoint& endpoint = *endpoints_.value(pane);
        QQuickWindow* view = workspace_->window(window_);
        endpoint.pane->view().forceActiveFocus();
        QTRY_VERIFY(endpoint.pane->view().hasActiveFocus());
        QTest::keyClick(view, Qt::Key_F1, Qt::ControlModifier);
        QTRY_COMPARE(endpoint.received, "\x1b[1;5P"_ba);
        endpoint.received.clear();

        QVERIFY(showBar());
        QTRY_VERIFY(item(u"Snippet/disk"_s) && item(u"Snippet/disk"_s)->isVisible());
        endpoint.pane->view().forceActiveFocus();
        QTRY_VERIFY(endpoint.pane->view().hasActiveFocus());
        QTest::keyClick(view, Qt::Key_F1, Qt::ControlModifier);
        QTRY_COMPARE(endpoint.received, "df -h\r"_ba);
        endpoint.received.clear();
        QTest::keyClick(view, Qt::Key_F12, Qt::ControlModifier); // There is no twelfth.
        QTRY_COMPARE(endpoint.received, "\x1b[24;5~"_ba);
    }

    void playsWhatWasTypedAndKeepsItAsASnippet()
    {
        TerminalMacros macros(*windows_, *workspace_, *snippets_);
        const PaneId pane = openTerminal(u"local"_s);
        Endpoint& endpoint = *endpoints_.value(pane);
        QVERIFY(windows_->execute(u"terminal.macro.record"_s, {}, window_));
        endpoint.pane->session().terminal()->access([](terminal_core::Terminal& terminal) { terminal.sendText(u"make\r"_s); });
        QVERIFY(windows_->execute(u"terminal.macro.record"_s, {}, window_));
        endpoint.received.clear();
        QVERIFY(windows_->execute(u"terminal.macro.play"_s, {{u"times"_s, 2}}, window_));
        QTRY_COMPARE(endpoint.received, "make\rmake\r"_ba);

        endpoint.received.clear();
        endpoint.takes = false; // As one that has stopped reading.
        QVERIFY(windows_->execute(u"terminal.macro.play"_s, {{u"times"_s, 3}}, window_));
        endpoint.takes = true;
        QVERIFY(windows_->execute(u"terminal.macro.play"_s, {}, window_));
        QTRY_COMPARE(endpoint.received, "make\r"_ba);

        QVERIFY(windows_->execute(u"terminal.macro.save"_s, {}, window_));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = openDialog(u"SnippetDialog"_s)));
        enterName(dialog, "build");
        accept(dialog);
        QTRY_VERIFY(!named(u"build"_s).name.isEmpty());
        endpoint.received.clear();
        QVERIFY(windows_->execute(u"terminal.sendSnippet"_s, {{u"snippet"_s, u"build"_s}}, window_));
        QCOMPARE(endpoint.received, "make\r"_ba);
    }

    void shortcutIsForOneOfTheSameName()
    {
        write({{{u"name"_s, u"log"_s}, {u"text"_s, u"one"_s}, {u"folder"_s, u"a"_s}},
               {{u"name"_s, u"log"_s}, {u"text"_s, u"two"_s}, {u"folder"_s, u"b"_s}}});
        openTerminal(u"local"_s);
        QTRY_COMPARE(snippets_->snippetsFor(window_).size(), 2);
        const QKeySequence keys(u"Ctrl+Alt+L"_s);
        QVERIFY(windows_->commands().setBindings(u"terminal.sendSnippet"_s,
                                                 {{keys, {{u"snippet"_s, u"log"_s}}, u"terminalFocus"_s, BindingSource::User}}));
        QCOMPARE(snippets_->keysOf(snippets_->snippetsFor(window_).first()), keys); // The one that it sends.
        QVERIFY(snippets_->keysOf(snippets_->snippetsFor(window_).last()).isEmpty());
    }

    void shortcutStaysWithASnippetThatIsRenamedAndGoesWithIt()
    {
        openTerminal(u"local"_s);
        const QKeySequence keys(u"Ctrl+Alt+D"_s);
        QVERIFY(windows_->commands().setBindings(u"terminal.sendSnippet"_s,
                                                 {{keys, {{u"snippet"_s, u"disk"_s}}, u"terminalFocus"_s, BindingSource::User}}));
        snippets_->edit(window_, named(u"disk"_s));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = openDialog(u"SnippetDialog"_s)));
        enterName(dialog, "disks");
        accept(dialog);
        QTRY_COMPARE(snippets_->keysOf(named(u"disks"_s)), keys);

        snippets_->askToRemove(window_, named(u"disks"_s));
        QTRY_VERIFY((dialog = openDialog(u"RemoveSnippetDialog"_s)));
        accept(dialog);
        QTRY_VERIFY(windows_->commands().bindings(u"terminal.sendSnippet"_s).isEmpty());
        QVERIFY(named(u"disks"_s).name.isEmpty());
    }

private:
    void write(const QList<QJsonObject>& snippets)
    {
        QJsonArray list;
        for (const QJsonObject& snippet : snippets)
            list.append(snippet);
        QFile file(directory_->filePath(u"snippets.json"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write(QJsonDocument(list).toJson()) > 0);
    }

    PaneId openTerminal(const QString& host)
    {
        const TabId tab = windows_->addTab(window_, {host, u"terminal.local"_s});
        const PaneId pane = windows_->model().tab(tab)->activePane;
        [&] { QTRY_VERIFY(endpoints_.value(pane) && endpoints_.value(pane)->pane && endpoints_.value(pane)->pane->session().running()); }();
        return pane;
    }

    SnippetBar* showBar()
    {
        if (!windows_->execute(u"terminal.snippetBar"_s, {}, window_))
            return nullptr;
        return workspace_->window(window_)->contentItem()->findChild<SnippetBar*>();
    }

    [[nodiscard]] Snippet named(const QString& name) const // Empty when there is none.
    {
        for (const Snippet& snippet : snippets_->snippetsFor(window_)) {
            if (snippet.name == name)
                return snippet;
        }
        return {};
    }

    [[nodiscard]] QQuickItem* item(const QString& name) const { return itemNamed(workspace_->window(window_)->contentItem(), name); }

    static QStringList shownBy(const SnippetBar& bar)
    {
        QStringList names;
        for (const QVariant& row : bar.snippets())
            names << row.toMap().value(u"name"_s).toString();
        return names;
    }

    static QQuickWindow* openDialog(const QString& name)
    {
        for (QWindow* top : QGuiApplication::topLevelWindows()) {
            if (top->isVisible() && top->objectName() == name)
                return qobject_cast<QQuickWindow*>(top);
        }
        return nullptr;
    }

    static void enterName(QQuickWindow* dialog, const QByteArray& name)
    {
        QQuickItem* field = itemNamed(dialog->contentItem(), u"SnippetName"_s);
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus()); // What is in it is selected then.
        for (const char letter : name)
            QTest::keyClick(dialog, letter);
    }

    static void accept(QQuickWindow* dialog)
    {
        QQuickItem* button = itemNamed(dialog->contentItem(), u"DialogAccept"_s);
        QVERIFY(button && button->isEnabled());
        QMetaObject::invokeMethod(button, "click");
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<WindowManager> windows_;
    std::unique_ptr<TerminalSnippets> snippets_;
    std::unique_ptr<QuickWorkspace> workspace_;
    QHash<PaneId, std::shared_ptr<Endpoint>> endpoints_;
    WindowId window_;
};

QTEST_MAIN(TerminalSnippetsTest)
#include "terminal_snippets_test.moc"
