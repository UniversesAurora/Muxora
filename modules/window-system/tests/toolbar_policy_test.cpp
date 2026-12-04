// SPDX-License-Identifier: MIT
// A strip that must be elastic owns its row's spare width: the API, the
// options menu, moves, drags and saved layouts cannot take it away or put
// a second owner in its row, and a window's title is such a strip. The
// sizing command changes only the strip it names.
#include "quick_toolbar_test_support.hpp"
#include "quick_menu_test_support.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QPointer>
#include <QQuickWindow>
#include <QTest>

using namespace window_system;
using namespace quick_toolbar_test;

namespace {
// The title's constraints: compressible down to 96 and always elastic.
constexpr StripConstraints required{true, true, 96, true};
} // namespace

class ToolbarPolicyTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void requiredSizingOverridesApiAndCustomization();
    void dragDemotesIncomingElasticAndCancellationRestoresIt();
    void movingTheOwnerResolvesTheDestinationRow();
    void conflictingHostPoliciesAreRejectedAtomically();
    void policyRequestsDuringDragUseTheCommittedRows();
    void savedContentTitleRecoversMenuResetAndRightAnchoring();
    void windowTitlePolicyCannotBeChanged_data();
    void windowTitlePolicyCannotBeChanged();
    void sizingCommandChangesOnlyTheRequestedStrip();
};

// The required strip is elastic whatever it was registered with; neither it
// nor its row neighbour can change sizing, and the options menus offer no
// sizing. Hidden, it still owns the row.
void ToolbarPolicyTest::requiredSizingOverridesApiAndCustomization()
{
    Host h(800);
    h.addContent("required", 100, StripSizing::Content, required);
    h.addContent("ordinary", 100);
    h.sync();
    QVERIFY(h.host->toolbarState("required")->elastic);
    const auto before = h.state();
    QVERIFY(!h.host->setToolbarElastic("required", false));
    QVERIFY(!h.host->setToolbarElastic("ordinary", true));
    QCOMPARE(h.state(), before);
    for (const auto* id : {"required", "ordinary"}) {
        const auto options = h.options(id);
        QVERIFY(!options.isEmpty());
        QVERIFY(!entry(options, "StripElasticAction"));
    }
    QVERIFY(h.host->setToolbarVisible("required", false));
    QVERIFY(!h.host->setToolbarElastic("ordinary", true));
    QVERIFY(h.host->setToolbarVisible("required", true));
    QVERIFY(h.host->toolbarState("required")->elastic);
    QVERIFY(!h.host->toolbarState("ordinary")->elastic);
}

// An elastic strip dragged into the required strip's row is content-sized
// there; Esc gives its sizing back. A move does the same.
void ToolbarPolicyTest::dragDemotesIncomingElasticAndCancellationRestoresIt()
{
    Host h(800);
    h.addContent("required", 100, StripSizing::Content, required);
    h.addContent("incoming", 100, StripSizing::Elastic);
    h.arrange({{"required"}, {"incoming"}}, false);
    h.show();
    const auto original = h.state();
    const auto snapshot = h.layout;
    h.startDrag("incoming", h.rowPoint(0, 30));
    QVERIFY(h.order(0).contains("incoming"));
    QVERIFY(h.host->toolbarState("required")->elastic);
    QVERIFY(!h.host->toolbarState("incoming")->elastic);
    h.cancel();
    QCOMPARE(h.state(), original);
    QCOMPARE(h.layout, snapshot);
    QVERIFY(h.host->moveToolbar("incoming", ToolbarArea::Top, 0, 0));
    QVERIFY(!h.host->toolbarState("incoming")->elastic);
    QVERIFY(h.host->toolbarState("required")->elastic);
}

// Moved into another row, the required strip takes it over; the elastic
// strip there becomes content-sized and may be elastic again elsewhere.
void ToolbarPolicyTest::movingTheOwnerResolvesTheDestinationRow()
{
    Host h(800);
    h.addContent("required", 100, StripSizing::Content, required);
    h.addContent("elastic", 100, StripSizing::Elastic);
    h.arrange({{"required"}, {"elastic"}});
    QVERIFY(h.host->toolbarState("elastic")->elastic);
    QVERIFY(h.host->moveToolbar("required", ToolbarArea::Top, 1, 0));
    QVERIFY(h.host->toolbarState("required")->elastic);
    QVERIFY(!h.host->toolbarState("elastic")->elastic);
    QVERIFY(h.host->moveToolbar("elastic", ToolbarArea::Top, 0, 0));
    QVERIFY(h.host->setToolbarElastic("elastic", true));
}

// Two required strips never share a row: a move or a drop that would put
// them together is refused and changes nothing.
void ToolbarPolicyTest::conflictingHostPoliciesAreRejectedAtomically()
{
    Host h(800);
    h.addContent("first", 100, StripSizing::Content, required);
    h.addContent("second", 100, StripSizing::Content, required);
    h.arrange({{"first"}, {"second"}}, false);
    h.show();
    const auto twoRows = h.state();
    QVERIFY(!h.host->moveToolbar("second", ToolbarArea::Top, 0, 1));
    QCOMPARE(h.state(), twoRows);
    const auto snapshot = h.layout;
    const auto destination = h.rowPoint(0, 30);
    h.startDrag("second", destination);
    QCOMPARE(h.order(0), QStringList{"first"});
    h.drop(destination);
    QCOMPARE(h.state(), twoRows);
    QCOMPARE(h.layout, snapshot);
}

