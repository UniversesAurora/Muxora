// SPDX-License-Identifier: MIT
// Dialogs over Quick windows. Dimensions: field kind (text, password, several
// lines), accepting by key or button, cancelling, a dialog that stops
// applying, one that closes by itself, raising an open one, renaming a tab,
// and pickers that list choices in a Quick menu for the tab they started on.
#include "quick_menu_test_support.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system/localization.hpp>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

namespace {
QQuickWindow* dialogWindow(const QString& name)
{
    for (auto* window : QGuiApplication::topLevelWindows())
        if (window->objectName() == name && window->isVisible()) return qobject_cast<QQuickWindow*>(window);
    return nullptr;
}
QPoint centre(const QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); }
QQuickItem* entry(QQuickWindow* menu, const QString& text)
{
    QList<QQuickItem*> items{menu->contentItem()};
    while (!items.isEmpty()) {
        auto* item = items.takeFirst();
        if (item->property("text").toString() == text && item->isVisible()) return item;
        items += item->childItems();
    }
    return nullptr;
}

struct Workspace {
    WindowManager manager;
    QuickWorkspace workspace{manager};
    WindowId window;
    TabId tab;
    QQuickWindow* view = nullptr;
    Workspace()
    {
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(900, 700)});
        tab = manager.addTab(window, {QStringLiteral("First")});
        manager.addTab(window, {QStringLiteral("Second")});
    }
    bool show()
    {
        if (!QTest::qWaitFor([this] { return (view = workspace.window(window)); })) return false;
        view->requestActivate();
        return QTest::qWaitForWindowActive(view);
    }
};
} // namespace

