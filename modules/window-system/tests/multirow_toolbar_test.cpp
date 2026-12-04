// SPDX-License-Identifier: MIT
// Toolbar rows in both areas: any number of rows, empty rows that take no
// space, moves between rows and areas that keep the strip itself, saved
// layouts of both areas, and drags that add a row only past the innermost.
#include "quick_toolbar_test_support.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QPointer>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include <limits>

using namespace window_system;
using namespace quick_toolbar_test;

namespace {

// A toolbar host in a window as a window lays it out: the top area at the
// top, the bottom area above a status line, and the content between.
struct Fixture {
    static constexpr int statusHeight = 20;
    Host h{800};
    Fixture()
    {
        h.window.resize(800, 460);
        auto* bottom = h.host->bottomArea();
        const auto anchor = [this, bottom] { bottom->setY(h.window.height() - statusHeight - bottom->height()); };
        QObject::connect(bottom, &QQuickItem::heightChanged, bottom, anchor);
        anchor();
    }
    // Content strips in the given rows of each area.
    void arrange(const QVector<QStringList>& top, const QVector<QStringList>& bottom, bool locked = true)
    {
        for (const auto& rows : {top, bottom})
            for (const auto& row : rows) for (const auto& id : row) h.addContent(id, 100);
        h.restore({{"locked", locked}, {"rows", rowsJson(top)}, {"bottomRows", rowsJson(bottom)}});
    }
    QQuickItem* area(bool bottom) const { return bottom ? h.host->bottomArea() : static_cast<QQuickItem*>(h.host); }
    ToolbarArea toolbarArea(bool bottom) const { return bottom ? ToolbarArea::Bottom : ToolbarArea::Top; }
    // Rows that show a strip.
    int visibleRows(bool bottom) const
    {
        QSet<int> rows;
        for (auto* item : area(bottom)->childItems())
            if (auto* strip = qobject_cast<CommandStripItem*>(item); strip && strip->isVisible() && strip->opacity() > 0)
                rows.insert(qRound(strip->y()));
        return int(rows.size());
    }
    QStringList order(bool bottom, int row) const { return h.host->toolbarRows(toolbarArea(bottom)).value(row); }
    // Between the areas, over the content.
    QPoint outside() const { return {400, 250}; }
    // Just past an area's innermost row, where a drop adds a row.
    QPoint pastInnermost(bool bottom) const
    {
        return area(bottom)->mapToScene(QPointF(80, bottom ? -uiPixels(compactRowHeight) / 2 : area(false)->height() + uiPixels(compactRowHeight) / 2)).toPoint();
    }
    QPoint over(const QString& id) const
    {
        const auto* strip = h.strip(id);
        return strip->mapToScene(QPointF(strip->width() / 2, strip->height() / 2)).toPoint();
    }
    // Every strip item the areas hold, shown or not, and anything else.
    int areaItems() const { return int(area(false)->childItems().size() + area(true)->childItems().size()); }
};

void addAreas()
{
    QTest::addColumn<bool>("bottom");
    QTest::newRow("top") << false;
    QTest::newRow("bottom") << true;
}

QVector<QStringList> oneEach(int count, const QStringList& first = {})
{
    QVector<QStringList> rows;
    for (int index = 0; index < count; ++index) rows.append({QString::number(index)});
    if (!rows.isEmpty()) rows[0] += first;
    return rows;
}

// A shown Quick workbench with a tab whose content is known.
struct Workbench {
    WindowManager manager{WindowManager::Presentation::External};
    QuickWorkspace workspace{manager};
    WindowId id;
    QPointer<QQuickItem> content;
    QPointer<QQuickWindow> view;