// While the required strip is dragged out of its row, requests are checked
// against the rows a cancel restores: its neighbour cannot become elastic,
// and the request ends the drag without a change. A drag cannot bring a
// required strip into another required strip's row either.
void ToolbarPolicyTest::policyRequestsDuringDragUseTheCommittedRows()
{
    {
        Host h(800);
        h.addContent("required", 100, StripSizing::Content, required);
        h.addContent("ordinary", 100);
        h.addContent("other", 100);
        h.arrange({{"required", "ordinary"}, {"other"}}, false);
        h.show();
        const auto before = h.state();
        h.startDrag("required", h.rowPoint(1, 30));
        QVERIFY(!h.order(0).contains("required"));
        QVERIFY(!h.host->setToolbarElastic("ordinary", true));
        QVERIFY(!h.window.mouseGrabberItem());
        QCOMPARE(h.state(), before);
        QTest::mouseRelease(&h.window, Qt::LeftButton, Qt::NoModifier, h.rowPoint(1, 30));
    }
    Host h(800);
    h.addContent("required", 100, StripSizing::Content, required);
    h.addContent("ordinary", 100);
    h.addContent("other-owner", 100, StripSizing::Content, required);
    h.arrange({{"required", "ordinary"}, {"other-owner"}}, false);
    h.show();
    const auto guarded = h.state();
    const auto destination = h.rowPoint(1, 30);
    h.startDrag("required", destination);
    QVERIFY(!h.order(1).contains("required"));
    QVERIFY(!h.host->moveToolbar("other-owner", ToolbarArea::Top, 0, 0));
    QCOMPARE(h.state(), guarded);
    QTest::mouseRelease(&h.window, Qt::LeftButton, Qt::NoModifier, destination);
    h.startDrag("required", destination);
    h.drop(destination);
    QCOMPARE(h.state(), guarded);
}

// A saved workbench layout with a content-sized title and wide requests:
// the title is elastic again, resetting the menu's width keeps the menu's
// right edge and the window controls where they are, and the controls stay
// at the right edge when the window widens.
void ToolbarPolicyTest::savedContentTitleRecoversMenuResetAndRightAnchoring()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto id = manager.createWindow(WindowKind::Workbench, {"Regression", QSize(1319, 843)});
    manager.addTab(id, {QStringLiteral("Content")});
    QTRY_VERIFY(workspace.window(id));
    const QPointer<QQuickWindow> view(workspace.window(id));
    auto* host = toolbarsOf(view);
    QPointer<CommandStripItem> menu;
    QTRY_VERIFY((menu = stripItem(view, "menu")) && menu->width() > 0);
    QTRY_COMPARE(qRound(host->width()), view->width());
    const int naturalMenu = qRound(menu->width());
    // A minimal saved strip layout of the kind that was reported.
    auto snapshot = manager.saveLayout();
    auto old = windowRecord(snapshot, id).value("strips").toObject();
    old.insert("locked", false);
    old.insert("rows", QJsonArray{QJsonArray{"workspace", "title", "menu", "caption-controls"}, QJsonArray{}});
    auto values = old.value("strips").toObject();
    for (const QString strip : {"workspace", "title", "menu", "caption-controls"}) {
        auto entry = values.value(strip).toObject();
        entry.insert("sizing", "content");
        entry.insert("width", strip == "title" ? 717 : strip == "caption-controls" ? 531 : -1);
        if (strip == "menu") entry.insert("naturalWidthPriority", true);
        values.insert(strip, entry);
    }
    old.insert("strips", values);
    QVERIFY(manager.restoreLayout(withStrips(snapshot, id, old)));
    QTRY_VERIFY(!manager.toolbarsLocked(id));
    QVERIFY(manager.toolbarState(id, "title")->elastic);
    QVERIFY(!manager.toolbarState(id, "menu")->elastic);
    QVERIFY(manager.setToolbarWidth(id, "menu", 60));
    QTRY_COMPARE(qRound(menu->width()), uiPixels(60));
    const int menuRight = qRound(menu->x() + menu->width());
    auto* controls = stripItem(view, "caption-controls");
    const QRectF controlsBounds(controls->position(), controls->size());
    QVERIFY(manager.execute("window.toolbar.resetSize", {{"strip", "menu"}}, id));
    // Unlocked, the menu's natural width has the handle too.
    QTRY_COMPARE(qRound(menu->width()), naturalMenu + uiPixels(stripHandleWidth));
    QCOMPARE(qRound(menu->x() + menu->width()), menuRight);
    QCOMPARE(QRectF(controls->position(), controls->size()), controlsBounds);
    QVERIFY(stripItem(view, "title")->width() >= uiPixels(96));
    const auto normalized = windowRecord(manager.saveLayout(), id).value("strips").toObject();
    QCOMPARE(normalized.value("strips").toObject().value("title").toObject().value("sizing"), QJsonValue("elastic"));
    QVERIFY(manager.restoreLayout(manager.saveLayout()));
    QCOMPARE(windowRecord(manager.saveLayout(), id).value("strips").toObject(), normalized);
    const auto inset = [&] { return host->width() - (controls->x() + controls->width()); };
    const auto rightInset = inset();
    view->resize(view->width() + 180, view->height());
    QTRY_COMPARE(qRound(host->width()), view->width());
    QCOMPARE(inset(), rightInset);
}

