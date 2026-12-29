// SPDX-License-Identifier: MIT
// How the user changes hosts in the OpenSSH configuration.
#include "config_editor.hpp"
#include "page_items.hpp"
#include "sessions/session_catalog.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>

#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;
using namespace muxora;
using namespace window_system;

class ConfigEditorTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        directory_ = std::make_unique<QTemporaryDir>();
        QVERIFY(directory_->isValid());
        manager_ = std::make_unique<WindowManager>();
        workspace_ = std::make_unique<QuickWorkspace>(*manager_);
        manager_->settings().addCategory({u"ssh"_s, u"SSH"_s});
        ConfigEditor::declareSettings(manager_->settings());
        QVERIFY(manager_->settings().setValue(u"ssh.config.allowEditing"_s, true));
        catalog_ = std::make_unique<SessionCatalog>(directory_->filePath(u"user"_s), directory_->path());
        editor_ = std::make_unique<ConfigEditor>(*manager_, *catalog_, directory_->filePath(u"backups"_s));
        window_ = manager_->createWindow(WindowKind::Workbench, {u"Test"_s, QSize(700, 500)});
        QTRY_VERIFY(workspace_->window(window_));
    }
    void cleanup()
    {
        editor_.reset();
        catalog_.reset();
        workspace_.reset();
        manager_.reset();
        directory_.reset();
    }

    void writesOnlyWhatWasChanged()
    {
        write("# mine\nHost box # here\n  user me\n  Unknown x\n\nHost *\n  Compression yes\n");
        editor_->edit(u"box"_s);
        enter(u"HostDialog"_s, u"Port"_s, u"22x"_s);
        accept(u"HostDialog"_s);
        QVERIFY(dialog(u"HostDialog"_s)); // That is no port.
        enter(u"HostDialog"_s, u"Port"_s, u"2222"_s);
        accept(u"HostDialog"_s);
        QTRY_VERIFY(dialog(u"ConfigChangesDialog"_s));
        QTest::keyClick(dialog(u"ConfigChangesDialog"_s), Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"ConfigChangesDialog"_s));
        QCOMPARE(read(), "# mine\nHost box # here\n  user me\n  Unknown x\n\nHost *\n  Compression yes\n");

        editor_->edit(u"box"_s);
        enter(u"HostDialog"_s, u"Port"_s, u"2222"_s);
        enter(u"HostDialog"_s, u"User"_s, {});
        accept(u"HostDialog"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "# mine\nHost box # here\n  Unknown x\n  Port 2222\n\nHost *\n  Compression yes\n");
    }

    void asksWhatOnlyTheUserKnows_data()
    {
        QTest::addColumn<QByteArray>("before");
        QTest::addColumn<QString>("question");
        QTest::addColumn<int>("choice"); // -1: there is none.
        QTest::addColumn<QByteArray>("after");
        const QByteArray shared = "Host box other\n  Port 1\n";
        QTest::newRow("only this host") << shared << u"SharedBlockDialog"_s << 0 << QByteArray("Host box\n  Port 2222\nHost other\n  Port 1\n");
        QTest::newRow("all that share it") << shared << u"SharedBlockDialog"_s << 1 << QByteArray("Host box other\n  Port 2222\n");
        QTest::newRow("a pattern comes first") << QByteArray("Host b*\n  Port 1\nHost box\n") << u"MoveHostDialog"_s << -1
                                               << QByteArray("Host box\n  Port 2222\nHost b*\n  Port 1\n");
    }
    void asksWhatOnlyTheUserKnows()
    {
        QFETCH(QByteArray, before);
        QFETCH(QString, question);
        QFETCH(int, choice);
        write(before);
        editor_->edit(u"box"_s);
        enter(u"HostDialog"_s, u"Port"_s, u"2222"_s);
        accept(u"HostDialog"_s);
        QTRY_VERIFY(dialog(question) && dialog(question)->isActive());
        if (choice >= 0)
            choose(question, choice);
        accept(question);
        accept(u"ConfigChangesDialog"_s);
        QTEST(read(), "after");
    }

    void addsAHost()
    {
        write("Host *\n  User all\n");
        editor_->create();
        enter(u"HostDialog"_s, u"name"_s, u"a b"_s);
        enter(u"HostDialog"_s, u"HostName"_s, u"10.0.0.1"_s);
        accept(u"HostDialog"_s);
        QVERIFY(dialog(u"HostDialog"_s)); // ssh would take that for two names.
        enter(u"HostDialog"_s, u"name"_s, u"new"_s);
        accept(u"HostDialog"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host new\n  HostName 10.0.0.1\n\nHost *\n  User all\n");
        QTRY_COMPARE(catalog_->hosts().names(), QStringList(u"new"_s));
    }

    // What Muxora keeps for the host stays with it.
    void renamesAHost()
    {
        write("Host box\nHost other\nHost box\n");
        QFile settings(directory_->filePath(u"user/ssh-alias-overrides.json"_s));
        QVERIFY(QDir(directory_->path()).mkpath(u"user"_s) && settings.open(QIODevice::WriteOnly));
        settings.write("{\"box\": {\"settings\": {\"x\": 1}}}");
        settings.close();
        const auto settingsOf = [&](const QString& host) {
            const auto server = catalog_->find(SessionCatalog::hostReference(host));
            return server ? server->settings : QJsonObject();
        };
        QTRY_COMPARE(settingsOf(u"box"_s), (QJsonObject{{u"x"_s, 1}}));
        connect(editor_.get(), &ConfigEditor::renamed, this, [this](const QString& from, const QString& to) {
            QString error;
            QVERIFY2(catalog_->renameHost(from, to, &error), qPrintable(error));
        });
        QSignalSpy renamed(editor_.get(), &ConfigEditor::renamed);

        editor_->rename(u"box"_s);
        enter(u"RenameHostDialog"_s, u"name"_s, u"other"_s);
        accept(u"RenameHostDialog"_s);
        QVERIFY(dialog(u"RenameHostDialog"_s)); // There is one already.
        enter(u"RenameHostDialog"_s, u"name"_s, u"new"_s);
        accept(u"RenameHostDialog"_s);
        accept(u"RenameScopeDialog"_s); // Everywhere, unless one chooses otherwise.
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host new\nHost other\nHost new\n");
        QCOMPARE(renamed.size(), 1);
        QTRY_COMPARE(catalog_->hosts().names(), (QStringList{u"new"_s, u"other"_s}));
        QCOMPARE(settingsOf(u"new"_s), (QJsonObject{{u"x"_s, 1}}));

        editor_->undo();
        accept(u"ConfigChangesDialog"_s);
        QTRY_COMPARE(catalog_->hosts().names(), (QStringList{u"box"_s, u"other"_s}));
        QCOMPARE(settingsOf(u"box"_s), (QJsonObject{{u"x"_s, 1}}));

        editor_->rename(u"box"_s);
        enter(u"RenameHostDialog"_s, u"name"_s, u"last"_s);
        accept(u"RenameHostDialog"_s);
        QTRY_VERIFY(dialog(u"RenameScopeDialog"_s) && dialog(u"RenameScopeDialog"_s)->isActive());
        choose(u"RenameScopeDialog"_s, 2);
        accept(u"RenameScopeDialog"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host box\nHost other\nHost last\n");
    }

    void takesBackTheLastChange()
    {
        const QByteArray before = "# old\nHost box\n  Port 1\nHost other\n";
        write(before);
        QVERIFY(manager_->settings().setValue(u"ssh.config.confirmWrites"_s, false));
        editor_->remove(u"box"_s);
        QCOMPARE(read(), before); // Shown first in any case, as is undoing.
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host other\n");
        editor_->undo();
        QCOMPARE(read(), "Host other\n");
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), before);
    }

    void writesNothingOnceTurnedOff()
    {
        write("Host box\n");
        editor_->remove(u"box"_s);
        QTRY_VERIFY(dialog(u"ConfigChangesDialog"_s));
        QVERIFY(manager_->settings().setValue(u"ssh.config.allowEditing"_s, false));
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host box\n");
    }

    void refusesOnlyWhatIsWrong()
    {
        write("Host box\n  Port \"22\"\n  ProxyCommand connect\n");
        editor_->edit(u"box"_s);
        enter(u"HostDialog"_s, u"ProxyJump"_s, u"gate"_s);
        accept(u"HostDialog"_s);
        QVERIFY(dialog(u"HostDialog"_s)); // There is another way already.
        enter(u"HostDialog"_s, u"ProxyJump"_s, {});
        enter(u"HostDialog"_s, u"User"_s, u"me"_s);
        accept(u"HostDialog"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host box\n  Port \"22\"\n  ProxyCommand connect\n  User me\n");
    }

    void leavesOthersFilesAlone_data()
    {
        QTest::addColumn<bool>("sessions"); // Those of Muxora, which are changed as such.
        QTest::newRow("protected by the user") << false;
        QTest::newRow("written by Muxora") << true;
    }
    void leavesOthersFilesAlone()
    {
        QFETCH(bool, sessions);
        const QString file = sessions ? u"muxora/config"_s : u"made/hosts"_s;
        QVERIFY(QDir(directory_->path()).mkpath(QFileInfo(file).path()));
        write("Host box\n", file);
        write("Include " + file.toUtf8() + "\nHost mine\n");
        if (!sessions)
            QVERIFY(manager_->settings().setValue(u"ssh.config.protectedFiles"_s, QJsonArray{directory_->filePath(u"made/*"_s)}));
        QVERIFY(manager_->settings().setValue(u"ssh.config.confirmWrites"_s, false));
        editor_->remove(u"box"_s);
        editor_->remove(u"mine"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(file), "Host box\n");
        QCOMPARE(read(), "Include " + file.toUtf8() + "\n");
    }

    void blocksProtectedHostBeforeOpeningEditor()
    {
        QVERIFY(QDir(directory_->path()).mkpath(u"made"_s));
        write("Host box\n  Port 22\n", u"made/hosts"_s);
        write("Include made/*\n");
        QVERIFY(manager_->settings().setValue(u"ssh.config.protectedFiles"_s, QJsonArray{directory_->filePath(u"made/*"_s)}));
        editor_->edit(u"box"_s);
        QVERIFY(!dialog(u"HostDialog"_s));
        QTRY_VERIFY(statusText().contains(u"hosts"_s));
        editor_->rename(u"box"_s);
        QVERIFY(!dialog(u"RenameHostDialog"_s));
    }

    void showsExternalValuesOnConflict()
    {
        write("Host box\n  Port 1\n");
        editor_->edit(u"box"_s);
        enter(u"HostDialog"_s, u"Port"_s, u"2222"_s);
        accept(u"HostDialog"_s);
        QTRY_VERIFY(dialog(u"ConfigChangesDialog"_s));
        write("Host box\n  Port 3333\n");
        accept(u"ConfigChangesDialog"_s);
        QTRY_VERIFY(!dialog(u"ConfigChangesDialog"_s));
        QCOMPARE(read(), "Host box\n  Port 3333\n");
        QTRY_VERIFY(statusText().contains(u"Port"_s) && statusText().contains(u"3333"_s));
    }

    void namesMatchBlocksInPreview()
    {
        write("Match exec 'false'\n  Port 3\nHost box\n  Port 1\nMatch exec 'after'\n  Port 9\n");
        editor_->edit(u"box"_s);
        enter(u"HostDialog"_s, u"Port"_s, u"2222"_s);
        accept(u"HostDialog"_s);
        QQuickWindow* preview = nullptr;
        QTRY_VERIFY((preview = dialog(u"ConfigChangesDialog"_s)));
        QStringList labels;
        QList<QQuickItem*> items{preview->contentItem()};
        while (!items.isEmpty()) {
            auto* item = items.takeFirst();
            if (item->isVisible() && item->inherits("QQuickText"))
                labels << item->property("text").toString();
            items += item->childItems();
        }
        const QString text = labels.join(u'\n');
        QVERIFY(text.contains(u"Match exec 'false'"_s));
        QVERIFY(text.contains(u"1"_s));
        QVERIFY(!text.contains(u"Match exec 'after'"_s));
        QTest::keyClick(preview, Qt::Key_Escape);
        QTRY_VERIFY(!dialog(u"ConfigChangesDialog"_s));
    }

    void togglesX11ForwardingWithoutTouchingOtherForms()
    {
        write("Host box\n  User me\n");
        editor_->edit(u"box"_s);
        QTRY_VERIFY(dialog(u"HostDialog"_s) && dialog(u"HostDialog"_s)->activeFocusItem());
        auto* x11 = itemNamed(dialog(u"HostDialog"_s)->contentItem(), u"ForwardX11"_s);
        QVERIFY(x11 && !x11->property("checked").toBool());
        x11->forceActiveFocus();
        QTest::keyClick(dialog(u"HostDialog"_s), Qt::Key_Space);
        QTRY_VERIFY(x11->property("checked").toBool());
        accept(u"HostDialog"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host box\n  User me\n  ForwardX11 yes\n");

        // Reopening shows it checked; unchecking removes the line.
        editor_->edit(u"box"_s);
        QTRY_VERIFY(dialog(u"HostDialog"_s) && dialog(u"HostDialog"_s)->activeFocusItem());
        x11 = itemNamed(dialog(u"HostDialog"_s)->contentItem(), u"ForwardX11"_s);
        QVERIFY(x11 && x11->property("checked").toBool());
        x11->forceActiveFocus();
        QTest::keyClick(dialog(u"HostDialog"_s), Qt::Key_Space);
        QTRY_VERIFY(!x11->property("checked").toBool());
        accept(u"HostDialog"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host box\n  User me\n");

        // Explicit ForwardX11 no stays hidden from free-form options and stays intact when editing another field.
        write("Host box\n  ForwardX11 no\n");
        editor_->edit(u"box"_s);
        QTRY_VERIFY(dialog(u"HostDialog"_s) && dialog(u"HostDialog"_s)->activeFocusItem());
        auto* opts = itemNamed(dialog(u"HostDialog"_s)->contentItem(), u"options"_s);
        auto* optsEditor = opts ? opts->property("editor").value<QQuickItem*>() : nullptr;
        QVERIFY(optsEditor && !optsEditor->property("text").toString().contains(u"ForwardX11"_s));
        enter(u"HostDialog"_s, u"User"_s, u"alice"_s);
        accept(u"HostDialog"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host box\n  ForwardX11 no\n  User alice\n");

        // Quoted value is parsed and preserved when untouched; typing ForwardX11 into options is rejected.
        write("Host box\n  ForwardX11 \"TRUE\"\n");
        editor_->edit(u"box"_s);
        QTRY_VERIFY(dialog(u"HostDialog"_s) && dialog(u"HostDialog"_s)->activeFocusItem());
        x11 = itemNamed(dialog(u"HostDialog"_s)->contentItem(), u"ForwardX11"_s);
        QVERIFY(x11 && x11->property("checked").toBool());
        enter(u"HostDialog"_s, u"options"_s, u"ForwardX11 no"_s);
        QTest::keyClick(dialog(u"HostDialog"_s), Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(dialog(u"HostDialog"_s));
        QVERIFY(itemNamed(dialog(u"HostDialog"_s)->contentItem(), u"DialogProblem"_s)->property("text").toString().contains(u"ForwardX11"_s));
        enter(u"HostDialog"_s, u"options"_s, {});
        enter(u"HostDialog"_s, u"User"_s, u"bob"_s);
        accept(u"HostDialog"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host box\n  ForwardX11 \"TRUE\"\n  User bob\n");

        // Inherited Host * ForwardX11 yes: checkbox starts checked; unchecking writes ForwardX11 no.
        write("Host box\n  ForwardX11 yes\nHost *\n  ForwardX11 yes\n");
        editor_->edit(u"box"_s);
        QTRY_VERIFY(dialog(u"HostDialog"_s) && dialog(u"HostDialog"_s)->activeFocusItem());
        x11 = itemNamed(dialog(u"HostDialog"_s)->contentItem(), u"ForwardX11"_s);
        QVERIFY(x11 && x11->property("checked").toBool());
        x11->forceActiveFocus();
        QTest::keyClick(dialog(u"HostDialog"_s), Qt::Key_Space);
        QTRY_VERIFY(!x11->property("checked").toBool());
        accept(u"HostDialog"_s);
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host box\n  ForwardX11 no\nHost *\n  ForwardX11 yes\n");
    }

    void clearingSingleValueOptionShowsAllDeletedLinesInPreview()
    {
        write("Host box\n  Port 22 # main\n  Port 23 # alt\nHost box\n  Port 24\n");
        editor_->edit(u"box"_s);
        enter(u"HostDialog"_s, u"Port"_s, {});
        accept(u"HostDialog"_s);
        QQuickWindow* preview = nullptr;
        QTRY_VERIFY((preview = dialog(u"ConfigChangesDialog"_s)));
        auto* diffItem = itemNamed(preview->contentItem(), directory_->filePath(u"config"_s));
        QVERIFY(diffItem);
        const QString diff = diffItem->property("text").toString();
        QVERIFY(diff.contains(u"Port 22 # main"_s));
        QVERIFY(diff.contains(u"Port 23 # alt"_s));
        QVERIFY(diff.contains(u"Port 24"_s));
        accept(u"ConfigChangesDialog"_s);
        QCOMPARE(read(), "Host box\nHost box\n");
    }

private:
    static QQuickWindow* dialog(const QString& name)
    {
        for (auto* window : QGuiApplication::topLevelWindows()) {
            if (window->isVisible() && window->objectName() == name)
                return qobject_cast<QQuickWindow*>(window);
        }
        return nullptr;
    }
    static void enter(const QString& name, const QString& field, const QString& text)
    {
        QTRY_VERIFY(dialog(name) && dialog(name)->activeFocusItem());
        auto* item = itemNamed(dialog(name)->contentItem(), field);
        QVERIFY(item);
        auto* within = item->property("editor").value<QQuickItem*>();
        (within ? within : item)->forceActiveFocus();
        QTest::keyClick(dialog(name), Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(dialog(name), Qt::Key_Delete);
        for (const QChar c : text)
            QTest::keyClick(dialog(name), c.toLatin1());
    }
    static void choose(const QString& name, int index)
    {
        auto* box = itemNamed(dialog(name)->contentItem(), u"choice"_s);
        QVERIFY(box);
        box->forceActiveFocus();
        QTest::keyClick(dialog(name), Qt::Key_Home);
        for (int i = 0; i < index; ++i)
            QTest::keyClick(dialog(name), Qt::Key_Down);
        QCOMPARE(box->property("currentIndex").toInt(), index);
    }
    static void accept(const QString& name)
    {
        QTRY_VERIFY(dialog(name) && dialog(name)->activeFocusItem());
        QTest::keyClick(dialog(name), Qt::Key_Return);
    }
    QString statusText() const
    {
        const auto* window = workspace_->window(window_);
        const auto* message = window ? itemNamed(window->contentItem(), u"StatusPart/message"_s) : nullptr;
        return message ? message->property("text").toString() : QString();
    }
    void write(const QByteArray& text, const QString& name = u"config"_s)
    {
        QFile file(directory_->filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
    }
    QByteArray read(const QString& name = u"config"_s) const
    {
        QFile file(directory_->filePath(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> directory_;
    std::unique_ptr<WindowManager> manager_;
    std::unique_ptr<QuickWorkspace> workspace_;
    std::unique_ptr<SessionCatalog> catalog_;
    std::unique_ptr<ConfigEditor> editor_;
    WindowId window_;
};

QTEST_MAIN(ConfigEditorTest)
#include "config_editor_test.moc"