    explicit Workbench(WindowKind kind = WindowKind::Workbench)
    {
        workspace.setContentFactory([this](const TabOptions&, PaneId) { content = new QQuickItem; return content.data(); });
        const auto root = manager.createWindow();
        manager.addTab(root, {QStringLiteral("Content")});
        id = kind == WindowKind::Floating ? manager.createWindow(WindowKind::Floating, {}, root) : root;
        if (kind == WindowKind::Floating) manager.addTab(id, {QStringLiteral("Floating")});
    }
    void show()
    {
        QTRY_VERIFY(workspace.window(id));
        view = workspace.window(id);
        view->resize(1000, 600);
        QTRY_COMPARE(qRound(toolbarsOf(view)->width()), view->width());
    }
    // A new window saves no toolbar layout until its first edit; this one
    // changes nothing in the end.
    void commit()
    {
        QVERIFY(manager.setToolbarsLocked(id, false));
        QVERIFY(manager.setToolbarsLocked(id, true));
        QVERIFY(!strips().isEmpty());
    }
    QJsonObject strips() const { return windowRecord(manager.saveLayout(), id).value("strips").toObject(); }
};

} // namespace

class MultirowToolbarTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void arbitraryRowsGrowFromTheOuterEdge_data() { addAreas(); }
    void arbitraryRowsGrowFromTheOuterEdge();
    void vacantRowsDoNotLeaveBlankSpace_data() { addAreas(); }
    void vacantRowsDoNotLeaveBlankSpace();
    void crossAreaMovementPreservesPresentationAndCustomization();
    void publicMovementPreservesIdentityAndAppendsRows();
    void publicMovementRejectsUnboundedAndInvalidRequestsWithoutMutation();
    void bothAreasRoundTripAndRejectAmbiguousLayouts();
    void savedLayoutsContainOnlyOccupiedTrailingRows();
    void sparseLayoutsKeepLogicalRowsWithoutAllocatingEmptyWidgets_data();
    void sparseLayoutsKeepLogicalRowsWithoutAllocatingEmptyWidgets();
    void draggingOverEarlierRowsDoesNotReserveAPlaceholder_data() { addAreas(); }
    void draggingOverEarlierRowsDoesNotReserveAPlaceholder();
    void emptyBottomIsDiscoveredWithoutPreallocatingSpace();
    void dragCreatesOnlyTemporaryInnermostRows_data() { addAreas(); }
    void dragCreatesOnlyTemporaryInnermostRows();
    void draggingAcrossAreasUsesTheSameLiveStrip_data() { addAreas(); }
    void draggingAcrossAreasUsesTheSameLiveStrip();
    void aNewRowCanBeCommittedBeyondTheFormerSecondRow_data() { addAreas(); }
    void aNewRowCanBeCommittedBeyondTheFormerSecondRow();
};

// Six rows in either area are all shown, each with its own strip.
void MultirowToolbarTest::arbitraryRowsGrowFromTheOuterEdge()
{
    QFETCH(bool, bottom);
    Fixture f;
    f.arrange(bottom ? QVector<QStringList>{} : oneEach(6), bottom ? oneEach(6) : QVector<QStringList>{});
    f.h.show();
    QCOMPARE(f.visibleRows(bottom), 6);
    QCOMPARE(f.h.host->toolbarRows(f.toolbarArea(bottom)).size(), 6);
    for (int index = 0; index < 6; ++index) QCOMPARE(f.order(bottom, index), QStringList{QString::number(index)});
    QCOMPARE(f.area(!bottom)->height(), 0);
}

// Rows a move, hiding or a move to the other area leaves empty take no
// space; an area with nothing shown has no height.
void MultirowToolbarTest::vacantRowsDoNotLeaveBlankSpace()
{
    QFETCH(bool, bottom);
    Fixture f;
    f.arrange(bottom ? QVector<QStringList>{} : oneEach(4), bottom ? oneEach(4) : QVector<QStringList>{});
    f.h.show();
    const auto area = f.toolbarArea(bottom);
    QVERIFY(f.h.host->moveToolbar("1", area, 0, 1));
    QCOMPARE(f.visibleRows(bottom), 3);
    QVERIFY(f.h.host->setToolbarVisible("2", false));
    QCOMPARE(f.visibleRows(bottom), 2);
    QVERIFY(f.h.host->moveToolbar("3", f.toolbarArea(!bottom), 0, 0));
    QCOMPARE(f.visibleRows(bottom), 1);
    QVERIFY(f.h.host->setToolbarVisible("0", false));
    QVERIFY(f.h.host->setToolbarVisible("1", false));
    QCOMPARE(f.area(bottom)->height(), 0);
    QCOMPARE(f.visibleRows(bottom), 0);
    QVERIFY(f.h.host->setToolbarVisible("2", true));
    QCOMPARE(f.visibleRows(bottom), 1);
}