void ToolbarPolicyTest::windowTitlePolicyCannotBeChanged_data()
{
    QTest::addColumn<bool>("floating");
    QTest::newRow("workbench") << false;
    QTest::newRow("floating") << true;
}

// A window's title stays elastic; in a workbench the menu beside it cannot
// be elastic until it moves to another row.
void ToolbarPolicyTest::windowTitlePolicyCannotBeChanged()
{
    QFETCH(bool, floating);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto root = manager.createWindow();
    manager.addTab(root, {QStringLiteral("Content")});
    const auto id = floating ? manager.createWindow(WindowKind::Floating, {}, root) : root;
    if (floating) manager.addTab(id, {QStringLiteral("Floating")});
    QTRY_VERIFY(workspace.window(id) && manager.toolbarState(id, "title"));
    auto* host = toolbarsOf(workspace.window(id));
    QVERIFY(manager.toolbarState(id, "title")->elastic);
    QVERIFY(!host->isToolbarSizingEditable("title"));
    const auto before = windowRecord(manager.saveLayout(), id).value("strips");
    QVERIFY(!manager.execute("window.toolbar.setSizing", {{"strip", "title"}, {"sizing", "content"}}, id));
    QCOMPARE(windowRecord(manager.saveLayout(), id).value("strips"), before);
    if (floating) return;
    QVERIFY(!manager.execute("window.toolbar.setSizing", {{"strip", "menu"}, {"sizing", "elastic"}}, id));
    QVERIFY(manager.moveToolbar(id, "menu", ToolbarArea::Top, 1, 0));
    QVERIFY(manager.execute("window.toolbar.setSizing", {{"strip", "menu"}, {"sizing", "elastic"}}, id));
    QVERIFY(manager.toolbarState(id, "menu")->elastic);
}

// The sizing command changes only the strip it names and rejects unknown
// strips and sizings without a change; without a strip it offers the
// strips whose sizing can change, and the one chosen with the keyboard
// toggles.
void ToolbarPolicyTest::sizingCommandChangesOnlyTheRequestedStrip()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto id = manager.createWindow();
    manager.addTab(id, {QStringLiteral("Content")});
    QTRY_VERIFY(workspace.window(id) && manager.toolbarState(id, "workspace"));
    auto* view = workspace.window(id);
    view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
    const auto strips = [&] { return windowRecord(manager.saveLayout(), id).value("strips"); };
    const auto before = strips();
    QVERIFY(!manager.execute("window.toolbar.setSizing", {{"strip", "missing"}, {"sizing", "elastic"}}, id));
    QVERIFY(!manager.execute("window.toolbar.setSizing", {{"strip", "title"}, {"sizing", "invalid"}}, id));
    QVERIFY(!manager.execute("window.toolbar.setSizing", {{"strip", "title"}, {"sizing", "content"}}, id));
    QCOMPARE(strips(), before);
    QVERIFY(manager.execute("window.toolbar.setSizing", {{"strip", "workspace"}, {"sizing", "elastic"}}, id));
    QVERIFY(manager.toolbarState(id, "workspace")->elastic);
    QVERIFY(manager.toolbarState(id, "title")->elastic);
    QVERIFY(!manager.toolbarState(id, "menu")->elastic);
    QVERIFY(manager.execute("window.toolbar.setSizing", {{"strip", "workspace"}, {"sizing", "content"}}, id));
    QVERIFY(!manager.toolbarState(id, "workspace")->elastic);
    QVERIFY(manager.execute("window.toolbar.setSizing", {}, id));
    QQuickWindow* menu = nullptr;
    QTRY_VERIFY((menu = quick_menu_test::popup(view)));
    QVERIFY(QTest::qWaitForWindowExposed(menu));
    // One row: only the workspace strip's sizing can change.
    int rows = 0;
    for (QList<QQuickItem*> items{menu->contentItem()}; !items.isEmpty();) {
        auto* item = items.takeFirst();
        if (item->property("highlighted").isValid() && item->isVisible()) ++rows;
        items += item->childItems();
    }
    QCOMPARE(rows, 1);
    QTest::keyClick(menu, Qt::Key_Down); QTest::keyClick(menu, Qt::Key_Return);
    QTRY_VERIFY(manager.toolbarState(id, "workspace")->elastic);
    QVERIFY(manager.toolbarState(id, "title")->elastic);
    QVERIFY(!manager.toolbarState(id, "menu")->elastic);
}

QTEST_MAIN(ToolbarPolicyTest)
#include "toolbar_policy_test.moc"
