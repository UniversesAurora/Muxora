// SPDX-License-Identifier: MIT
#include <QAbstractListModel>
#include <QAccessible>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTest>
#include <QWheelEvent>
#include <QtQuickTest>
#include <glass_ui/glass_ui.hpp>
#include <memory>

using namespace Qt::StringLiterals;

// Keyboard navigation, rubber-band selection and auto-scrolling, column menu,
// column drag reorder, and divider auto-fit for ItemGrid and Table.
class ItemViewsTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { glass_ui::registerModule(); }

    void init()
    {
        engine_ = std::make_unique<QQmlEngine>();
        view_ = std::make_unique<QQuickView>(engine_.get(), nullptr);
        view_->resize(520, 360);
        view_->show();
        view_->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view_.get()));
    }

    void cleanup()
    {
        view_.reset();
        engine_.reset();
    }

    void itemGridMovesByArrowsInRows()
    {
        // Width 340, inset 10 -> 320 available; preferredCellWidth 100 -> 3 columns.
        load(R"(
            property string log
            property var selected: ({})
            function syncModel() {
                grid.model = Array.from({length: 10}, (_, i) => ({name: "item" + i, chosen: !!selected[i]}))
            }
            ItemGrid {
                id: grid
                objectName: "grid"
                width: 340; height: 260
                preferredCellWidth: 100
                cellHeight: 80
                selectedRole: "chosen"
                findsTyped: true
                onSelectionRequested: (index, modifiers) => {
                    page.log += index + (modifiers === Qt.ShiftModifier ? "+shift" : modifiers === Qt.ControlModifier ? "+ctrl" : "") + ";"
                    if (index < 0) page.selected = {}
                    else if (modifiers & Qt.ControlModifier) {
                        const next = Object.assign({}, page.selected)
                        if (next[index]) delete next[index]
                        else next[index] = true
                        page.selected = next
                    } else if (!(modifiers & Qt.ShiftModifier)) {
                        const next = {}
                        next[index] = true
                        page.selected = next
                    }
                    page.syncModel()
                    grid.currentIndex = index
                }
                onActivated: index => page.log += "open " + index + ";"
                onTyped: text => page.log += "type " + text + ";"
            }
            Component.onCompleted: { syncModel(); grid.currentIndex = -1 }
        )");
        auto* grid = item("grid");
        grid->forceActiveFocus();
        QCOMPARE(grid->property("columns").toInt(), 3);

        // Start from none: Down lands on 0, Right -> 1, Down -> 4, Left -> 3, Up -> 0.
        key(Qt::Key_Down);
        QCOMPARE(grid->property("currentIndex").toInt(), 0);
        key(Qt::Key_Right);
        QCOMPARE(grid->property("currentIndex").toInt(), 1);
        key(Qt::Key_Down);
        QCOMPARE(grid->property("currentIndex").toInt(), 4);
        key(Qt::Key_Left);
        QCOMPARE(grid->property("currentIndex").toInt(), 3);
        key(Qt::Key_Up);
        QCOMPARE(grid->property("currentIndex").toInt(), 0);

        // Shift extends selection; End jumps to last item (9), Home back to 0.
        key(Qt::Key_Right, Qt::ShiftModifier);
        QVERIFY(takeLog().contains("1+shift;"));
        key(Qt::Key_End);
        QCOMPARE(grid->property("currentIndex").toInt(), 9);
        key(Qt::Key_Home);
        QCOMPARE(grid->property("currentIndex").toInt(), 0);
        takeLog();

        // Ctrl+Arrow moves focus without changing selection; Ctrl+Space toggles it.
        key(Qt::Key_Down, Qt::ControlModifier);
        QCOMPARE(grid->property("currentIndex").toInt(), 3);
        QCOMPARE(takeLog(), QString());
        key(Qt::Key_Space, Qt::ControlModifier);
        QCOMPARE(takeLog(), QStringLiteral("3+ctrl;"));

        // Enter activates current item; typing reports search text.
        key(Qt::Key_Return);
        key(Qt::Key_I);
        QCOMPARE(takeLog(), QStringLiteral("open 3;type i;"));
    }

    void itemGridMovesByArrowsInColumnsAndScrollsHorizontally()
    {
        // Height 110, top/bottom margin 5 -> 100 available; cellHeight 25 -> 4 rows per column.
        load(R"(
            ItemGrid {
                id: grid
                objectName: "grid"
                width: 300; height: 110
                flow: GridView.FlowTopToBottom
                fillsWidth: false
                preferredCellWidth: 120
                cellHeight: 25
                model: Array.from({length: 30}, (_, i) => ({name: "row" + i}))
            }
        )");
        auto* grid = item("grid");
        grid->forceActiveFocus();
        QCOMPARE(grid->property("rows").toInt(), 4);

        key(Qt::Key_Down);
        QCOMPARE(grid->property("currentIndex").toInt(), 0);
        key(Qt::Key_Down);
        QCOMPARE(grid->property("currentIndex").toInt(), 1);
        // Right jumps to the same row in the next column (+4).
        key(Qt::Key_Right);
        QCOMPARE(grid->property("currentIndex").toInt(), 5);
        key(Qt::Key_Left);
        QCOMPARE(grid->property("currentIndex").toInt(), 1);
        key(Qt::Key_PageDown);
        QVERIFY(grid->property("currentIndex").toInt() > 5);
        key(Qt::Key_Home);
        QCOMPARE(grid->property("currentIndex").toInt(), 0);

        // Vertical wheel turns scroll horizontal-only List view rightwards.
        const double before = grid->property("contentX").toDouble();
        QTest::wheelEvent(view_.get(), QPointF(150, 55), {0, -120});
        QTRY_VERIFY(grid->property("contentX").toDouble() > before);
    }

    void itemGridRubberBandSelectsScrollsAndDistinguishesDrag()
    {
        load(R"(
            property var picked: []
            property int lastModifiers: 0
            property int dragCount: 0
            property var chosenMap: ({0: true})
            function rebuild() {
                grid.model = Array.from({length: 40}, (_, i) => ({name: "f" + i, chosen: !!chosenMap[i]}))
            }
            ItemGrid {
                id: grid
                objectName: "grid"
                width: 340; height: 220
                preferredCellWidth: 100
                cellHeight: 90
                selectedRole: "chosen"
                draggable: true
                delegate: ItemGridCell {
                    id: cell
                    function hitsContent(x: real, y: real): bool {
                        return x >= 25 && x <= 75 && y >= 15 && y <= 75
                    }
                    Rectangle { x: 25; y: 15; width: 50; height: 60; color: cell.chosen ? "blue" : "gray" }
                }
                onBandSelectionRequested: (ranges, modifiers, start) => {
                    page.picked = Array.from(ranges)
                    page.lastModifiers = modifiers
                }
                onDragStarted: ++page.dragCount
            }
            Component.onCompleted: rebuild()
        )");
        auto* grid = item("grid");
        QQuickItem* first = named(grid, u"GridItem/f0"_s);
        QVERIFY(first);

        // Pressing on an item's content starts a drag, never a rubber band.
        const QPoint onFirst = first->mapToScene({50, 45}).toPoint();
        press(onFirst);
        move(onFirst + QPoint(30, 0));
        release(onFirst + QPoint(30, 0));
        QCOMPARE(view_->rootObject()->property("dragCount").toInt(), 1);
        QVERIFY(view_->rootObject()->property("picked").toList().isEmpty());

        // Dragging from blank margin of the grid draws the rubber band and auto-scrolls near bottom edge.
        const double startY = grid->property("contentY").toDouble();
        const QPoint blank = grid->mapToScene({4, 4}).toPoint();
        const QPoint nearBottom = grid->mapToScene({280, grid->height() - 4}).toPoint();
        press(blank, Qt::ControlModifier);
        move(blank + QPoint(40, 40));
        move(nearBottom);
        QTRY_VERIFY(grid->property("contentY").toDouble() > startY);
        QTRY_VERIFY(view_->rootObject()->property("picked").toList().size() >= 2 * 2); // Rows.
        QCOMPARE(view_->rootObject()->property("lastModifiers").toInt(), int(Qt::ControlModifier));
        release(nearBottom);
    }

    // A folder can be read again while the button is down: the row that was
    // pressed is another one then, or none.
    void aPressMeansNothingOnceTheItemIsGone()
    {
        load(R"(
            property var picked: []
            property int dragCount: 0
            property var entries: Array.from({length: 4}, (_, i) => ({name: "n" + i, chosen: i === 3}))
            Table {
                objectName: "table"
                width: 300; height: 200
                rowHeight: 24
                selectedRole: "chosen"
                draggable: true
                columns: [TableColumn { title: "Name"; role: "name"; width: 200 }]
                model: page.entries
                onSelectionRequested: index => page.picked.push(index)
                onDragStarted: ++page.dragCount
            }
            ItemGrid {
                objectName: "grid"
                y: 200
                width: 500; height: 100
                preferredCellWidth: 100
                cellHeight: 90
                selectedRole: "chosen"
                draggable: true
                delegate: ItemGridCell {}
                model: page.entries
                onSelectionRequested: index => page.picked.push(index)
                onDragStarted: ++page.dragCount
            }
        )");
        QQuickItem* page = view_->rootObject();
        const QVariant all = page->property("entries");
        for (const auto& [view, name] : {std::pair("table", u"TableRow/n3"_s), std::pair("grid", u"GridItem/n3"_s)}) {
            for (const bool drags : {false, true}) {
                QQuickItem* last = named(item(view), name);
                QVERIFY(last);
                const QPoint point = centerOf(last);
                press(point);
                page->setProperty("entries", all.toList().first(2));
                QTRY_VERIFY(!named(item(view), name));
                if (drags)
                    move(point + QPoint(30, 0));
                release(point);
                page->setProperty("entries", all);
                QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
            }
        }
        QCOMPARE(page->property("picked").toList(), QVariantList());
        QCOMPARE(page->property("dragCount").toInt(), 0);
    }

    void tableRubberBandStartsBesideNameAndScrolls()
    {
        load(R"(
            property var picked: []
            property int dragCount: 0
            Table {
                id: table
                objectName: "table"
                width: 420; height: 160
                rowHeight: 24
                selectedRole: "chosen"
                draggable: true
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 200 },
                    TableColumn { title: "Size"; role: "size"; width: 100 }
                ]
                model: Array.from({length: 30}, (_, i) => ({name: "n" + i, size: i, chosen: i === 0}))
                onBandSelectionRequested: ranges => page.picked = Array.from(ranges)
                onDragStarted: ++page.dragCount
            }
        )");
        auto* table = item("table");
        QQuickItem* row0 = named(table, u"TableRow/n0"_s);
        QQuickItem* row1 = named(table, u"TableRow/n1"_s);
        QVERIFY(row0 && row1);

        // Already selected row starts a drag even when pressed on its right half.
        const QPoint onSelectedRight = row0->mapToScene({row0->width() - 30, row0->height() / 2}).toPoint();
        press(onSelectedRight);
        move(onSelectedRight + QPoint(40, 0));
        release(onSelectedRight + QPoint(40, 0));
        QCOMPARE(view_->rootObject()->property("dragCount").toInt(), 1);
        QVERIFY(view_->rootObject()->property("picked").toList().isEmpty());

        // Unselected row pressed outside the name starts a rubber band and auto-scrolls at the bottom.
        const double startY = table->property("contentY").toDouble();
        const QPoint blankOnRow1 = row1->mapToScene({row1->width() - 30, row1->height() / 2}).toPoint();
        const QPoint nearBottom = table->mapToScene({row1->width() - 30, table->height() - 4}).toPoint();
        press(blankOnRow1);
        move(blankOnRow1 + QPoint(0, 30));
        move(nearBottom);
        QTRY_VERIFY(table->property("contentY").toDouble() > startY);
        QTRY_VERIFY(view_->rootObject()->property("picked").toList().value(1).toInt() >= 5);
        release(nearBottom);
    }

    void rubberBandTellsWhatItTouches_data()
    {
        QTest::addColumn<QString>("flow");
        QTest::addColumn<QString>("touched");
        QTest::newRow("rows") << u"FlowLeftToRight"_s << u"0,1,4,5"_s;
        QTest::newRow("columns") << u"FlowTopToBottom"_s << u"0,1,3,4"_s;
    }
    // Four columns of three; the band goes over the two in each direction that
    // are first.
    void rubberBandTellsWhatItTouches()
    {
        QFETCH(QString, flow);
        QFETCH(QString, touched);
        load(u"property string touched\n" "ItemGrid { objectName: 'grid'; width: 420; height: 310; fillsWidth: false;"
             " preferredCellWidth: 100; cellHeight: 100; contentInsetX: 10; contentInsetY: 10; flow: GridView.%1;"
             " model: Array.from({length: 12}, (_, i) => ({name: 'f' + i, chosen: false})); selectedRole: 'chosen';"
             " onBandSelectionRequested: ranges => page.touched = Array.from(ranges).join() }"_s.arg(flow).toUtf8());
        auto* grid = item("grid");
        QCOMPARE(grid->property("columns").toInt(), 4);
        const QPoint corner = named(grid, u"GridItem/f0"_s)->mapToScene({0, 0}).toPoint();
        press(corner - QPoint(4, 4));
        move(corner + QPoint(150, 150));
        QCOMPARE(view_->rootObject()->property("touched").toString(), touched);
        move(corner + QPoint(205, 205)); // Not yet at what is in the next cell.
        QCOMPARE(view_->rootObject()->property("touched").toString(), touched);
        release(corner + QPoint(205, 205));
    }

    void escapeEndsARubberBandUntilTheNextPress_data()
    {
        QTest::addColumn<QString>("view");
        QTest::newRow("table") << u"Table { columns: [TableColumn { title: 'Name'; role: 'name'; width: 100 }]"_s;
        QTest::newRow("grid") << u"ItemGrid { preferredCellWidth: 100; cellHeight: 80"_s;
    }
    void escapeEndsARubberBandUntilTheNextPress()
    {
        QFETCH(QString, view);
        load((u"property string log\n"_s + view + u"\nobjectName: 'view'; width: 400; height: 300;"
             " model: Array.from({length: 4}, (_, i) => ({name: 'f' + i, chosen: false})); selectedRole: 'chosen';"
             " onSelectionRequested: index => page.log += 'choose ' + index + ';';"
             " onBandSelectionRequested: ranges => page.log += ranges.length + ';';"
             " onBandSelectionCanceled: page.log += 'cancel;' }"_s).toUtf8());
        const QPoint blank = item("view")->mapToScene({390, 290}).toPoint();
        for (int i = 0; i < 2; ++i) { // The next one works again.
            press(blank);
            move(blank - QPoint(350, 200));
            QCOMPARE(takeLog(), u"2;"_s);
            key(Qt::Key_Escape);
            QCOMPARE(takeLog(), u"cancel;"_s);
            move(blank - QPoint(300, 220));
            release(blank - QPoint(300, 220));
            QCOMPARE(takeLog(), QString());
        }
    }

    void rubberBandCurrentFollowsDraggedEndAndOwnsScroll_data()
    {
        QTest::addColumn<QString>("view");
        QTest::newRow("table") << u"Table { rowHeight: 24; columns: [TableColumn { title: 'Name'; role: 'name'; width: 100 }, TableColumn { title: 'Size'; role: 'size'; width: 100 }]"_s;
        QTest::newRow("grid") << u"ItemGrid { preferredCellWidth: 100; cellHeight: 50; delegate: ItemGridCell { function hitsContent(x: real, y: real): bool { return x >= 30 && x <= 70 && y >= 15 && y <= 35 } }"_s;
    }
    void rubberBandCurrentFollowsDraggedEndAndOwnsScroll()
    {
        QFETCH(QString, view);
        load((u"property int lead: -1\nproperty var ranges: []\n"_s + view + u"\nobjectName: 'view'; width: 340; height: 160;"
             " model: Array.from({length: 40}, (_, i) => ({name: 'n' + i, size: i, chosen: false})); selectedRole: 'chosen';"
             " onBandSelectionRequested: (ranges, modifiers, start, current) => { page.ranges = Array.from(ranges); page.lead = current; currentIndex = current; showRow(current) } }"_s).toUtf8());
        auto* target = item("view");
        QVERIFY(QMetaObject::invokeMethod(target, "showRow", Q_ARG(int, 30)));
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        const double startY = target->property("contentY").toDouble();
        QVERIFY(startY > 200);

        const int topY = target->property("headerHeight").toInt() + 4;
        const QPoint blank = target->mapToScene({336, 152}).toPoint();
        const QPoint topEdge = target->mapToScene({50, double(topY)}).toPoint();
        press(blank);
        move(blank - QPoint(40, 30));
        move(topEdge);
        QTRY_VERIFY(target->property("contentY").toDouble() < startY - 40);
        const QVariantList ranges = view_->rootObject()->property("ranges").toList();
        QVERIFY(ranges.size() >= 2);
        QCOMPARE(view_->rootObject()->property("lead").toInt(), ranges.first().toInt());

        // Changing currentIndex or calling showRow for an off-screen item during banding must not jump scroll.
        const double yDuringBand = target->property("contentY").toDouble();
        target->setProperty("currentIndex", 39);
        QVERIFY(QMetaObject::invokeMethod(target, "showRow", Q_ARG(int, 39)));
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QVERIFY(target->property("contentY").toDouble() <= yDuringBand);

        release(topEdge);
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QVERIFY(target->property("contentY").toDouble() <= yDuringBand);
    }

    void singleSelectCtrlArrowsMoveSelection_data()
    {
        QTest::addColumn<QString>("view");
        QTest::addColumn<int>("stepDown");
        QTest::addColumn<int>("lastIndex");
        QTest::newRow("table") << u"Table { columns: [TableColumn { title: 'Name'; role: 'name'; width: 120 }]\nmodel: Array.from({length: 5}, (_, i) => ({name: 'n' + i}))"_s << 1 << 4;
        QTest::newRow("grid") << u"ItemGrid { preferredCellWidth: 100; cellHeight: 80; model: Array.from({length: 9}, (_, i) => ({name: 'n' + i}))"_s << 3 << 8;
    }
    void singleSelectCtrlArrowsMoveSelection()
    {
        QFETCH(QString, view);
        QFETCH(int, stepDown);
        QFETCH(int, lastIndex);
        load((u"property string log\n"_s + view + u"\nobjectName: 'view'; width: 340; height: 260;"
             " onSelectionRequested: (index, modifiers) => page.log += index + ';' }"_s).toUtf8());
        auto* target = item("view");
        target->forceActiveFocus();

        key(Qt::Key_Down);
        QCOMPARE(target->property("currentIndex").toInt(), 0);
        QCOMPARE(takeLog(), u"0;"_s);

        // In single-select mode, Ctrl+navigation moves selection and emits selectionRequested.
        key(Qt::Key_Down, Qt::ControlModifier);
        QCOMPARE(target->property("currentIndex").toInt(), stepDown);
        QCOMPARE(takeLog(), QString::number(stepDown) + u';');

        key(Qt::Key_Up, Qt::ControlModifier);
        QCOMPARE(target->property("currentIndex").toInt(), 0);
        QCOMPARE(takeLog(), u"0;"_s);

        key(Qt::Key_End, Qt::ControlModifier);
        QCOMPARE(target->property("currentIndex").toInt(), lastIndex);
        QCOMPARE(takeLog(), QString::number(lastIndex) + u';');

        key(Qt::Key_Home, Qt::ControlModifier);
        QCOMPARE(target->property("currentIndex").toInt(), 0);
        QCOMPARE(takeLog(), u"0;"_s);

        // Ctrl+Space only toggles selection in multi-select mode.
        key(Qt::Key_Space, Qt::ControlModifier);
        QCOMPARE(takeLog(), QString());
    }

    void tableRowAccessibleNameUsesFormattedColumnsAndTitles()
    {
        load(R"(
            Table {
                objectName: "table"
                width: 440; height: 200
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 120 },
                    TableColumn { title: "Size"; role: "size"; width: 80; format: entry => entry.size + " KB" },
                    TableColumn {
                        title: "Action"; role: "action"; width: 100
                        format: entry => entry.action === "copy" ? "Copy right" : ""
                        cell: TableCell { label.elide: Text.ElideMiddle }
                    },
                    TableColumn { title: "Hidden"; role: "hidden"; shown: false },
                    TableColumn { title: "Note"; role: "note"; width: 80 }
                ]
                model: [{name: "archive.zip", size: 42, action: "copy", hidden: "secret", note: ""}]
            }
        )");
        auto* table = item("table");
        QQuickItem* row = named(table, u"TableRow/archive.zip"_s);
        QVERIFY(row);
        auto* accessible = QAccessible::queryAccessibleInterface(row);
        QVERIFY(accessible);
        QCOMPARE(accessible->text(QAccessible::Name), u"Name: archive.zip, Size: 42 KB, Action: Copy right"_s);
    }

    void tableHeaderMenuTogglesColumnsAndAutoFits()
    {
        load(R"(
            property int edits: 0
            Table {
                id: table
                objectName: "table"
                width: 460; height: 200
                customizable: true
                reorderable: true
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 160; hidable: false; movable: false },
                    TableColumn { title: "Size"; role: "size"; width: 60; minimumWidth: 48 },
                    TableColumn { title: "Kind"; role: "kind"; width: 60; minimumWidth: 48 }
                ]
                model: [{name: "short", size: "1234567890 bytes", kind: "Long document description"}]
                onColumnsEdited: ++page.edits
            }
        )");
        auto* table = item("table");
        auto* headerMenu = table->findChild<QObject*>(u"TableHeaderMenu"_s);
        QVERIFY(headerMenu);
        QQuickItem* sizeHeading = named(table, u"TableHeading/size"_s);
        QVERIFY(sizeHeading);
        const double sizeBefore = sizeHeading->width();

        // Right-click the header: Name cannot be unchecked, Size can be unchecked and hidden.
        QTest::mouseClick(view_.get(), Qt::RightButton, {}, centerOf(sizeHeading));
        QTRY_VERIFY(headerMenu->property("opened").toBool());
        auto* menuContent = headerMenu->property("contentItem").value<QQuickItem*>();
        QVERIFY(menuContent);
        QQuickItem* nameItem = named(menuContent, u"TableColumnItem/name"_s);
        QQuickItem* sizeItem = named(menuContent, u"TableColumnItem/size"_s);
        QVERIFY(nameItem && sizeItem);
        QVERIFY(!nameItem->isEnabled());
        QVERIFY(sizeItem->isEnabled());

        QTRY_VERIFY(sizeItem->window());
        QVERIFY(QQuickTest::qWaitForPolish(sizeItem->window()));
        QTest::mouseClick(sizeItem->window(), Qt::LeftButton, {}, sizeItem->mapToScene(sizeItem->boundingRect().center()).toPoint());
        QTRY_VERIFY(!named(table, u"TableHeading/size"_s));
        QVERIFY(view_->rootObject()->property("edits").toInt() >= 1);

        // Open menu again, bring Size back, then trigger Auto-fit all columns.
        QQuickItem* kindHeading = named(table, u"TableHeading/kind"_s);
        QVERIFY(kindHeading);
        QTest::mouseClick(view_.get(), Qt::RightButton, {}, centerOf(kindHeading));
        QTRY_VERIFY(headerMenu->property("opened").toBool());
        sizeItem = named(menuContent, u"TableColumnItem/size"_s);
        QTRY_VERIFY(sizeItem && sizeItem->window());
        QVERIFY(QQuickTest::qWaitForPolish(sizeItem->window()));
        QTest::mouseClick(sizeItem->window(), Qt::LeftButton, {}, sizeItem->mapToScene(sizeItem->boundingRect().center()).toPoint());
        QTRY_VERIFY(named(table, u"TableHeading/size"_s));

        QTest::mouseClick(view_.get(), Qt::RightButton, {}, centerOf(named(table, u"TableHeading/size"_s)));
        QTRY_VERIFY(headerMenu->property("opened").toBool());
        QQuickItem* autoFit = named(menuContent, u"TableAutoFitAll"_s);
        QTRY_VERIFY(autoFit && autoFit->window());
        QVERIFY(QQuickTest::qWaitForPolish(autoFit->window()));
        QTest::mouseClick(autoFit->window(), Qt::LeftButton, {}, autoFit->mapToScene(autoFit->boundingRect().center()).toPoint());
        QTRY_VERIFY(named(table, u"TableHeading/size"_s)->width() > sizeBefore);
    }

    void tableHeaderDragReordersAndDoubleClickFits()
    {
        load(R"(
            property var order: []
            Table {
                id: table
                objectName: "table"
                width: 460; height: 200
                reorderable: true
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 160; hidable: false; movable: false },
                    TableColumn { title: "Size"; role: "size"; width: 80; minimumWidth: 48 },
                    TableColumn { title: "Modified"; role: "modified"; width: 100; minimumWidth: 48 }
                ]
                model: [{name: "a.txt", size: "123456789012345 bytes", modified: "2026-01-01"}]
                onColumnsEdited: page.order = table.columnState().map(c => c.role)
            }
        )");
        auto* table = item("table");
        QQuickItem* nameHeading = named(table, u"TableHeading/name"_s);
        QQuickItem* sizeHeading = named(table, u"TableHeading/size"_s);
        QQuickItem* modifiedHeading = named(table, u"TableHeading/modified"_s);
        QVERIFY(nameHeading && sizeHeading && modifiedHeading);

        // Dragging Modified to the far left stops after Name (Name stays first).
        const QPoint from = centerOf(modifiedHeading);
        const QPoint farLeft = centerOf(nameHeading);
        press(from);
        move((from + farLeft) / 2);
        move(farLeft);
        release(farLeft);
        QTRY_COMPARE(view_->rootObject()->property("order").toStringList(), QStringList({u"name"_s, u"modified"_s, u"size"_s}));
        QVERIFY(named(table, u"TableHeading/name"_s)->x() < named(table, u"TableHeading/modified"_s)->x());
        QVERIFY(named(table, u"TableHeading/modified"_s)->x() < named(table, u"TableHeading/size"_s)->x());

        // Double-clicking the divider after Size widens Size to fit its visible content.
        const double sizeBefore = named(table, u"TableHeading/size"_s)->width();
        // Put Size back before Modified so Size has a divider on its right, then double-click it.
        const QPoint sizeFrom = centerOf(named(table, u"TableHeading/size"_s));
        const QPoint modCenter = centerOf(named(table, u"TableHeading/modified"_s));
        press(sizeFrom);
        move((sizeFrom + modCenter) / 2);
        move(modCenter);
        release(modCenter);
        QTRY_COMPARE(view_->rootObject()->property("order").toStringList(), QStringList({u"name"_s, u"size"_s, u"modified"_s}));

        QQuickItem* divider = named(table, u"TableLine/modified"_s);
        QVERIFY(divider && QQuickTest::qWaitForPolish(view_.get()));
        QTest::mouseDClick(view_.get(), Qt::LeftButton, {}, centerOf(divider));
        QTRY_VERIFY(named(table, u"TableHeading/size"_s)->width() > sizeBefore);
    }

    // Prevents horizontal scrolling, header sync, horizontal scrollbar, trackpad
    // swipe, horizontal wheel, or Shift+wheel (including boundary behavior) from breaking.
    void tableScrollsHorizontallyWithHeaderWheelTrackpadAndShiftWheel()
    {
        load(R"(
            Table {
                id: table
                objectName: "table"
                width: 320; height: 180
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 200 },
                    TableColumn { title: "Size"; role: "size"; width: 120 },
                    TableColumn { title: "Kind"; role: "kind"; width: 120 },
                    TableColumn { title: "Date"; role: "date"; width: 120 }
                ]
                model: Array.from({length: 40}, (_, i) => ({name: "file_" + i, size: i + " KB", kind: "Text", date: "2026-01-01"}))
            }
        )");
        auto* table = item("table");
        auto* rows = named(table, u"TableRows"_s);
        QQuickItem* nameHeading = named(table, u"TableHeading/name"_s);
        QVERIFY(rows && nameHeading);
        QVERIFY(table->property("contentWidth").toDouble() > table->width());

        const double initialHeadingSceneX = nameHeading->mapToScene({0, 0}).x();
        const QPointF mid = rows->mapToScene({rows->width() / 2, rows->height() / 2});

        // Horizontal wheel scrolls right and moves the header by the exact same offset.
        QWheelEvent hWheel(mid, view_->mapToGlobal(mid.toPoint()), QPoint(), QPoint(-120, 0), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_.get(), &hWheel);
        QTRY_VERIFY(table->property("contentX").toDouble() > 0);
        const double afterHWheel = table->property("contentX").toDouble();
        QVERIFY(qAbs((initialHeadingSceneX - nameHeading->mapToScene({0, 0}).x()) - afterHWheel) < 1.0);

        // Shift + vertical wheel scrolls further right without scrolling vertically.
        const double yBefore = table->property("contentY").toDouble();
        QWheelEvent shiftWheel(mid, view_->mapToGlobal(mid.toPoint()), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::ShiftModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_.get(), &shiftWheel);
        QTRY_VERIFY(table->property("contentX").toDouble() > afterHWheel);
        QCOMPARE(table->property("contentY").toDouble(), yBefore);

        // Trackpad horizontal pixelDelta scrolls right 1:1.
        const double beforeTrackpad = table->property("contentX").toDouble();
        QWheelEvent trackpad(mid, view_->mapToGlobal(mid.toPoint()), QPoint(-24, 0), QPoint(), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_.get(), &trackpad);
        QTRY_VERIFY(table->property("contentX").toDouble() > beforeTrackpad);

        // At the left horizontal edge, Shift + vertical wheel must NOT fall back to vertical scrolling.
        rows->setProperty("contentX", 0);
        rows->setProperty("contentY", 120);
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QWheelEvent shiftAtEdge(mid, view_->mapToGlobal(mid.toPoint()), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::ShiftModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_.get(), &shiftAtEdge);
        QCoreApplication::processEvents();
        QCOMPARE(table->property("contentX").toDouble(), 0.0);
        QCOMPARE(table->property("contentY").toDouble(), 120.0);
    }

    // Prevents narrowing from squishing columns or allowing the first column to be hidden or moved.
    void tableNarrowingPreservesColumnWidthsAndFirstColumnStaysLocked()
    {
        load(R"(
            property var order: []
            Table {
                id: table
                objectName: "table"
                width: 520; height: 180
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 160 },
                    TableColumn { title: "Size"; role: "size"; width: 100 },
                    TableColumn { title: "Kind"; role: "kind"; width: 100 }
                ]
                model: [{name: "a.txt", size: "1 KB", kind: "Text"}]
                onColumnsEdited: page.order = table.columnState().map(c => c.role)
            }
        )");
        auto* table = item("table");
        QQuickItem* nameHeading = named(table, u"TableHeading/name"_s);
        QQuickItem* sizeHeading = named(table, u"TableHeading/size"_s);
        QQuickItem* kindHeading = named(table, u"TableHeading/kind"_s);
        QVERIFY(nameHeading && sizeHeading && kindHeading);
        QCOMPARE(nameHeading->width(), 300.0); // 500 available - 200 others.
        QCOMPARE(sizeHeading->width(), 100.0);
        QCOMPARE(kindHeading->width(), 100.0);

        // Narrowing below total user widths keeps every column at its user width and activates scroll.
        table->setWidth(260);
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QCOMPARE(nameHeading->width(), 160.0);
        QCOMPARE(sizeHeading->width(), 100.0);
        QCOMPARE(kindHeading->width(), 100.0);
        QVERIFY(table->property("contentWidth").toDouble() > 260.0);

        // Even without hidable: false / movable: false, column 0 cannot be hidden or dragged away.
        table->setWidth(520);
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        auto* headerMenu = table->findChild<QObject*>(u"TableHeaderMenu"_s);
        QTest::mouseClick(view_.get(), Qt::RightButton, {}, centerOf(nameHeading));
        QTRY_VERIFY(headerMenu->property("opened").toBool());
        auto* menuContent = headerMenu->property("contentItem").value<QQuickItem*>();
        QQuickItem* nameItem = named(menuContent, u"TableColumnItem/name"_s);
        QVERIFY(nameItem && !nameItem->isEnabled());
        key(Qt::Key_Escape);
        QTRY_VERIFY(!headerMenu->property("opened").toBool());

        const QPoint fromName = centerOf(nameHeading);
        const QPoint toKind = centerOf(kindHeading);
        press(fromName);
        move((fromName + toKind) / 2);
        move(toKind);
        release(toKind);
        QVERIFY(view_->rootObject()->property("order").toStringList().isEmpty());
    }

    // Prevents "Auto-fit this column", trailing divider auto-fit, or Esc cancel during header drag from breaking.
    void tableHeaderMenuAutoFitsSingleColumnAndEscapeCancelsReorder()
    {
        load(R"(
            property var order: []
            property int sorts: 0
            Table {
                id: table
                objectName: "table"
                width: 460; height: 180
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 160 },
                    TableColumn { title: "Size"; role: "size"; width: 60; minimumWidth: 48 },
                    TableColumn { title: "Kind"; role: "kind"; width: 60; minimumWidth: 48 }
                ]
                model: [{name: "a.txt", size: "123456789012 bytes", kind: "Very long document kind description"}]
                onColumnsEdited: page.order = table.columnState().map(c => c.role)
                onSortRequested: ++page.sorts
            }
        )");
        auto* table = item("table");
        auto* headerMenu = table->findChild<QObject*>(u"TableHeaderMenu"_s);
        QVERIFY(headerMenu);
        QQuickItem* sizeHeading = named(table, u"TableHeading/size"_s);
        QQuickItem* kindHeading = named(table, u"TableHeading/kind"_s);
        QVERIFY(sizeHeading && kindHeading);
        const double sizeBefore = sizeHeading->width();
        const double kindBefore = kindHeading->width();

        // Right-click Size -> "Auto-fit this column" widens Size without touching Kind.
        QTest::mouseClick(view_.get(), Qt::RightButton, {}, centerOf(sizeHeading));
        QTRY_VERIFY(headerMenu->property("opened").toBool());
        auto* menuContent = headerMenu->property("contentItem").value<QQuickItem*>();
        QQuickItem* fitThis = named(menuContent, u"TableAutoFitColumn"_s);
        QTRY_VERIFY(fitThis && fitThis->window());
        QVERIFY(QQuickTest::qWaitForPolish(fitThis->window()));
        QTest::mouseClick(fitThis->window(), Qt::LeftButton, {}, fitThis->mapToScene(fitThis->boundingRect().center()).toPoint());
        QTRY_VERIFY(named(table, u"TableHeading/size"_s)->width() > sizeBefore);
        QCOMPARE(named(table, u"TableHeading/kind"_s)->width(), kindBefore);

        // Double-clicking the trailing divider on the last column widens Kind.
        QQuickItem* endDivider = named(table, u"TableLineEnd/kind"_s);
        QVERIFY(endDivider && QQuickTest::qWaitForPolish(view_.get()));
        QTest::mouseDClick(view_.get(), Qt::LeftButton, {}, centerOf(endDivider));
        QTRY_VERIFY(named(table, u"TableHeading/kind"_s)->width() > kindBefore);

        // Pressing Esc mid-drag cancels reorder and must not trigger sort on mouse release.
        view_->rootObject()->setProperty("order", QVariantList{});
        QQuickItem* kindNow = named(table, u"TableHeading/kind"_s);
        QQuickItem* sizeNow = named(table, u"TableHeading/size"_s);
        const QPoint from = centerOf(kindNow);
        const QPoint overSize = centerOf(sizeNow);
        press(from);
        move((from + overSize) / 2);
        move(overSize);
        key(Qt::Key_Escape);
        move(overSize + QPoint(4, 0));
        release(overSize + QPoint(4, 0));
        QVERIFY(view_->rootObject()->property("order").toStringList().isEmpty());
        QVERIFY(named(table, u"TableHeading/size"_s)->x() < named(table, u"TableHeading/kind"_s)->x());
        QCOMPARE(view_->rootObject()->property("sorts").toInt(), 0);
    }

    // Prevents vertical keyboard navigation from resetting the horizontal scroll position.
    void tableKeyboardNavigationPreservesHorizontalScroll()
    {
        load(R"(
            Table {
                id: table
                objectName: "table"
                width: 300; height: 140
                rowHeight: 24
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 200 },
                    TableColumn { title: "Size"; role: "size"; width: 200 },
                    TableColumn { title: "Kind"; role: "kind"; width: 200 }
                ]
                model: Array.from({length: 40}, (_, i) => ({name: "row" + i, size: i, kind: "file"}))
            }
        )");
        auto* table = item("table");
        auto* rows = named(table, u"TableRows"_s);
        QVERIFY(rows);
        table->forceActiveFocus();
        rows->setProperty("contentX", 180);
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QCOMPARE(table->property("contentX").toDouble(), 180.0);

        key(Qt::Key_Down);
        key(Qt::Key_End);
        QTRY_VERIFY(table->property("contentY").toDouble() > 200);
        QCOMPARE(table->property("contentX").toDouble(), 180.0);

        key(Qt::Key_PageUp);
        key(Qt::Key_Home);
        QTRY_VERIFY(table->property("contentY").toDouble() <= 0);
        QCOMPARE(table->property("contentX").toDouble(), 180.0);
    }

    // Prevents rubber-band selection from failing to auto-scroll horizontally at left/right edges.
    void tableRubberBandAutoScrollsHorizontally()
    {
        load(R"(
            property var picked: []
            Table {
                id: table
                objectName: "table"
                width: 320; height: 160
                rowHeight: 24
                selectedRole: "chosen"
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 160 },
                    TableColumn { title: "Col1"; role: "c1"; width: 200 },
                    TableColumn { title: "Col2"; role: "c2"; width: 200 }
                ]
                model: Array.from({length: 12}, (_, i) => ({name: "f" + i, c1: "x", c2: "y", chosen: false}))
                onBandSelectionRequested: ranges => page.picked = Array.from(ranges)
            }
        )");
        auto* table = item("table");
        QQuickItem* row1 = named(table, u"TableRow/f1"_s);
        QVERIFY(row1);
        const double rowMidY = row1->mapToItem(table, {0, row1->height() / 2}).y();
        const QPoint blank = table->mapToScene({table->width() - 40, rowMidY}).toPoint();
        const QPoint rightEdge = table->mapToScene({table->width() - 4, rowMidY + 24}).toPoint();
        press(blank);
        move(blank + QPoint(12, 12));
        move(rightEdge);
        QTRY_VERIFY(table->property("contentX").toDouble() > 30);
        QTRY_VERIFY(!view_->rootObject()->property("picked").toList().isEmpty());

        const double rightScrolled = table->property("contentX").toDouble();
        const QPoint leftEdge = table->mapToScene({4, rowMidY + 24}).toPoint();
        move(leftEdge);
        QTRY_VERIFY(table->property("contentX").toDouble() < rightScrolled - 10);
        release(leftEdge);
    }

    // Prevents instantiating off-screen rows or off-screen column cells in large wide tables.
    void tableVirtualizesInvisibleRowsAndColumns()
    {
        QByteArray cols;
        for (int i = 0; i < 30; ++i) {
            if (i > 0) cols += ",\n";
            cols += "TableColumn { title: \"C" + QByteArray::number(i) + "\"; role: \"c" + QByteArray::number(i) + "\"; width: 100; format: e => \"v\" + e }";
        }
        load("Table {\n"
             "    id: table\n"
             "    objectName: \"table\"\n"
             "    width: 320; height: 180\n"
             "    rowHeight: 24\n"
             "    columns: [" + cols + "]\n"
             "    model: 50000\n"
             "}\n");
        auto* table = item("table");
        auto* rows = named(table, u"TableRows"_s);
        QVERIFY(rows);

        // Only visible rows exist, never 50,000.
        int rowItems = 0;
        for (QQuickItem* child : rows->property("contentItem").value<QQuickItem*>()->childItems()) {
            if (child->objectName().startsWith(u"TableRow/"_s)) ++rowItems;
        }
        QVERIFY(rowItems > 0 && rowItems < 30);

        // Only columns intersecting the horizontal viewport instantiate cells.
        QVERIFY(named(table, u"TableCell/c0"_s));
        QVERIFY(named(table, u"TableCell/c2"_s));
        QVERIFY(!named(table, u"TableCell/c15"_s));
        QVERIFY(!named(table, u"TableCell/c29"_s));

        // Scrolling right materializes column 15 and drops column 0.
        rows->setProperty("contentX", 1500);
        QTRY_VERIFY(named(table, u"TableCell/c15"_s));
        QTRY_VERIFY(!named(table, u"TableCell/c0"_s));
    }

    // Prevents prototype-chain role names, non-object entries, or oversized/negative
    // widths passed to restoreColumns() from throwing or corrupting column widths.
    void tableRestoreColumnsIgnoresPrototypeKeysAndOversizedWidths()
    {
        load(R"(
            Table {
                id: table
                objectName: "table"
                width: 460; height: 180
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 160; minimumWidth: 60 },
                    TableColumn { title: "Size"; role: "size"; width: 80; minimumWidth: 48 },
                    TableColumn { title: "Kind"; role: "kind"; width: 100; minimumWidth: 48 }
                ]
                model: [{name: "a.txt", size: "1 KB", kind: "Text"}]
            }
        )");
        auto* table = item("table");
        const QVariantList bad{
            QVariant(),
            QVariant(42),
            QVariantMap{{u"role"_s, u"constructor"_s}, {u"shown"_s, false}, {u"width"_s, 120}},
            QVariantMap{{u"role"_s, u"toString"_s}, {u"width"_s, 200}},
            QVariantMap{{u"role"_s, u"size"_s}, {u"width"_s, 1e9}},
            QVariantMap{{u"role"_s, u"kind"_s}, {u"width"_s, -5}},
        };
        QVERIFY(QMetaObject::invokeMethod(table, "restoreColumns", Q_ARG(QVariant, QVariant(bad))));
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QCOMPARE(named(table, u"TableHeading/size"_s)->width(), 80.0);
        QCOMPARE(named(table, u"TableHeading/kind"_s)->width(), 100.0);
        QVERIFY(named(table, u"TableHeading/name"_s)->x() < named(table, u"TableHeading/size"_s)->x());
    }

    // Prevents cancelling a column divider resize via Escape or window deactivation
    // from leaving either the dragged column or column 0 altered or emitting columnsEdited.
    void tableDividerDragCancelRestoresColumnAndFirstColumnWidth()
    {
        load(R"(
            property int edits: 0
            Table {
                id: table
                objectName: "table"
                width: 460; height: 180
                columns: [
                    TableColumn { title: "Name"; role: "name"; width: 160; minimumWidth: 60 },
                    TableColumn { title: "Size"; role: "size"; width: 100; minimumWidth: 48 },
                    TableColumn { title: "Kind"; role: "kind"; width: 100; minimumWidth: 48 }
                ]
                model: [{name: "a.txt", size: "1 KB", kind: "Text"}]
                onColumnsEdited: ++page.edits
            }
        )");
        auto* table = item("table");
        QQuickItem* nameHeading = named(table, u"TableHeading/name"_s);
        QQuickItem* sizeHeading = named(table, u"TableHeading/size"_s);
        QQuickItem* divider = named(table, u"TableLine/kind"_s);
        QVERIFY(nameHeading && sizeHeading && divider);
        const double initialName = nameHeading->width();
        const double initialSize = sizeHeading->width();
        QVERIFY(initialName > 160.0); // Stretched to fill extra space.

        // Dragging Size's divider right widens Size and locks col 0's width; Escape restores both.
        const QPoint from = centerOf(divider);
        const QPoint wider = from + QPoint(70, 0);
        press(from);
        move(wider);
        QTRY_VERIFY(sizeHeading->width() > initialSize + 40.0);
        key(Qt::Key_Escape);
        move(wider + QPoint(10, 0));
        release(wider + QPoint(10, 0));
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QCOMPARE(sizeHeading->width(), initialSize);
        QCOMPARE(nameHeading->width(), initialName);
        QCOMPARE(view_->rootObject()->property("edits").toInt(), 0);

        // Window deactivation mid-drag also cancels and restores both widths without emitting columnsEdited.
        const QPoint fromAgain = centerOf(named(table, u"TableLine/kind"_s));
        press(fromAgain);
        move(fromAgain + QPoint(60, 0));
        QTRY_VERIFY(sizeHeading->width() > initialSize + 30.0);
        QEvent deactivate(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(view_.get(), &deactivate);
        release(fromAgain + QPoint(60, 0));
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QCOMPARE(sizeHeading->width(), initialSize);
        QCOMPARE(nameHeading->width(), initialName);
        QCOMPARE(view_->rootObject()->property("edits").toInt(), 0);
    }

    // Prevents vertical pixelDelta wheel events with NoScrollPhase and zero angleDelta
    // from being ignored by Flickable/WheelScroll, and checks edge pass-through.
    void tableScrollsVerticallyWithPhaselessPixelDelta()
    {
        load(R"(
            Table {
                id: table
                objectName: "table"
                width: 320; height: 160
                rowHeight: 24
                columns: [TableColumn { title: "Name"; role: "name"; width: 200 }]
                model: Array.from({length: 40}, (_, i) => ({name: "row" + i}))
            }
        )");
        auto* table = item("table");
        auto* rows = named(table, u"TableRows"_s);
        QVERIFY(rows);
        const QPointF mid = rows->mapToScene({rows->width() / 2, rows->height() / 2});
        const double before = table->property("contentY").toDouble();

        QWheelEvent down(mid, view_->mapToGlobal(mid.toPoint()), QPoint(0, -24), QPoint(0, 0),
                         Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_.get(), &down);
        QVERIFY(down.isAccepted());
        QCOMPARE(table->property("contentY").toDouble() - before, 24.0);

        // At the bottom edge, scrolling further down leaves the event unaccepted.
        const double maxY = rows->property("originY").toDouble() + rows->property("contentHeight").toDouble()
            + rows->property("bottomMargin").toDouble() - rows->height();
        rows->setProperty("contentY", maxY);
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QWheelEvent pastEnd(mid, view_->mapToGlobal(mid.toPoint()), QPoint(0, -24), QPoint(0, 0),
                            Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view_.get(), &pastEnd);
        QVERIFY(!pastEnd.isAccepted());
    }

    // Prevents opening the row context menu when selectionRequested refuses to
    // switch selection to the right-clicked row.
    void tableRightClickSkipsMenuWhenSelectionRefused()
    {
        load(R"(
            property var rows: [{name: "a", chosen: true}, {name: "b", chosen: false}]
            Menu {
                id: rowMenu
                objectName: "RowMenu"
                MenuItem { text: "Action" }
            }
            Table {
                id: table
                objectName: "table"
                width: 320; height: 160
                rowHeight: 24
                selectedRole: "chosen"
                menu: rowMenu
                columns: [TableColumn { title: "Name"; role: "name"; width: 200 }]
                model: page.rows
                onSelectionRequested: index => { /* Refuse switching away from row 0. */ }
            }
        )");
        auto* table = item("table");
        auto* menu = view_->rootObject()->findChild<QObject*>(u"RowMenu"_s);
        QVERIFY(menu);
        QQuickItem* row0 = named(table, u"TableRow/a"_s);
        QQuickItem* row1 = named(table, u"TableRow/b"_s);
        QVERIFY(row0 && row1);

        QTest::mouseClick(view_.get(), Qt::RightButton, {}, centerOf(row1));
        QCoreApplication::processEvents();
        QVERIFY(!menu->property("opened").toBool());

        QTest::mouseClick(view_.get(), Qt::RightButton, {}, centerOf(row0));
        QTRY_VERIFY(menu->property("opened").toBool());
    }

    // Prevents a rubber-band drag from staying active across a model reset.
    void tableRubberBandCancelsOnModelReset()
    {
        class ResettableModel final : public QAbstractListModel {
        public:
            int count_ = 6;
            int rowCount(const QModelIndex& = {}) const override { return count_; }
            QVariant data(const QModelIndex& index, int role) const override
            {
                if (!index.isValid()) return {};
                if (role == Qt::UserRole) return u"n%1"_s.arg(index.row());
                if (role == Qt::UserRole + 1) return false;
                return {};
            }
            QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole, "name"}, {Qt::UserRole + 1, "chosen"}}; }
            void resetTo(int n)
            {
                beginResetModel();
                count_ = n;
                endResetModel();
            }
        };
        ResettableModel model;
        load(R"(
            property string log
            Table {
                id: table
                objectName: "table"
                width: 320; height: 220
                rowHeight: 24
                selectedRole: "chosen"
                columns: [TableColumn { title: "Name"; role: "name"; width: 100 }]
                onBandSelectionRequested: ranges => page.log += "band:" + ranges.length + ";"
                onBandSelectionCanceled: page.log += "cancel;"
            }
        )");
        auto* table = item("table");
        table->setProperty("model", QVariant::fromValue(static_cast<QAbstractItemModel*>(&model)));
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
        QCOMPARE(table->property("count").toInt(), 6);
        const QPoint blank = table->mapToScene({300, 180}).toPoint();
        press(blank);
        move(blank - QPoint(240, 120));
        QVERIFY(takeLog().contains(u"band:"_s));

        // Resetting the model cancels the band; further moves/release emit nothing.
        model.resetTo(2);
        QCOMPARE(table->property("count").toInt(), 2);
        QTRY_COMPARE(view_->rootObject()->property("log").toString(), u"cancel;"_s);
        takeLog();
        move(blank - QPoint(200, 100));
        release(blank - QPoint(200, 100));
        QCOMPARE(takeLog(), QString());
    }