// A strip moved to another area and back is the same strip with the same
// buttons, hidden buttons and saved settings.
void MultirowToolbarTest::crossAreaMovementPreservesPresentationAndCustomization()
{
    Fixture f;
    f.h.addActions("tools", 4);
    f.h.sync();
    f.h.host->setToolbarsLocked(false);
    QVERIFY(f.h.host->setToolbarItemVisible("tools", "command.1", false));
    QVERIFY(f.h.host->setToolbarWidth("tools", 65));
    const QPointer<CommandStripItem> original = f.h.strip("tools");
    const QPointer<ButtonItem> button = f.h.button("tools", "command.0");
    const auto settings = f.h.settings("tools");
    QVERIFY(f.h.host->moveToolbar("tools", ToolbarArea::Bottom, 3, 0));
    QCOMPARE(f.h.strip("tools"), original.data());
    QCOMPARE(f.h.button("tools", "command.0"), button.data());
    QCOMPARE(f.h.host->toolbarState("tools")->area, ToolbarArea::Bottom);
    QVERIFY(!f.h.button("tools", "command.1")->isVisible());
    QCOMPARE(f.h.settings("tools"), settings);
    QVERIFY(f.h.host->moveToolbar("tools", ToolbarArea::Top, 4, 0));
    QCOMPARE(f.h.strip("tools"), original.data());
    QCOMPARE(f.h.host->toolbarState("tools")->area, ToolbarArea::Top);
    QCOMPARE(f.h.host->bottomArea()->height(), 0);
}

// A move through the manager changes the layout once, appends a row, keeps
// the order of a row it joins, and keeps the strip and the tab's content.
void MultirowToolbarTest::publicMovementPreservesIdentityAndAppendsRows()
{
    Workbench w;
    w.show();
    auto* host = toolbarsOf(w.view);
    const QPointer<CommandStripItem> strip = stripItem(w.view, "workspace");
    QVERIFY(strip && w.content);
    const QPointer<QQuickItem> content = w.content;
    w.commit();
    const auto settings = w.strips().value("strips").toObject().value("workspace");
    QSignalSpy changes(&w.manager, &WindowManager::layoutChanged);
    QVERIFY(w.manager.moveToolbar(w.id, "workspace", ToolbarArea::Bottom, 0));
    QCOMPARE(changes.count(), 1);
    QCOMPARE(host->toolbarRows(ToolbarArea::Bottom).value(0), QStringList{"workspace"});
    QCOMPARE(stripItem(w.view, "workspace"), strip.data());
    QCOMPARE(w.strips().value("strips").toObject().value("workspace"), settings);
    changes.clear();
    QVERIFY(w.manager.moveToolbar(w.id, "menu", ToolbarArea::Bottom, 0, 0));
    QCOMPARE(changes.count(), 1);
    QCOMPARE(host->toolbarRows(ToolbarArea::Bottom).value(0), QStringList({"menu", "workspace"}));
    const int newTopRow = int(host->toolbarRows(ToolbarArea::Top).size());
    QVERIFY(w.manager.moveToolbar(w.id, "workspace", ToolbarArea::Top, newTopRow));
    QCOMPARE(host->toolbarRows(ToolbarArea::Top).value(newTopRow), QStringList{"workspace"});
    QVERIFY(w.manager.moveToolbar(w.id, "menu", ToolbarArea::Top, newTopRow, 0));
    QCOMPARE(host->toolbarRows(ToolbarArea::Top).value(newTopRow), QStringList({"menu", "workspace"}));
    QTRY_COMPARE(host->bottomArea()->height(), 0);
    QCOMPARE(stripItem(w.view, "workspace"), strip.data());
    QVERIFY(content);
    QCOMPARE(content->window(), w.view.data());
}