class QuickDialogsTest final : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        QTest::failOnWarning(QRegularExpression(".*(Unable to assign|TypeError|ReferenceError|Binding loop|No such method).*"));
    }

    // Where the name cannot be changed in its place, as of a pinned tab, a
    // dialog asks for it with the current one selected; Enter applies it, Esc
    // leaves the tab as it was.
    void renamingAsksForTheName()
    {
        Workspace w;
        QVERIFY(w.show());
        const TabId second = w.manager.model().orderedTabs(w.window).last();
        QVERIFY(w.manager.setTabSticky(second, true));
        QVERIFY(w.manager.execute(QStringLiteral("tab.rename"), {}, w.window));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("RenameTabDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        QCOMPARE(dialog->transientParent(), w.view);
        QCOMPARE(dialog->modality(), Qt::WindowModal);
        auto* field = namedItem(dialog->contentItem(), QStringLiteral("text"));
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(field->property("selectedText").toString(), QStringLiteral("Second"));
        for (const char letter : QByteArrayLiteral("Notes")) QTest::keyClick(dialog, letter);
        QTest::keyClick(dialog, Qt::Key_Return);
        QTRY_COMPARE(w.manager.model().tab(second)->title, QStringLiteral("Notes"));
        QTRY_VERIFY(!dialogWindow(QStringLiteral("RenameTabDialog")));

        QVERIFY(w.manager.execute(QStringLiteral("tab.rename"), {}, w.window));
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("RenameTabDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        QTest::keyClick(dialog, 'x');
        QTest::keyClick(dialog, Qt::Key_Escape);
        QTRY_VERIFY(!dialogWindow(QStringLiteral("RenameTabDialog")));
        QCOMPARE(w.manager.model().tab(second)->title, QStringLiteral("Notes"));
    }

    void questionHoldsAllOfItsParts_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QVector<DialogField>>("fields");
        const QString one = QStringLiteral("Move notes.txt to the recycle bin?");
        const DialogField check{QStringLiteral("check"), QStringLiteral("Delete for good, not to the recycle bin"), DialogField::Kind::Check, false};
        const DialogField typed{QStringLiteral("typed"), QStringLiteral("Name"), DialogField::Kind::Text, QString()};
        QTest::newRow("text") << one << QVector<DialogField>{};
        QTest::newRow("several lines") << QStringList(4, one).join(QLatin1Char(' ')) << QVector<DialogField>{};
        QTest::newRow("check box") << one << QVector<DialogField>{check};
        QTest::newRow("text to type and check box") << one << QVector<DialogField>{typed, check};
    }

    void questionHoldsAllOfItsParts()
    {
        QFETCH(QString, text);
        QFETCH(QVector<DialogField>, fields);
        Workspace w;
        QVERIFY(w.show());
        DialogRequest request;
        request.name = QStringLiteral("QuestionDialog");
        request.title = QStringLiteral("Delete files");
        request.text = text;
        request.fields = fields;
        QVERIFY(w.manager.openDialog(w.window, std::move(request)));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("QuestionDialog"))));
        QVERIFY(QTest::qWaitForWindowExposed(dialog));
        const auto* view = dialog->contentItem()->childItems().constFirst();
        const qreal room = view->property("room").toReal();
        const QRectF card = QRectF(QPointF(), dialog->size()).marginsRemoved(QMarginsF(room, room, room, room));
        const auto* button = namedItem(dialog->contentItem(), QStringLiteral("DialogAccept"));
        QVERIFY(button);
        const auto place = [&] { return button->mapRectToItem(view, button->boundingRect()); };
        // As far from the bottom as from the side.
        QTRY_COMPARE(qRound(card.bottom() - place().bottom()), qRound(card.right() - place().right()));
    }

    void saysWhyItCannotBeAccepted()
    {
        Workspace w;
        QVERIFY(w.show());
        int accepted = 0;
        DialogRequest request;
        request.name = QStringLiteral("ProblemDialog");
        request.fields = {{QStringLiteral("text"), QStringLiteral("Text"), DialogField::Kind::Text, QString()}};
        request.problem = [](const QVariantMap& values) { return values.value("text").toString() == "a" ? QStringLiteral("No a") : QString(); };
        request.accepted = [&](const QVariantMap&) { ++accepted; };
        QVERIFY(w.manager.openDialog(w.window, std::move(request)));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("ProblemDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        auto* problem = namedItem(dialog->contentItem(), QStringLiteral("DialogProblem"));
        QTRY_VERIFY(namedItem(dialog->contentItem(), QStringLiteral("text"))->hasActiveFocus());
        QTest::keyClick(dialog, 'a');
        QCOMPARE(problem->property("text").toString(), QStringLiteral("No a"));
        QTest::keyClick(dialog, Qt::Key_Return);
        QCOMPARE(accepted, 0);
        QTest::keyClick(dialog, 'b');
        QCOMPARE(problem->property("text").toString(), QString());
        QTest::keyClick(dialog, Qt::Key_Return);
        QCOMPARE(accepted, 1);
    }

    void retypingTheOriginalNumberSubmitsAllDigits_data()
    {
        QTest::addColumn<int>("original");
        QTest::newRow("shorter-value-is-valid") << 1500;
        QTest::newRow("shorter-value-is-too-small") << 300;
    }

    void retypingTheOriginalNumberSubmitsAllDigits()
    {
        QFETCH(int, original);
        int accepted = -1;
        Workspace w;
        QVERIFY(w.show());
        DialogRequest request;
        request.name = QStringLiteral("NumberDialog");
        request.fields = {{QStringLiteral("width"), QStringLiteral("Width"), DialogField::Kind::Integer, original, 0, 2000}};
        request.acceptable = [](const QVariantMap& values) { return values.value("width").toInt() >= 140; };
        request.accepted = [&](const QVariantMap& values) { accepted = values.value("width").toInt(); };
        QVERIFY(w.manager.openDialog(w.window, std::move(request)));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("NumberDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        auto* width = namedItem(dialog->contentItem(), QStringLiteral("width"));
        QVERIFY(width);
        QTRY_VERIFY(width->hasActiveFocus());
        QTest::keyClick(dialog, Qt::Key_A, Qt::ControlModifier);
        for (const char digit : QByteArray::number(original)) QTest::keyClick(dialog, digit);
        QTest::keyClick(dialog, Qt::Key_Return);
        QCOMPARE(accepted, original);
    }

    // A dialog about a tab closes with the tab.
    void aDialogClosesOnceItNoLongerApplies()
    {
        Workspace w;
        QVERIFY(w.show());
        QVERIFY(w.manager.activateTab(w.tab));
        QVERIFY(w.manager.setTabSticky(w.tab, true));
        QVERIFY(w.manager.execute(QStringLiteral("tab.rename"), {}, w.window));
        QTRY_VERIFY(dialogWindow(QStringLiteral("RenameTabDialog")));
        QVERIFY(w.manager.closeTab(w.tab));
        QTRY_VERIFY(!dialogWindow(QStringLiteral("RenameTabDialog")));
    }

    // A password is not shown. Enter with a value that is not accepted leaves
    // the field ready for more.
    void aPasswordStaysHidden()
    {
        Workspace w;
        QVERIFY(w.show());
        QString accepted;
        bool kept = false;
        DialogRequest request;
        request.name = QStringLiteral("PasswordDialog");
        request.title = QStringLiteral("Password");
        request.fields = {{QStringLiteral("secret"), QStringLiteral("Secret"), DialogField::Kind::Password, QString()},
                          {QStringLiteral("keep"), QStringLiteral("Keep it"), DialogField::Kind::Check, false}};
        request.acceptable = [](const QVariantMap& values) { return values.value("secret").toString().size() > 2; };
        request.accepted = [&](const QVariantMap& values) {
            accepted = values.value("secret").toString();
            kept = values.value("keep").toBool();
        };
        QVERIFY(w.manager.openDialog(w.window, request));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("PasswordDialog"))));
        auto* field = namedItem(dialog->contentItem(), QStringLiteral("secret"));
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        QTest::keyClick(dialog, 'a');
        QTest::keyClick(dialog, 'b');
        const QString shown = field->property("displayText").toString();
        QCOMPARE(shown.size(), 2);
        QVERIFY(!shown.contains(u'a') && !shown.contains(u'b'));
        QTest::keyClick(dialog, Qt::Key_Return);
        QVERIFY(dialogWindow(QStringLiteral("PasswordDialog")));
        QTest::keyClick(dialog, 'c');
        QTest::keyClick(dialog, Qt::Key_Tab);
        QTest::keyClick(dialog, Qt::Key_Space);
        QTest::keyClick(dialog, Qt::Key_Return);
        QTRY_VERIFY(!dialogWindow(QStringLiteral("PasswordDialog")));
        QVERIFY(kept);
        QCOMPARE(accepted, QStringLiteral("abc"));
    }

    void choosesOneOfSeveral()
    {
        Workspace w;
        QVERIFY(w.show());
        QVariant accepted;
        DialogRequest request;
        request.name = QStringLiteral("ChoiceDialog");
        request.title = QStringLiteral("Choice");
        request.fields = {{.id = QStringLiteral("what"), .label = QStringLiteral("What"), .kind = DialogField::Kind::Choice, .value = 2,
                           .choices = {{QStringLiteral("One"), 1}, {QStringLiteral("Two"), 2}, {QStringLiteral("Three"), 3}}}};
        request.accepted = [&](const QVariantMap& values) { accepted = values.value("what"); };
        QVERIFY(w.manager.openDialog(w.window, request));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("ChoiceDialog"))));
        auto* field = namedItem(dialog->contentItem(), QStringLiteral("what"));
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(field->property("displayText").toString(), QStringLiteral("Two"));
        QTest::keyClick(dialog, Qt::Key_Down);
        QTest::keyClick(dialog, Qt::Key_Return);
        QTRY_VERIFY(!dialogWindow(QStringLiteral("ChoiceDialog")));
        QCOMPARE(accepted.toInt(), 3);
    }

    // While the list of a choice is open, the keys are for it.
    void anOpenListTakesEnterAndEscape_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<QString>("shown");
        QTest::newRow("Enter chooses") << int(Qt::Key_Return) << QStringLiteral("Three");
        QTest::newRow("Esc closes it") << int(Qt::Key_Escape) << QStringLiteral("Two");
    }

    void anOpenListTakesEnterAndEscape()
    {
        QFETCH(int, key);
        QFETCH(QString, shown);
        Workspace w;
        QVERIFY(w.show());
        DialogRequest request;
        request.name = QStringLiteral("ChoiceDialog");
        request.fields = {{.id = QStringLiteral("what"), .label = QStringLiteral("What"), .kind = DialogField::Kind::Choice, .value = 2,
                           .choices = {{QStringLiteral("One"), 1}, {QStringLiteral("Two"), 2}, {QStringLiteral("Three"), 3}}}};
        QVERIFY(w.manager.openDialog(w.window, request));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("ChoiceDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        auto* field = namedItem(dialog->contentItem(), QStringLiteral("what"));
        QTRY_VERIFY(field->hasActiveFocus());
        auto* list = field->property("popup").value<QObject*>();
        const auto press = [&](int which) { QTest::keyClick(QGuiApplication::focusWindow(), Qt::Key(which)); };
        press(Qt::Key_Space);
        QTRY_VERIFY(list->property("opened").toBool());
        press(Qt::Key_Down);
        press(key);
        QTRY_VERIFY(!list->property("visible").toBool());
        QVERIFY(dialogWindow(QStringLiteral("ChoiceDialog")));
        QCOMPARE(field->property("displayText").toString(), shown);
    }

    // As a command that closes the program does.
    void acceptingMayEndTheWorkspace_data()
    {
        QTest::addColumn<bool>("click");
        QTest::newRow("button") << true;
        QTest::newRow("Enter") << false;
    }

    void acceptingMayEndTheWorkspace()
    {
        QFETCH(bool, click);
        auto w = std::make_unique<Workspace>();
        QVERIFY(w->show());
        QStringList order;
        DialogRequest request;
        request.name = QStringLiteral("LastDialog");
        request.title = QStringLiteral("Close?");
        request.accepted = [&](const QVariantMap&) { w.reset(); order << QStringLiteral("accepted"); };
        request.finished = [&] { order << QStringLiteral("finished"); };
        QVERIFY(w->manager.openDialog(w->window, std::move(request)));
        QPointer<QQuickWindow> dialog;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("LastDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        if (click) QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(namedItem(dialog->contentItem(), QStringLiteral("DialogAccept"))));
        else QTest::keyClick(dialog, Qt::Key_Return);
        QVERIFY(!w);
        QTRY_VERIFY(!dialog);
        QCOMPARE(order, (QStringList{QStringLiteral("accepted"), QStringLiteral("finished")}));
    }

    void aFieldMayEndTheWorkspace_data()
    {
        QTest::addColumn<bool>("types");
        QTest::newRow("its button") << false;
        QTest::newRow("typing") << true;
    }
    void aFieldMayEndTheWorkspace()
    {
        QFETCH(bool, types);
        auto w = std::make_unique<Workspace>();
        QVERIFY(w->show());
        int finished = 0;
        quint64 id = 0;
        const auto end = [&] {
            w->manager.setDialogField(id, QStringLiteral("name"), QStringLiteral("last"));
            w.reset();
        };
        DialogRequest request;
        request.name = QStringLiteral("LastDialog");
        request.title = QStringLiteral("Name");
        request.fields = {{.id = QStringLiteral("name"), .label = QStringLiteral("Name"), .actionText = QStringLiteral("End"),
                           .action = [&](const QVariantMap&) { end(); }}};
        request.changed = [&](const QString&, const QVariantMap&) { end(); };
        request.finished = [&] { ++finished; };
        id = w->manager.openDialog(w->window, std::move(request));
        QVERIFY(id);
        QPointer<QQuickWindow> dialog;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("LastDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        if (types) {
            QTRY_VERIFY(namedItem(dialog->contentItem(), QStringLiteral("name"))->hasActiveFocus());
            QTest::keyClick(dialog, Qt::Key_A);
        } else {
            QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(namedItem(dialog->contentItem(), QStringLiteral("nameAction"))));
        }
        QVERIFY(!w);
        QCOMPARE(finished, 1);
        QTRY_VERIFY(!dialog);
    }

    // Several lines take the height left over; Enter starts a line and
    // Ctrl+Enter accepts. Raising works while it is open only.
    void moreThanFitsOnTheScreenScrolls()
    {
        Workspace w;
        QVERIFY(w.show());
        DialogRequest request;
        request.name = QStringLiteral("LongDialog");
        for (int i = 0; i < 100; ++i)
            request.fields << DialogField{QString::number(i), QStringLiteral("Field"), DialogField::Kind::Text, QString()};
        request.fields << DialogField{QStringLiteral("lines"), QStringLiteral("Lines"), DialogField::Kind::Lines, QString()};
        QVariantMap entered;
        request.accepted = [&](const QVariantMap& values) { entered = values; };
        QVERIFY(w.manager.openDialog(w.window, std::move(request)));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("LongDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        const auto* area = namedItem(dialog->contentItem(), QStringLiteral("DialogFields"));
        const auto inSight = [&](const QString& name) {
            const auto* item = namedItem(dialog->contentItem(), name);
            return area->mapRectToScene(area->boundingRect()).contains(item->mapRectToScene(QRectF(QPointF(), item->size())));
        };
        QTRY_VERIFY(namedItem(dialog->contentItem(), QStringLiteral("0"))->hasActiveFocus());
        QVERIFY(inSight(QStringLiteral("0")) && !inSight(QStringLiteral("99")));
        const auto* accept = namedItem(dialog->contentItem(), QStringLiteral("DialogAccept"));
        QVERIFY(QRectF(QPointF(), dialog->size()).contains(accept->mapRectToScene(accept->boundingRect())));

        auto* last = namedItem(dialog->contentItem(), QStringLiteral("99"));
        last->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(inSight(QStringLiteral("99")));
        QTest::keyClick(dialog, 'x');
        namedItem(dialog->contentItem(), QStringLiteral("lines"))->property("editor").value<QQuickItem*>()->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(inSight(QStringLiteral("lines")));
        QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(accept));
        QCOMPARE(entered.value(QStringLiteral("99")).toString(), QStringLiteral("x"));
    }

    // As each kind of thing to enter has settings of its own.
    void showsWhatBelongsToTheOtherValues()
    {
        Workspace w;
        QVERIFY(w.show());
        QVariantMap accepted;
        const auto isLong = [](const QVariantMap& values) { return values.value("kind").toString() == "long"; };
        DialogRequest request;
        request.name = QStringLiteral("KindsDialog");
        request.minimumSize = QSize(400, 0);
        request.fields = {
            {QStringLiteral("kind"), QStringLiteral("Kind"), DialogField::Kind::Text, QStringLiteral("short"), 0, 0, {}, {},
             {{QStringLiteral("Not many"), QStringLiteral("short")}, {QStringLiteral("Many"), QStringLiteral("long")}}}};
        for (int i = 0; i < 4; ++i) {
            DialogField field{QString::number(i), QStringLiteral("Field"), DialogField::Kind::Text, QStringLiteral("kept")};
            field.shown = isLong;
            request.fields << field;
        }
        request.accepted = [&](const QVariantMap& values) { accepted = values; };
        QVERIFY(w.manager.openDialog(w.window, std::move(request)));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("KindsDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        auto* last = namedItem(dialog->contentItem(), QStringLiteral("3"));
        auto* button = namedItem(dialog->contentItem(), QStringLiteral("DialogAccept"));
        QVERIFY(last && button);
        QVERIFY(!last->isVisible());
        const int height = dialog->height();
        QTRY_VERIFY(namedItem(dialog->contentItem(), QStringLiteral("kind"))->hasActiveFocus());
        QTest::keyClick(dialog, Qt::Key_Down);
        QTRY_VERIFY(popup(dialog) && popup(dialog)->isExposed());
        for (const auto key : {Qt::Key_Down, Qt::Key_Down, Qt::Key_Return}) QTest::keyClick(dialog, key);
        QTRY_VERIFY(last->isVisible());
        QTRY_VERIFY(last->mapToScene(QPointF(0, last->height())).y() < button->mapToScene({}).y()); // Without scrolling.
        QTest::keyClick(dialog, Qt::Key_A, Qt::ControlModifier);
        for (const char letter : QByteArrayLiteral("short")) QTest::keyClick(dialog, letter);
        QTRY_COMPARE(dialog->height(), height);
        QTest::keyClick(dialog, Qt::Key_Return);
        QTRY_COMPARE(accepted.value("kind").toString(), QStringLiteral("short"));
        QCOMPARE(accepted.value("3").toString(), QStringLiteral("kept"));
    }

    void severalLinesAndRaising()
    {
        Workspace w;
        QVERIFY(w.show());
        QString accepted;
        int finished = 0;
        DialogRequest request;
        request.name = QStringLiteral("LinesDialog");
        request.title = QStringLiteral("Lines");
        request.fields = {{QStringLiteral("source"), QStringLiteral("Source"), DialogField::Kind::Lines, QString()}};
        request.acceptText = QStringLiteral("Run");
        request.minimumSize = QSize(640, 360);
        request.accepted = [&](const QVariantMap& values) { accepted = values.value("source").toString(); };
        request.finished = [&] { ++finished; };
        const auto id = w.manager.openDialog(w.window, request);
        QVERIFY(id);
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("LinesDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        QVERIFY(dialog->width() >= 640 && dialog->height() >= 360);
        auto* area = namedItem(dialog->contentItem(), QStringLiteral("source"));
        QVERIFY(area);
        QCOMPARE(namedItem(dialog->contentItem(), QStringLiteral("DialogAccept"))->property("text").toString(), QStringLiteral("Run"));
        QTRY_VERIFY(area->property("editor").value<QQuickItem*>()->hasActiveFocus());
        QTest::keyClick(dialog, 'a');
        QTest::keyClick(dialog, Qt::Key_Return);
        QTest::keyClick(dialog, 'b');
        QVERIFY(w.manager.raiseDialog(id));
        QTest::keyClick(dialog, Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE(finished, 1);
        QCOMPARE(accepted, QStringLiteral("a\nb"));
        QVERIFY(!w.manager.raiseDialog(id));
    }

    void cancelledPickersLeaveTheLayoutUnchanged_data()
    {
        QTest::addColumn<QString>("command");
        for (const auto* command : {"tab.color.set", "group.swap", "group.merge", "group.moveToGroup"})
            QTest::newRow(command) << QString::fromLatin1(command);
    }

    // Esc closes a command's list of choices without choosing one.
    void cancelledPickersLeaveTheLayoutUnchanged()
    {
        QFETCH(QString, command);
        Workspace w;
        const auto other = w.manager.model().orderedTabs(w.window).last();
        QVERIFY(w.manager.moveTab(other, w.manager.model().groupForTab(w.tab), Placement::Right));
        QVERIFY(w.manager.activateTab(w.tab));
        QVERIFY(w.manager.setTabColor(w.tab, QStringLiteral("red")));
        QVERIFY(w.show());
        QCoreApplication::sendPostedEvents(&w.workspace, QEvent::MetaCall);
        const auto before = w.manager.saveLayout();
        QVERIFY(w.manager.execute(command, {}, w.window));
        QQuickWindow* menu = nullptr;
        QTRY_VERIFY((menu = popup(w.view)));
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        QTest::keyClick(menu, Qt::Key_Escape);
        QTRY_VERIFY(!popup(w.view));
        QCOMPARE(w.manager.model().tab(w.tab)->colorId, QStringLiteral("red"));
        QCOMPARE(w.manager.saveLayout(), before);
    }

    // A picker run for a tab other than the active one lists its choices in
    // a Quick menu, and the choice applies to that tab.
    void pickersApplyToTheTabTheyStartedOn()
    {
        Workspace w;
        QVERIFY(w.show());
        const auto active = w.manager.model().orderedTabs(w.window).last();
        QVERIFY(w.manager.activateTab(active));
        // As a tab's context menu targets it.
        auto context = w.manager.context(w.window);
        context.tab = w.tab;
        context.pane = w.manager.model().tab(w.tab)->activePane;
        QVERIFY(w.manager.commands().execute(QStringLiteral("tab.color.set"), context));
        QQuickWindow* menu = nullptr;
        QTRY_VERIFY((menu = popup(w.view)));
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        QVERIFY(entry(menu, QStringLiteral("Default color")));
        const auto preset = w.manager.tabAppearance().colors.at(1);
        QQuickItem* choice = nullptr;
        QTRY_VERIFY((choice = entry(menu, preset.name)));
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, centre(choice));
        QTRY_COMPARE(w.manager.model().tab(w.tab)->colorId, preset.id);
        QVERIFY(w.manager.model().tab(active)->colorId.isEmpty());
    }

    // The picker for a tab's target goes through windows, groups and tabs to
    // every pane but its own, and moves the tab it was opened for.
    void theTargetPickerOffersEveryPaneAndKeepsItsSource()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions &, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {"Main", QSize(1000, 700)});
        const auto source = manager.addTab(window, {"Source", "test", {}});
        const auto sourcePane = manager.model().tab(source)->activePane;
        const auto target = manager.addTab(window, {"Target", "test", {}});
        const auto firstPane = manager.model().tab(target)->activePane;
        const auto secondPane = manager.splitPane(target, firstPane, Placement::Bottom);
        QTRY_VERIFY(workspace.window(window));
        auto *view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto context = manager.context(window);
        context.tab = source;
        context.pane = sourcePane;
        const auto group = manager.groupDisplayName(manager.model().groupForTab(target));
        QVERIFY(manager.executeInContext("tab.moveIntoTab", context));
        QCOMPARE(manager.model().tab(target)->activePane, secondPane);
        // Opens the row's submenu, or runs it, and returns the cascade.
        const auto open = [&](QQuickWindow *menu, const QString &title) -> QQuickWindow * {
            QQuickItem *item = nullptr;
            if (!QTest::qWaitFor([&] { return (item = entry(menu, title)); })) return nullptr;
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, item->mapToScene(item->boundingRect().center()).toPoint());
            QQuickWindow *cascade = nullptr;
            return QTest::qWaitFor([&] { return (cascade = popup(menu)) && cascade->isExposed(); }) ? cascade : nullptr;
        };
        QQuickWindow *menu = nullptr;
        QTRY_VERIFY((menu = popup(view)));
        QVERIFY(QTest::qWaitForWindowExposed(menu));
        auto *groups = open(menu, manager.windowCaption(window)); QVERIFY(groups);
        auto *tabs = open(groups, group); QVERIFY(tabs);
        QVERIFY(!entry(tabs, "Source"));
        auto *panes = open(tabs, "Target"); QVERIFY(panes);
        const QStringList directions{"Left of target pane", "Right of target pane", "Above target pane", "Below target pane"};
        for (const auto *pane : {"Pane 2: Target", "Pane 1: Target"}) {
            auto *choices = open(panes, pane); QVERIFY(choices);
            for (const auto &direction : directions) QTRY_VERIFY2(entry(choices, direction), qPrintable(direction));
            if (QLatin1StringView(pane) == QLatin1StringView("Pane 2: Target")) {
                QTest::keyClick(choices, Qt::Key_Left);
                QTRY_VERIFY(!popup(panes));
                continue;
            }
            // Selection changes after opening the picker must not replace its source.
            QVERIFY(manager.activateTab(target));
            QQuickItem *above = nullptr;
            QTRY_VERIFY((above = entry(choices, "Above target pane")));
            QTest::mouseClick(choices, Qt::LeftButton, Qt::NoModifier, above->mapToScene(above->boundingRect().center()).toPoint());
        }
        QTRY_VERIFY(!manager.model().tab(source));
        QCOMPARE(manager.model().panes(target).size(), 3);
        auto originalSlot = manager.model().tab(target)->panes->first;
        QVERIFY(!originalSlot->isLeaf());
        QCOMPARE(originalSlot->orientation, Qt::Vertical);
        QCOMPARE(originalSlot->first->itemId, sourcePane);
        QCOMPARE(originalSlot->second->itemId, firstPane);
        QTRY_VERIFY(!popup(view));
    }

    void escapeClosesADialogWithoutACancelButton()
    {
        Workspace w;
        QVERIFY(w.show());
        int finished = 0;
        DialogRequest notice;
        notice.name = QStringLiteral("Notice");
        notice.title = QStringLiteral("Notice");
        notice.text = QStringLiteral("<b>literal</b>");
        notice.cancellable = false;
        notice.finished = [&] { ++finished; };
        QVERIFY(w.manager.openDialog(w.window, notice));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("Notice"))));
        const auto* cancel = namedItem(dialog->contentItem(), QStringLiteral("DialogCancel"));
        QVERIFY(!cancel || !cancel->isVisible());
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        QTest::keyClick(dialog, Qt::Key_Escape);
        QTRY_COMPARE(finished, 1);
        // No window, no dialog.
        QCOMPARE(w.manager.openDialog(WindowId::createUuid(), notice), quint64(0));
    }

    void onlyAcceptingClosesARequiredDialog()
    {
        Workspace w;
        QVERIFY(w.show());
        int accepted = 0;
        DialogRequest question;
        question.name = QStringLiteral("Question");
        question.fields = {{QStringLiteral("answer"), QStringLiteral("Answer")}};
        question.required = true;
        question.acceptable = [](const QVariantMap& values) { return !values.value(QStringLiteral("answer")).toString().isEmpty(); };
        question.accepted = [&](const QVariantMap&) { ++accepted; };
        QVERIFY(w.manager.openDialog(w.window, question));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("Question"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        const auto* cancel = namedItem(dialog->contentItem(), QStringLiteral("DialogCancel"));
        QVERIFY(!cancel || !cancel->isVisible());
        QTest::keyClick(dialog, Qt::Key_Escape);
        QVERIFY(!dialog->close());
        QTest::keyClick(dialog, Qt::Key_Return);
        QVERIFY(dialog->isVisible());
        QCOMPARE(QGuiApplication::modalWindow(), dialog);
        QCOMPARE(dialog->modality(), Qt::ApplicationModal); // Whichever window it is over.
        QTest::keyClick(dialog, Qt::Key_A);
        QTest::keyClick(dialog, Qt::Key_Return);
        QCOMPARE(accepted, 1);
        QTRY_VERIFY(!dialogWindow(QStringLiteral("Question")));
    }

    void defaultButtonsFollowTheInstalledLanguage_data()
    {
        QTest::addColumn<bool>("chinese");
        QTest::newRow("english") << false;
        QTest::newRow("chinese") << true;
    }
    // A dialog that names no buttons gets the standard ones in the
    // installed language, as Qt's standard dialogs do.
    void defaultButtonsFollowTheInstalledLanguage()
    {
        QFETCH(bool, chinese);
        TranslationManager translations;
        QVERIFY(translations.installLanguage(chinese ? UiLanguage::SimplifiedChinese : UiLanguage::English));
        Workspace w;
        QVERIFY(w.show());
        int finished = 0;
        DialogRequest request;
        request.name = QStringLiteral("PlainDialog");
        request.title = QStringLiteral("Plain");
        request.text = QStringLiteral("Text");
        request.finished = [&] { ++finished; };
        QVERIFY(w.manager.openDialog(w.window, request));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("PlainDialog"))));
        QCOMPARE(namedItem(dialog->contentItem(), QStringLiteral("DialogAccept"))->property("text").toString(),
            chinese ? QStringLiteral("确定") : QStringLiteral("OK"));
        QCOMPARE(namedItem(dialog->contentItem(), QStringLiteral("DialogCancel"))->property("text").toString(),
            chinese ? QStringLiteral("取消") : QStringLiteral("Cancel"));
        QVERIFY(QTest::qWaitForWindowActive(dialog));
        QTest::keyClick(dialog, Qt::Key_Escape);
        QTRY_COMPARE(finished, 1);
    }

    // Read-only info rows skip initial focus; inline action buttons and
    // setDialogField update live values, button labels and dynamic visibility
    // without re-firing changed() recursively.
    void infoFieldActionAndLiveUpdate()
    {
        Workspace w;
        QVERIFY(w.show());
        quint64 id = 0;
        int changedCalls = 0;
        QVariantMap accepted;
        DialogRequest request;
        request.name = QStringLiteral("InfoActionDialog");
        request.title = QStringLiteral("Properties");
        request.minimumSize = QSize(440, 0);
        request.fields = {
            {.id = QStringLiteral("size"), .label = QStringLiteral("Size"), .kind = DialogField::Kind::Info,
             .value = QStringLiteral("Not calculated"), .actionText = QStringLiteral("Calculate"),
             .action = [&](const QVariantMap&) {
                 w.manager.setDialogField(id, QStringLiteral("size"), QStringLiteral("42 B"), QStringLiteral("Stop"));
                 w.manager.setDialogField(id, QStringLiteral("result"), QStringLiteral("abc123"), QStringLiteral("Copy"));
             }},
            {.id = QStringLiteral("octal"), .label = QStringLiteral("Permissions"), .kind = DialogField::Kind::Text,
             .value = QStringLiteral("0644")},
            {.id = QStringLiteral("suid"), .label = QStringLiteral("Set user ID"), .kind = DialogField::Kind::Check,
             .value = false},
            {.id = QStringLiteral("result"), .label = QStringLiteral("Checksum"), .kind = DialogField::Kind::Lines,
             .value = QString(), .readOnly = true,
             .shown = [](const QVariantMap& values) { return !values.value(QStringLiteral("result")).toString().isEmpty(); }},
        };
        request.changed = [&](const QString& field, const QVariantMap& values) {
            ++changedCalls;
            if (field == QStringLiteral("suid"))
                w.manager.setDialogField(id, QStringLiteral("octal"), values.value(field).toBool() ? QStringLiteral("4644") : QStringLiteral("0644"));
        };
        request.accepted = [&](const QVariantMap& values) { accepted = values; };
        id = w.manager.openDialog(w.window, std::move(request));
        QVERIFY(id);
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("InfoActionDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));

        // Initial focus skips Kind::Info and lands on the first editable field.
        auto* octal = namedItem(dialog->contentItem(), QStringLiteral("octal"));
        auto* size = namedItem(dialog->contentItem(), QStringLiteral("size"));
        auto* sizeAction = namedItem(dialog->contentItem(), QStringLiteral("sizeAction"));
        auto* result = namedItem(dialog->contentItem(), QStringLiteral("result"));
        auto* accept = namedItem(dialog->contentItem(), QStringLiteral("DialogAccept"));
        QVERIFY(octal && size && sizeAction && result && accept);
        QTRY_VERIFY(octal->hasActiveFocus());
        QVERIFY(!result->isVisible());
        QCOMPARE(size->property("text").toString(), QStringLiteral("Not calculated"));
        QVERIFY(size->width() > 0); // It can be read.
        QCOMPARE(sizeAction->property("text").toString(), QStringLiteral("Calculate"));

        // Clicking the inline action updates both fields, action labels, and grows the dialog.
        QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(sizeAction));
        QTRY_COMPARE(size->property("text").toString(), QStringLiteral("42 B"));
        QCOMPARE(sizeAction->property("text").toString(), QStringLiteral("Stop"));
        QTRY_VERIFY(result->isVisible());
        QCOMPARE(result->property("text").toString(), QStringLiteral("abc123"));
        auto* resultAction = namedItem(dialog->contentItem(), QStringLiteral("resultAction"));
        QVERIFY(resultAction && resultAction->isVisible());
        QCOMPARE(resultAction->property("text").toString(), QStringLiteral("Copy"));
        QTRY_VERIFY(result->mapToScene(QPointF(0, result->height())).y() < accept->mapToScene({}).y());

        // User edit fires changed() once; programmatic setDialogField updates the linked control without looping.
        auto* suid = namedItem(dialog->contentItem(), QStringLiteral("suid"));
        QVERIFY(suid);
        QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(suid));
        QTRY_COMPARE(octal->property("text").toString(), QStringLiteral("4644"));
        QCOMPARE(changedCalls, 1);

        QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(accept));
        QTRY_VERIFY(!dialogWindow(QStringLiteral("InfoActionDialog")));
        QCOMPARE(accepted.value(QStringLiteral("octal")).toString(), QStringLiteral("4644"));
        QCOMPARE(accepted.value(QStringLiteral("suid")).toBool(), true);
    }

    void textActionsRunAndHideWithText()
    {
        Workspace w;
        QVERIFY(w.show());
        bool fixed = false;
        QVariantMap accepted;
        DialogRequest request;
        request.name = QStringLiteral("TextActionDialog");
        request.title = QStringLiteral("Edit session");
        request.text = QStringLiteral("The key cannot be used yet.");
        request.textShown = [&](const QVariantMap& values) { return !fixed && values.value(QStringLiteral("shared")).toBool(); };
        request.textActions = {
            {QStringLiteral("fix"), QStringLiteral("Turn on"), [&](const QVariantMap&) { fixed = true; }},
            {QStringLiteral("other"), QStringLiteral("Export"), [](const QVariantMap&) {}}};
        request.fields = {
            {.id = QStringLiteral("name"), .label = QStringLiteral("Name"), .kind = DialogField::Kind::Text, .value = QStringLiteral("box")},
            {.id = QStringLiteral("shared"), .label = QStringLiteral("Shared"), .kind = DialogField::Kind::Check, .value = true}};
        request.accepted = [&](const QVariantMap& values) { accepted = values; };
        QVERIFY(w.manager.openDialog(w.window, std::move(request)));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("TextActionDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));

        auto* name = namedItem(dialog->contentItem(), QStringLiteral("name"));
        auto* fix = namedItem(dialog->contentItem(), QStringLiteral("fix"));
        auto* other = namedItem(dialog->contentItem(), QStringLiteral("other"));
        QVERIFY(name && fix && other && fix->isVisible() && other->isVisible());
        QTRY_VERIFY(name->hasActiveFocus());

        QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(fix));
        QVERIFY(fixed);
        QTRY_VERIFY(!fix->isVisible() && !other->isVisible());

        QTest::keyClick(dialog, Qt::Key_Return);
        QTRY_VERIFY(!dialogWindow(QStringLiteral("TextActionDialog")));
        QCOMPARE(accepted.value(QStringLiteral("name")).toString(), QStringLiteral("box"));
    }

    // Pressing Enter while focus is on a button activates that button instead
    // of unconditionally accepting the dialog; Enter in a field still accepts.
    void enterActivatesFocusedButton_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::newRow("question-cancel") << QStringLiteral("question");
        QTest::newRow("form-cancel") << QStringLiteral("form");
        QTest::newRow("inline-action") << QStringLiteral("inline");
    }

    void enterActivatesFocusedButton()
    {
        QFETCH(QString, kind);
        Workspace w;
        QVERIFY(w.show());
        bool accepted = false;
        int finished = 0;
        int actions = 0;
        DialogRequest request;
        request.name = QStringLiteral("ButtonEnterDialog");
        request.title = QStringLiteral("Confirm");
        request.text = QStringLiteral("Proceed?");
        if (kind == QStringLiteral("form")) {
            request.minimumSize = QSize(440, 0);
            request.fields = {{.id = QStringLiteral("name"), .label = QStringLiteral("Name"), .kind = DialogField::Kind::Text, .value = QStringLiteral("a")}};
        } else if (kind == QStringLiteral("inline")) {
            request.fields = {{.id = QStringLiteral("name"), .label = QStringLiteral("Name"), .kind = DialogField::Kind::Text, .value = QStringLiteral("a"),
                               .actionText = QStringLiteral("Run"), .action = [&](const QVariantMap&) { ++actions; }}};
        }
        request.accepted = [&](const QVariantMap&) { accepted = true; };
        request.finished = [&] { ++finished; };
        QVERIFY(w.manager.openDialog(w.window, std::move(request)));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("ButtonEnterDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));

        const QString targetName = kind == QStringLiteral("inline") ? QStringLiteral("nameAction") : QStringLiteral("DialogCancel");
        auto* button = namedItem(dialog->contentItem(), targetName);
        QVERIFY(button);
        button->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(button->hasActiveFocus());
        QTest::keyClick(dialog, Qt::Key_Return);

        if (kind == QStringLiteral("inline")) {
            QTRY_COMPARE(actions, 1);
            QVERIFY(!accepted && finished == 0);
            QVERIFY(dialogWindow(QStringLiteral("ButtonEnterDialog")));
            auto* field = namedItem(dialog->contentItem(), QStringLiteral("name"));
            QVERIFY(field);
            field->forceActiveFocus(Qt::TabFocusReason);
            QTRY_VERIFY(field->hasActiveFocus());
            QTest::keyClick(dialog, Qt::Key_Return);
            QTRY_COMPARE(finished, 1);
            QVERIFY(accepted);
            return;
        }
        QTRY_COMPARE(finished, 1);
        QVERIFY(!accepted);
    }

    // destructiveWhen updates the accept button's destructive state as fields
    // change without recreating the button.
    void destructiveWhenTracksFieldValues_data()
    {
        QTest::addColumn<bool>("form");
        QTest::newRow("question") << false;
        QTest::newRow("form") << true;
    }

    void destructiveWhenTracksFieldValues()
    {
        QFETCH(bool, form);
        Workspace w;
        QVERIFY(w.show());
        DialogRequest request;
        request.name = QStringLiteral("DestructiveToggleDialog");
        request.title = QStringLiteral("Delete");
        request.text = QStringLiteral("Delete item?");
        if (form) request.minimumSize = QSize(440, 0);
        request.fields = {{.id = QStringLiteral("forGood"), .label = QStringLiteral("Delete permanently"), .kind = DialogField::Kind::Check, .value = false}};
        request.destructiveWhen = [](const QVariantMap& values) { return values.value(QStringLiteral("forGood")).toBool(); };
        QVERIFY(w.manager.openDialog(w.window, std::move(request)));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("DestructiveToggleDialog"))));
        QVERIFY(QTest::qWaitForWindowActive(dialog));

        const QPointer<QQuickItem> accept = namedItem(dialog->contentItem(), QStringLiteral("DialogAccept"));
        auto* toggle = namedItem(dialog->contentItem(), QStringLiteral("forGood"));
        QVERIFY(accept && toggle);
        QVERIFY(!accept->property("destructive").toBool());

        QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(toggle));
        QTRY_VERIFY(accept && accept->property("destructive").toBool());

        QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(toggle));
        QTRY_VERIFY(accept && !accept->property("destructive").toBool());
    }

    // With reduced motion (the test default), a dialog reaches its final
    // visible state immediately without fading in.
    void reducedMotionShowsDialogImmediately()
    {
        Workspace w;
        QVERIFY(w.show());
        DialogRequest request;
        request.name = QStringLiteral("InstantDialog");
        request.title = QStringLiteral("Form");
        request.minimumSize = QSize(440, 0);
        QVERIFY(w.manager.openDialog(w.window, std::move(request)));
        QQuickWindow* dialog = nullptr;
        QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("InstantDialog"))));
        const auto children = dialog->contentItem()->childItems();
        QVERIFY(!children.isEmpty());
        QCOMPARE(children.constFirst()->property("shown").toDouble(), 1.0);
        QTRY_COMPARE(children.constFirst()->opacity(), 1.0);
    }

    // A dialog with a third discard button invokes discarded() without accepted(),
    // while accept and cancel keep their own outcomes.
    void discardButtonRunsDiscardedWithoutAccepting_data()
    {
        QTest::addColumn<bool>("form");
        QTest::newRow("alert") << false;
        QTest::newRow("form") << true;
    }

    void discardButtonRunsDiscardedWithoutAccepting()
    {
        QFETCH(bool, form);
        Workspace w;
        QVERIFY(w.show());
        const auto run = [&](const char* buttonName, int expectAccept, int expectDiscard) {
            int accepted = 0, discarded = 0, finished = 0;
            DialogRequest request;
            request.name = QStringLiteral("ThreeWayDialog");
            request.title = QStringLiteral("Apply changes?");
            request.text = QStringLiteral("Unsaved edits will be lost.");
            request.acceptText = QStringLiteral("Apply");
            request.discardText = QStringLiteral("Don't save");
            request.discardDestructive = true;
            request.cancelText = QStringLiteral("Cancel");
            if (form) request.minimumSize = QSize(440, 0);
            request.accepted = [&](const QVariantMap&) { ++accepted; };
            request.discarded = [&] { ++discarded; };
            request.finished = [&] { ++finished; };
            QVERIFY(w.manager.openDialog(w.window, std::move(request)));
            QQuickWindow* dialog = nullptr;
            QTRY_VERIFY((dialog = dialogWindow(QStringLiteral("ThreeWayDialog"))));
            QVERIFY(QTest::qWaitForWindowActive(dialog));
            auto* button = namedItem(dialog->contentItem(), QString::fromLatin1(buttonName));
            QVERIFY(button && button->isVisible());
            QTest::mouseClick(dialog, Qt::LeftButton, {}, centre(button));
            QTRY_COMPARE(finished, 1);
            QCOMPARE(accepted, expectAccept);
            QCOMPARE(discarded, expectDiscard);
        };
        run("DialogDiscard", 0, 1);
        run("DialogAccept", 1, 0);
        run("DialogCancel", 0, 0);
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickDialogsTest, "quick-dialogs", Gui)
#include "quick_dialogs_test.moc"