private:
    void load(const QByteArray& content)
    {
        QQmlComponent component(engine_.get());
        component.setData("import QtQuick\nimport QtQuick.Templates as T\nimport GlassUi\nItem { id: page\n" + content + "\n}", QUrl());
        auto* root = qobject_cast<QQuickItem*>(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        root->setSize(view_->size());
        view_->setContent(QUrl(), nullptr, root);
        QVERIFY(QQuickTest::qWaitForPolish(view_.get()));
    }

    QQuickItem* item(const char* name) const
    {
        return qobject_cast<QQuickItem*>(view_->rootObject()->findChild<QObject*>(QLatin1String(name)));
    }

    static QQuickItem* named(QQuickItem* root, const QString& name)
    {
        if (!root) return nullptr;
        if (root->objectName() == name) return root;
        for (QQuickItem* child : root->childItems())
            if (QQuickItem* found = named(child, name)) return found;
        return nullptr;
    }

    static QPoint centerOf(QQuickItem* item)
    {
        return item->mapToScene(item->boundingRect().center()).toPoint();
    }

    QString takeLog()
    {
        const QString text = view_->rootObject()->property("log").toString();
        view_->rootObject()->setProperty("log", QString());
        return text;
    }

    void press(const QPoint& point, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::mousePress(view_.get(), Qt::LeftButton, modifiers, point);
    }
    void move(const QPoint& point) { QTest::mouseMove(view_.get(), point); }
    void release(const QPoint& point, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::mouseRelease(view_.get(), Qt::LeftButton, modifiers, point);
    }
    void key(Qt::Key k, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
    {
        QTest::keyClick(view_.get(), k, modifiers);
    }

    std::unique_ptr<QQmlEngine> engine_;
    std::unique_ptr<QQuickView> view_;
};

QTEST_MAIN(ItemViewsTest)
#include "item_views_test.moc"