// A move to no window, an unknown strip or area, a negative or unbounded
// row or index, or a row or index past the next new one changes nothing
// and announces nothing.
void MultirowToolbarTest::publicMovementRejectsUnboundedAndInvalidRequestsWithoutMutation()
{
    Workbench w;
    w.show();
    const auto saved = w.manager.saveLayout();
    QSignalSpy changes(&w.manager, &WindowManager::layoutChanged);
    const auto rejected = [&](WindowId window, const QString& strip, ToolbarArea area, int row, int index) {
        QVERIFY(!w.manager.moveToolbar(window, strip, area, row, index));
        QCOMPARE(w.manager.saveLayout(), saved);
        QCOMPARE(changes.count(), 0);
    };
    rejected({}, "workspace", ToolbarArea::Top, 0, -1);
    rejected(w.id, "missing", ToolbarArea::Top, 0, -1);
    rejected(w.id, "workspace", ToolbarArea(123), 0, -1);
    rejected(w.id, "workspace", ToolbarArea::Top, -1, -1);
    rejected(w.id, "workspace", ToolbarArea::Top, 0, -2);
    rejected(w.id, "workspace", ToolbarArea::Top, std::numeric_limits<int>::max(), -1);
    rejected(w.id, "workspace", ToolbarArea::Top, 3, -1);
    rejected(w.id, "workspace", ToolbarArea::Bottom, 1, -1);
    rejected(w.id, "workspace", ToolbarArea::Top, 0, std::numeric_limits<int>::max());
    rejected(w.id, "workspace", ToolbarArea::Bottom, 0, 1);
}

// Rows of both areas, a hidden strip among them, restore into another host.
// A layout with a strip in both areas or a row that is not a list is
// refused; one without bottom rows puts everything at the top.
void MultirowToolbarTest::bothAreasRoundTripAndRejectAmbiguousLayouts()
{
    Fixture source;
    source.arrange(oneEach(6), {});
    QVERIFY(source.h.host->moveToolbar("1", ToolbarArea::Bottom, 0, 0));
    QVERIFY(source.h.host->moveToolbar("3", ToolbarArea::Bottom, 2, 0));
    QVERIFY(source.h.host->moveToolbar("5", ToolbarArea::Bottom, 4, 0));
    source.h.host->setToolbarsLocked(false);
    QVERIFY(source.h.host->setToolbarVisible("3", false));
    const auto saved = source.h.layout;
    // Saved rows are the occupied ones, in order.
    QCOMPARE(saved.value("rows").toArray(), rowsJson({{"0"}, {"2"}, {"4"}}));
    QCOMPARE(saved.value("bottomRows").toArray(), rowsJson({{"1"}, {"3"}, {"5"}}));
    Fixture target;
    target.arrange(oneEach(6), {});
    target.h.restore(saved);
    QCOMPARE(rowsJson(target.h.host->toolbarRows(ToolbarArea::Top)), saved.value("rows").toArray());
    QCOMPARE(rowsJson(target.h.host->toolbarRows(ToolbarArea::Bottom)), saved.value("bottomRows").toArray());
    QCOMPARE(target.h.state().value("strips"), source.h.state().value("strips"));
    QCOMPARE(target.h.host->toolbarState("5")->area, ToolbarArea::Bottom);
    QVERIFY(!target.h.host->toolbarState("3")->visible);
    QVERIFY(!target.h.host->toolbarsLocked());
    auto topOnly = saved;
    topOnly.remove("bottomRows");
    topOnly.insert("rows", rowsJson({{"0", "1", "2"}, {"3", "4", "5"}}));
    target.h.restore(topOnly);
    QCOMPARE(target.order(false, 0), QStringList({"0", "1", "2"}));
    QCOMPARE(target.order(false, 1), QStringList({"3", "4", "5"}));
    QCOMPARE(target.visibleRows(true), 0);
    // The manager refuses what the host may not be given.
    Workbench w;
    w.show();
    const auto before = w.manager.saveLayout();
    auto strips = w.strips();
    auto bad = strips;
    bad.insert("bottomRows", QJsonArray{QJsonArray{"menu"}});
    QVERIFY(!w.manager.restoreLayout(withStrips(before, w.id, bad)));
    bad = strips;
    bad.insert("bottomRows", QJsonArray{42});
    QVERIFY(!w.manager.restoreLayout(withStrips(before, w.id, bad)));
    QCOMPARE(w.manager.saveLayout(), before);
}

// A saved layout has no empty rows at its end: a strip moved to the bottom
// leaves no top rows, and so do all of a floating window's strips.
void MultirowToolbarTest::savedLayoutsContainOnlyOccupiedTrailingRows()
{
    Fixture f;
    f.arrange({{"only"}}, {});
    // An edit commits the layout.
    f.h.host->setToolbarsLocked(false);
    QCOMPARE(f.h.layout.value("rows").toArray(), rowsJson({{"only"}}));
    QVERIFY(f.h.host->moveToolbar("only", ToolbarArea::Bottom, 0, 0));
    QVERIFY(f.h.layout.value("rows").toArray().isEmpty());
    QCOMPARE(f.h.layout.value("bottomRows").toArray(), rowsJson({{"only"}}));
    Workbench w(WindowKind::Floating);
    w.show();
    w.commit();
    const auto saved = w.strips();
    QCOMPARE(saved.value("rows").toArray().size(), 1);
    QVERIFY(w.manager.restoreLayout(w.manager.saveLayout()));
    QCOMPARE(w.strips(), saved);
    for (const auto& id : toolbarsOf(w.view)->toolbarIds())
        QVERIFY(w.manager.moveToolbar(w.id, id, ToolbarArea::Bottom, 0, -1));
    QVERIFY(w.strips().value("rows").toArray().isEmpty());
}

void MultirowToolbarTest::sparseLayoutsKeepLogicalRowsWithoutAllocatingEmptyWidgets_data()
{
    QTest::addColumn<bool>("bottom");
    QTest::addColumn<bool>("unknown");
    for (bool bottom : {false, true}) for (bool unknown : {false, true})
        QTest::newRow(qPrintable(QString("%1-%2").arg(bottom ? "bottom" : "top", unknown ? "unknown" : "empty"))) << bottom << unknown;
}

// A layout with 100,000 empty rows, or rows of strips this host does not
// have, keeps the strips' row numbers without an item per row, through
// moves, hiding, a drag and its cancel.
void MultirowToolbarTest::sparseLayoutsKeepLogicalRowsWithoutAllocatingEmptyWidgets()
{
    QFETCH(bool, bottom);
    QFETCH(bool, unknown);
    constexpr int count = 100000;
    Fixture f;
    f.arrange({{"early"}, {"late"}}, {}, false);
    const QPointer<CommandStripItem> early = f.h.strip("early");
    const QPointer<CommandStripItem> late = f.h.strip("late");
    const int items = f.areaItems();
    QJsonArray rows;
    for (int index = 0; index < count; ++index)
        rows.append(unknown ? QJsonArray{QString("not-installed.%1").arg(index)} : QJsonArray{});
    rows[5] = QJsonArray{"early"};
    rows[count - 1] = QJsonArray{"late"};
    f.h.restore({{"locked", false}, {"rows", bottom ? QJsonArray{} : rows}, {"bottomRows", bottom ? rows : QJsonArray{}}});
    f.h.show();
    QCOMPARE(f.order(bottom, 5), QStringList{"early"});
    QCOMPARE(f.order(bottom, count - 1), QStringList{"late"});
    QCOMPARE(f.visibleRows(bottom), 2);
    QCOMPARE(f.areaItems(), items);
    const auto area = f.toolbarArea(bottom);
    QVERIFY(f.h.host->moveToolbar("late", area, count - 2, 0));
    QCOMPARE(f.order(bottom, count - 2), QStringList{"late"});
    QVERIFY(f.order(bottom, count - 1).isEmpty());
    QCOMPARE(f.h.strip("late"), late.data());
    QVERIFY(f.h.host->moveToolbar("early", f.toolbarArea(!bottom), 0, 0));
    QCOMPARE(f.h.strip("early"), early.data());
    QCOMPARE(f.visibleRows(bottom), 1);
    QCOMPARE(f.visibleRows(!bottom), 1);
    QVERIFY(f.h.host->setToolbarVisible("late", false));
    QCOMPARE(f.visibleRows(bottom), 0);
    QVERIFY(f.h.host->setToolbarVisible("late", true));
    QCOMPARE(f.h.strip("late"), late.data());
    QCOMPARE(f.visibleRows(bottom), 1);
    const auto saved = f.h.state();
    f.h.startDrag("early", f.over("late"));
    QCOMPARE(f.areaItems(), items);
    QCOMPARE(f.h.strip("early"), early.data());
    QCOMPARE(f.h.strip("late"), late.data());
    f.h.cancel();
    QCOMPARE(f.h.state(), saved);
    QCOMPARE(f.areaItems(), items);
    QCOMPARE(f.order(bottom, count - 2), QStringList{"late"});
}

// Dragging over the rows before the innermost adds no row and changes no
// saved layout; past the innermost row it adds one, and Esc takes it away.
void MultirowToolbarTest::draggingOverEarlierRowsDoesNotReserveAPlaceholder()
{
    QFETCH(bool, bottom);
    Fixture f;
    const auto rows = oneEach(3, {"moving"});
    f.arrange(bottom ? QVector<QStringList>{} : rows, bottom ? rows : QVector<QStringList>{}, false);
    f.h.show();
    const auto saved = f.h.state();
    const auto snapshot = f.h.layout;
    f.h.startDrag("moving", f.over("0"));
    QCOMPARE(f.visibleRows(bottom), 3);
    QCOMPARE(f.area(!bottom)->height(), 0);
    QCOMPARE(f.h.layout, snapshot);
    QTest::mouseMove(&f.h.window, f.over("2"));
    QCOMPARE(f.visibleRows(bottom), 3);
    QTest::mouseMove(&f.h.window, f.pastInnermost(bottom));
    QCOMPARE(f.visibleRows(bottom), 4);
    QCOMPARE(f.area(!bottom)->height(), 0);
    f.h.cancel();
    QCOMPARE(f.visibleRows(bottom), 3);
    QCOMPARE(f.h.state(), saved);
    QCOMPARE(f.h.layout, snapshot);
}

// An empty bottom area takes no space, even while a strip is dragged over
// the content; just above it a drop row appears, and Esc removes it.
void MultirowToolbarTest::emptyBottomIsDiscoveredWithoutPreallocatingSpace()
{
    Fixture f;
    f.arrange({{"moving", "stays"}}, {}, false);
    f.h.show();
    const auto saved = f.h.state();
    const auto snapshot = f.h.layout;
    QCOMPARE(f.h.host->bottomArea()->height(), 0);
    f.h.startDrag("moving", f.outside());
    QCOMPARE(f.h.host->bottomArea()->height(), 0);
    QTest::mouseMove(&f.h.window, f.pastInnermost(true));
    QCOMPARE(f.visibleRows(true), 1);
    QCOMPARE(f.visibleRows(false), 1);
    QCOMPARE(f.h.layout, snapshot);
    f.h.cancel();
    QCOMPARE(f.h.host->bottomArea()->height(), 0);
    QCOMPARE(f.visibleRows(true), 0);
    QCOMPARE(f.h.state(), saved);
    QVERIFY(f.h.strip("moving")->isVisible());
    QCOMPARE(f.h.strip("moving")->opacity(), 1.0);
}

// A strip dragged out of its row leaves no empty row; past the innermost
// row it shows in a new row of its own, gone again when the pointer leaves.
void MultirowToolbarTest::dragCreatesOnlyTemporaryInnermostRows()
{
    QFETCH(bool, bottom);
    Fixture f;
    const QVector<QStringList> rows{{"first"}, {"second"}};
    f.arrange(bottom ? QVector<QStringList>{} : rows, bottom ? rows : QVector<QStringList>{}, false);
    f.h.show();
    const auto saved = f.h.state();
    const auto snapshot = f.h.layout;
    f.h.startDrag("first", f.outside());
    QCOMPARE(f.h.strip("first")->opacity(), 0.0);
    QCOMPARE(f.h.layout, snapshot);
    QCOMPARE(f.visibleRows(bottom), 1);
    QCOMPARE(f.area(!bottom)->height(), 0);
    QTest::mouseMove(&f.h.window, f.pastInnermost(bottom));
    QCOMPARE(f.visibleRows(bottom), 2);
    QCOMPARE(f.area(!bottom)->height(), 0);
    const auto areaRows = f.h.host->toolbarRows(f.toolbarArea(bottom));
    QVERIFY(areaRows.contains(QStringList{"first"}));
    QVERIFY(areaRows.contains(QStringList{"second"}));
    QTest::mouseMove(&f.h.window, f.outside());
    QCOMPARE(f.visibleRows(bottom), 1);
    f.h.cancel();
    QCOMPARE(f.h.state(), saved);
    QCOMPARE(f.visibleRows(bottom), 2);
}

// Dropped in the other area, the strip is the same item, shown, and no
// area keeps an empty row on screen.
void MultirowToolbarTest::draggingAcrossAreasUsesTheSameLiveStrip()
{
    QFETCH(bool, bottom);
    Fixture f;
    f.arrange(bottom ? QVector<QStringList>{{"stays"}} : QVector<QStringList>{{"moving", "stays"}},
              bottom ? QVector<QStringList>{{"moving"}} : QVector<QStringList>{}, false);
    f.h.show();
    const QPointer<CommandStripItem> original = f.h.strip("moving");
    f.h.startDrag("moving", f.outside());
    const auto point = bottom ? f.over("stays") : f.pastInnermost(true);
    QTest::mouseMove(&f.h.window, point);
    f.h.drop(point);
    QCOMPARE(f.h.host->toolbarState("moving")->area, bottom ? ToolbarArea::Top : ToolbarArea::Bottom);
    QCOMPARE(f.h.strip("moving"), original.data());
    QVERIFY(original->isVisible());
    QCOMPARE(original->opacity(), 1.0);
    QCOMPARE(f.visibleRows(true), bottom ? 0 : 1);
    QCOMPARE(f.visibleRows(false), 1);
    QCOMPARE(f.h.host->bottomArea()->height() > 0, !bottom);
}

// With four rows already, a drop past the innermost row commits a fifth.
void MultirowToolbarTest::aNewRowCanBeCommittedBeyondTheFormerSecondRow()
{
    QFETCH(bool, bottom);
    Fixture f;
    f.arrange(bottom ? QVector<QStringList>{{"moving"}} : oneEach(4, {"moving"}),
              bottom ? oneEach(4) : QVector<QStringList>{}, false);
    f.h.show();
    f.h.startDrag("moving", f.outside());
    const auto point = f.pastInnermost(bottom);
    QTest::mouseMove(&f.h.window, point);
    f.h.drop(point);
    QCOMPARE(f.order(bottom, 4), QStringList{"moving"});
    QCOMPARE(f.visibleRows(bottom), 5);
    const auto saved = f.h.layout.value(bottom ? "bottomRows" : "rows").toArray();
    QCOMPARE(saved.size(), 5);
    QCOMPARE(saved.last(), QJsonValue(QJsonArray{"moving"}));
}

QTEST_MAIN(MultirowToolbarTest)
#include "multirow_toolbar_test.moc"
