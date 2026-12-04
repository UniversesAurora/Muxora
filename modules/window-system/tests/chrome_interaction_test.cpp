// SPDX-License-Identifier: MIT
// The toolbar strips of a window: overflow and the options tail, hidden
// buttons and content, the one elastic strip of a row, width requests and
// their reset, handle drags that resize, move and cancel, restoring a saved
// layout, the options popup's input, and each window kind's own layout.
#include "native_input.hpp"
#include "quick_menu_test_support.hpp"
#include "quick/button_item.hpp"
#include "quick/command_strip_host_item.hpp"
#include "quick/command_strip_item.hpp"
#include "quick/picture_item.hpp"
#include "chrome/strip_constraints.hpp"
#include "chrome/toolbar_description.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/theme.hpp>
#include <window_system/ui_scale.hpp>
#include <window_system/window_manager.hpp>

#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QGuiApplication>
#include <QStyleHints>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QQuickWindow>
#include <QTest>
#include <QTimer>

#include <limits>

using namespace window_system;
using namespace quick_menu_test;
using quick::ButtonItem;
using quick::CommandStripHostItem;
using quick::CommandStripItem;

namespace {

MenuItemDescription command(const QString& id)
{
    MenuItemDescription item;
    item.id = id; item.commandId = id; item.iconName = QStringLiteral("settings");
    item.action.title = id;
    return item;
}

// Content that takes the pointer itself, as a button does.
class PressableItem final : public QQuickItem {
public:
    PressableItem() { setAcceptedMouseButtons(Qt::LeftButton); }
protected:
    void mousePressEvent(QMouseEvent* event) override { event->accept(); }
    void mouseDoubleClickEvent(QMouseEvent* event) override { event->accept(); }
};

QJsonArray rowsJson(const QVector<QStringList>& rows)
{
    QJsonArray result;
    for (const auto& row : rows) result.append(QJsonArray::fromStringList(row));
    return result;
}

// A toolbar host as a window uses it: the strips its toolbar descriptions
// and contents give, synced with the layout it last committed. A commit
// syncs again, as the window does once the manager has the new layout, and
// the options menu's commands edit the host, as the toolbar commands do.
struct Host {
    QQuickWindow window;
    CommandStripHostItem* host = nullptr;
    QVector<CommandToolbarDescription> toolbars;
    QJsonObject layout;
    bool hideOptions = false;
    QStringList triggered;
    int maximizeRequests = 0;

    explicit Host(int width)
    {
        window.resize(width, 160);
        window.setColor(defaultTheme().headerBackground);
        host = new CommandStripHostItem(window.contentItem());
        host->setWidth(width);
        // Below every top row: no bottom rows in these tests.
        host->bottomArea()->setY(150);
        // A press on the toolbar area does not start a system move here.
        host->carriesTabs = [] { return true; };
        host->maximizeRequested = [this] { ++maximizeRequests; };
        host->committed = [this](const QJsonObject&, const QJsonObject& after) { layout = after; sync(); };
        host->triggered = [this](const QString& id, const QVariantMap& arguments) { run(id, arguments); };
    }
    void run(const QString& id, const QVariantMap& arguments)
    {
        const auto strip = arguments.value("strip").toString();
        if (id == "window.toolbar.resetSize") host->resetToolbarWidth(strip);
        else if (id == "window.toolbar.setSizing") host->setToolbarElastic(strip, arguments.value("sizing") == "elastic");
        else if (id == "window.toolbar.setItemVisible")
            host->setToolbarItemVisible(strip, arguments.value("item").toString(), arguments.value("visible").toBool());
        else if (id == "window.toolbar.setVisible") host->setToolbarVisible(strip, arguments.value("visible").toBool());
        else if (id == "window.toggleStripsLock") host->setToolbarsLocked(arguments.value("locked").toBool());
        else triggered.append(id);
    }
    CommandToolbarDescription& addActions(const QString& id, int count, int row = 0)
    {
        CommandToolbarDescription description{{id, id, {}, ToolbarArea::Top, row}, {}};
        for (int index = 0; index < count; ++index)
            description.actions.append(command(QStringLiteral("command.%1").arg(index)));
        toolbars.append(description);
        return toolbars.last();
    }
    // Content of a given width; it takes no pointer input unless asked to.
    QQuickItem* addContent(const QString& id, int width, StripSizing sizing = StripSizing::Content,
                           StripConstraints constraints = {}, bool options = true, bool interactive = false)
    {
        auto* content = interactive ? new PressableItem : new QQuickItem;
        content->setParent(host);
        content->setImplicitWidth(width); content->setImplicitHeight(20);
        host->setContent(id, id, content, constraints, sizing, {}, options);
        return content;
    }
    void sync() { host->sync(toolbars, layout, defaultTheme(), hideOptions); }
    // Restores a saved layout, as the window does when the manager restores one.
    void restore(const QJsonObject& saved) { layout = saved; sync(); }
    void arrange(const QVector<QStringList>& rows, bool locked = true)
    {
        restore({{"locked", locked}, {"rows", rowsJson(rows)}});
    }
    void resize(int width) { window.resize(width, window.height()); host->setWidth(width); }
    void show()
    {
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
    }
    CommandStripItem* strip(const QString& id) const
    {
        for (auto* area : {static_cast<QQuickItem*>(host), host->bottomArea()})
            for (auto* item : area->childItems())
                if (auto* strip = qobject_cast<CommandStripItem*>(item); strip && strip->property("stripId") == id) return strip;
        return nullptr;
    }
    QRect bounds(const QString& id) const
    {
        const auto* item = strip(id);
        return QRect(qRound(item->x()), qRound(item->y()), qRound(item->width()), qRound(item->height()));
    }
    int width(const QString& id) const { return bounds(id).width(); }
    // Rows of the top area, as saved.
    QStringList order(int row) const { return host->toolbarRows(ToolbarArea::Top).value(row); }
    // The stored settings of a strip in the committed layout.
    QJsonObject settings(const QString& id) const { return layout.value("strips").toObject().value(id).toObject(); }
    // The toolbar layout as the editor reports it: what a saved layout holds.
    QJsonObject state() const
    {
        QJsonObject strips;
        for (const auto& id : host->toolbarIds()) {
            const auto value = *host->toolbarState(id);
            strips.insert(id, QJsonObject{{"visible", value.visible}, {"width", value.width}, {"elastic", value.elastic},
                {"hidden", QJsonArray::fromStringList(value.hiddenItems)}});
        }
        return {{"locked", host->toolbarsLocked()}, {"rows", rowsJson(host->toolbarRows(ToolbarArea::Top))},
            {"bottomRows", rowsJson(host->toolbarRows(ToolbarArea::Bottom))}, {"strips", strips}};
    }
    ButtonItem* tail(const QString& id) const { return strip(id)->findChild<ButtonItem*>("StripOverflowButton"); }
    ButtonItem* button(const QString& id, const QString& command) const
    {
        for (auto* button : strip(id)->findChildren<ButtonItem*>("StripCommandButton"))
            if (button->property("commandId") == command) return button;
        return nullptr;
    }
    // Buttons that are shown on the strip but do not fit: the overflow.
    QStringList overflow(const QString& id) const
    {
        QStringList result;
        const auto hidden = host->toolbarState(id)->hiddenItems;
        for (const auto& description : toolbars) if (description.toolbar.id == id)
            for (const auto& action : description.actions)
                if (action.action.visible && !hidden.contains(action.id) && !button(id, action.commandId)->isVisible())
                    result.append(action.id);
        return result;
    }
    // The options a strip's tail offers after its overflow.
    QVector<MenuItemDescription> options(const QString& id) const
    {
        return describeToolbarOptions(*host, id, strip(id)->buttons());
    }
    QPoint handle(const QString& id) const
    {
        const auto* item = strip(id);
        return item->mapToScene(QPointF(uiPixels(stripHandleWidth) / 2.0, item->height() / 2)).toPoint();
    }
    // A point in a top row, in host coordinates.
    QPoint rowPoint(int row, int x) const
    {
        for (const auto& id : order(row)) if (host->toolbarState(id)->visible) {
            const auto rect = bounds(id);
            return {x, rect.center().y()};
        }
        return {x, 0};
    }
    // Starts dragging a strip by its handle and moves the pointer to a point.
    void startDrag(const QString& id, QPoint destination)
    {
        const auto start = handle(id);
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(&window, start + QPoint(0, 12));
        QTest::mouseMove(&window, destination);
        QVERIFY(window.mouseGrabberItem() == host);
    }
    void drop(QPoint destination)
    {
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, destination);
        QVERIFY(!window.mouseGrabberItem());
    }
    void cancel()
    {
        QTest::keyClick(&window, Qt::Key_Escape);
        QVERIFY(!window.mouseGrabberItem());
    }
    QQuickItem* preview() const
    {
        for (auto* item : window.contentItem()->childItems())
            if (qobject_cast<quick::PictureItem*>(item)) return item;
        return nullptr;
    }
};

const MenuItemDescription* entry(const QVector<MenuItemDescription>& items, const QString& id)
{
    for (const auto& item : items) {
        if (item.id == id) return &item;
        if (const auto* found = entry(item.children, id)) return found;
    }
    return nullptr;
}
// The entry would point into a temporary.
const MenuItemDescription* entry(QVector<MenuItemDescription>&&, const QString&) = delete;

quick::CommandStripHostItem* toolbarsOf(QQuickWindow* view)
{
    return view->contentItem()->findChild<quick::CommandStripHostItem*>();
}

quick::CommandStripItem* stripItem(QQuickWindow* view, const QString& id)
{
    for (auto* item : view->contentItem()->findChildren<quick::CommandStripItem*>())
        if (item->property("stripId").toString() == id) return item;
    return nullptr;
}

QJsonObject windowRecord(const QJsonObject& snapshot, WindowId window)
{
    for (const auto& value : snapshot.value("windows").toArray())
        if (value.toObject().value("id").toString() == window.toString(QUuid::WithoutBraces)) return value.toObject();
    return {};
}

QJsonObject withStrips(QJsonObject snapshot, WindowId window, const QJsonObject& strips)
{
    auto records = snapshot.value("windows").toArray();
    for (qsizetype index = 0; index < records.size(); ++index) {
        auto record = records.at(index).toObject();
        if (record.value("id").toString() != window.toString(QUuid::WithoutBraces)) continue;
        record.insert("strips", strips); records[index] = record;
    }
    snapshot.insert("windows", records);
    return snapshot;
}

} // namespace

class ChromeInteractionTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void narrowStripsKeepTheTailAndExposeOverflowActions();
    void hiddenActionsDoNotReserveButtonsOrOverflowEntries();
    void hiddenStripContentDoesNotReserveWidth();
    void visibilityCustomizationAndWidthsSurviveRestore();
    void restoringLockedMinimumWidthDoesNotUseTheCurrentUnlockedMinimum();
    void titleFirstFillsTheRowAndIsAWindowDragArea();
    void optionsPolicyDoesNotReserveSpaceOrChangeSavedLayout();
    void lockedEmptyOptionsDisappearAndReturnForOverflow();
    void disabledToolbarButtonsDoNotRunTheirCommand();
    void oneElasticStripOwnsEachRowAndRestoresOptionalDefaults();
    void movingElasticStripClaimsTheTargetRowAndEscRestoresTheOwner();
    void elasticContentDoesNotBecomeAWindowDragTarget();
    void customizationUpdatesMenuAndActionGeometryImmediately();
    void overflowToggleRestoresHoverAndPressState();
    void outsidePopupDismissalRestoresNativeHover_data();
    void outsidePopupDismissalRestoresNativeHover();
    void toolbarDragImmediatelyMovesThePresentationAndCancelsCleanly();
    void slidingTheFollowingHandleCompressesThePreviousStrip();
    void slidingTheFollowingHandleRestoresPreviouslyCompressedButtons();
    void removingFollowingStripsRepairsTheVacatedBoundary_data();
    void removingFollowingStripsRepairsTheVacatedBoundary();
    void movingFollowingStripsRepairsLiveAndEscRestores_data();
    void movingFollowingStripsRepairsLiveAndEscRestores();
    void rightOfElasticStripsResizeAgainstAnAnchoredRightEdge_data();
    void rightOfElasticStripsResizeAgainstAnAnchoredRightEdge();
    void fixedWidthStripRightOfElasticOnlyReorders();
    void insertionRightOfElasticSpansToTheRightNeighbour();
    void removalRightOfElasticKeepsTheStripsBeforeInPlace();
    void stripConstraintsProtectContentThroughSizingAndRestore();
    void partialRestoreIgnoresUnavailableStripsButRejectsMalformedKnownRows();
    void extremeRequestedWidthsRemainBoundedAndRestorable();
    void resettingWidthsKeepsTheCorrectAnchorAndOtherRequests_data();
    void resettingWidthsKeepsTheCorrectAnchorAndOtherRequests();
    void resetWidthMenuUsesTheHostCommandCallback();
    void resettingHiddenStripsDoesNotChangeVisibleGeometry();
    void widthResetPrioritySurvivesRestoreAndDragCancellation();
    void narrowWidthResetsYieldOnTheOppositeSide_data();
    void narrowWidthResetsYieldOnTheOppositeSide();
    void resetBeforeElasticKeepsAnAlreadyCompressedPrefix();
    void rightBlockTracksTheWindowEdgeAndRecoversRequestedWidths_data();
    void rightBlockTracksTheWindowEdgeAndRecoversRequestedWidths();
    void contextMenuListsEveryStripAndOmitsUnrelatedWindowKinds();
    void stripCustomizationsSurviveWindowKindConversions();
};

// Locked strips may hide an options tail that has nothing to show; it
// returns when the strip is unlocked or its buttons overflow, and a strip
// added later follows the same setting. The saved layout does not change.
void ChromeInteractionTest::lockedEmptyOptionsDisappearAndReturnForOverflow()
{
    Host h(600);
    h.addActions("tools", 5);
    h.sync();
    auto* tail = h.tail("tools");
    QVERIFY(tail && tail->isVisible());
    const auto layout = h.state();
    const int originalWidth = h.width("tools");
    h.hideOptions = true; h.sync();
    QVERIFY(!tail->isVisible());
    QCOMPARE(h.width("tools"), originalWidth - uiPixels(stripOptionsWidth));
    QCOMPARE(h.state(), layout);
    h.host->setToolbarsLocked(false); QVERIFY(tail->isVisible());
    h.host->setToolbarsLocked(true); QVERIFY(!tail->isVisible());
    QVERIFY(h.host->setToolbarWidth("tools", 65));
    QVERIFY(tail->isVisible());
    QVERIFY(!h.overflow("tools").isEmpty());
    QVERIFY(h.host->resetToolbarWidth("tools"));
    QVERIFY(!tail->isVisible()); QVERIFY(h.overflow("tools").isEmpty());
    h.hideOptions = false; h.sync();
    QVERIFY(tail->isVisible());
    QCOMPARE(h.width("tools"), originalWidth);
    h.hideOptions = true;
    h.addActions("later", 1, 1);
    h.sync();
    QVERIFY(!h.tail("later")->isVisible());
}

// A disabled button runs nothing when clicked.
void ChromeInteractionTest::disabledToolbarButtonsDoNotRunTheirCommand()
{
    Host h(300);
    h.addActions("tools", 1).actions[0].action.enabled = false;
    h.sync();
    h.show();
    auto* button = h.button("tools", "command.0");
    QVERIFY(button && button->isVisible() && !button->isEnabled());
    QTest::mouseClick(&h.window, Qt::LeftButton, Qt::NoModifier, button->mapToScene(button->boundingRect().center()).toPoint());
    QTest::qWait(50);
    QVERIFY(h.triggered.isEmpty());
}

// A narrow strip keeps its tail inside its bounds; the tail's menu lists the
// buttons that do not fit before the strip's options, and an entry runs its
// command. Widened, nothing overflows and the menu has only the options.
void ChromeInteractionTest::narrowStripsKeepTheTailAndExposeOverflowActions()
{
    Host h(110);
    h.addActions("tools", 8);
    h.sync();
    h.show();
    const auto overflow = h.overflow("tools");
    QVERIFY(!overflow.isEmpty());
    auto* strip = h.strip("tools");
    auto* tail = h.tail("tools");
    QVERIFY(tail && tail->isVisible());
    QVERIFY(QRectF(0, 0, strip->width(), strip->height()).contains(QRectF(tail->position(), tail->size())));
    QVERIFY(h.bounds("tools").right() < 110);
    native_input::mouse(&h.window, tail->mapToScene(tail->boundingRect().center()).toPoint(), true);
    QTRY_VERIFY(popup(&h.window));
    auto* menu = popup(&h.window);
    QVERIFY(QTest::qWaitForWindowExposed(menu));
    QQuickItem* row = nullptr;
    QTRY_VERIFY((row = namedItem(menu->contentItem(), overflow.first())));
    QVERIFY(namedItem(menu->contentItem(), QStringLiteral("StripCustomizeMenu")));
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, row->mapToScene(row->boundingRect().center()).toPoint());
    QTRY_COMPARE(h.triggered, QStringList{overflow.first()});
    QTRY_VERIFY(!popup(&h.window));
    h.resize(800);
    QVERIFY(h.overflow("tools").isEmpty());
    QVERIFY(tail->isVisible());
    const auto options = h.options("tools");
    QCOMPARE(options.size(), 3);
    QCOMPARE(options[0].id, QStringLiteral("StripResetWidthAction"));
    QCOMPARE(options[1].id, QStringLiteral("StripElasticAction"));
    QCOMPARE(options[2].id, QStringLiteral("StripCustomizeMenu"));
    QCOMPARE(options[2].kind, MenuItemDescription::Kind::Submenu);
}

// A button whose command is hidden takes no place and is not in the
// overflow; shown again, it returns.
void ChromeInteractionTest::hiddenActionsDoNotReserveButtonsOrOverflowEntries()
{
    Host h(80);
    h.addActions("tools", 5);
    h.sync();
    auto* button = h.button("tools", "command.0");
    QVERIFY(button->isVisible());
    h.toolbars[0].actions[0].action.visible = false; h.sync();
    QVERIFY(!button->isVisible()); QVERIFY(!h.overflow("tools").contains("command.0"));
    h.toolbars[0].actions[0].action.visible = true; h.sync();
    QVERIFY(button->isVisible());
    h.toolbars[0].actions[4].action.visible = false; h.sync();
    QVERIFY(!h.overflow("tools").contains("command.4"));
}

// Hidden content takes no width; the customize menu shows it unchecked and
// showing it again restores the width.
void ChromeInteractionTest::hiddenStripContentDoesNotReserveWidth()
{
    Host h(650);
    h.addContent("content", 260);
    h.sync();
    auto* tail = h.tail("content");
    QVERIFY(tail && tail->isVisible());
    const int originalWidth = h.width("content");
    QVERIFY(h.host->setToolbarItemVisible("content", "content", false));
    QVERIFY(h.width("content") < originalWidth);
    QVERIFY(tail->isVisible());
    const auto options = h.options("content");
    QCOMPARE(options.size(), 3);
    QCOMPARE(options[0].id, QStringLiteral("StripResetWidthAction"));
    QCOMPARE(options[1].id, QStringLiteral("StripElasticAction"));
    const auto* item = entry(options, "content");
    QVERIFY(item); QCOMPARE(item->action.checked, std::optional<bool>(false));
    h.run(item->commandId, item->arguments);
    QCOMPARE(h.width("content"), originalWidth);
}

// Hidden buttons, a requested width, a hidden strip, its row and the lock
// come back with a restored layout; the customize menu shows the hidden
// button unchecked and shows it again.
void ChromeInteractionTest::visibilityCustomizationAndWidthsSurviveRestore()
{
    Host original(700);
    original.addActions("tools", 6);
    original.addContent("title", 200, StripSizing::Elastic);
    original.sync();
    original.host->setToolbarsLocked(false);
    QVERIFY(original.host->setToolbarItemVisible("tools", "command.1", false));
    QVERIFY(original.host->setToolbarWidth("tools", 90));
    QVERIFY(original.host->setToolbarVisible("title", false));
    QVERIFY(original.host->moveToolbar("tools", ToolbarArea::Top, 1, 0));
    Host restored(700);
    restored.addActions("tools", 6);
    restored.addContent("title", 200, StripSizing::Elastic);
    restored.sync();
    restored.restore(original.layout);
    QCOMPARE(restored.state(), original.state());
    QVERIFY(!restored.host->toolbarsLocked());
    QVERIFY(!restored.strip("title")->isVisible());
    QVERIFY(!restored.button("tools", "command.1")->isVisible());
    const auto options = restored.options("tools");
    const auto* item = entry(options, "command.1");
    QVERIFY(item); QVERIFY(item->action.checkable); QCOMPARE(item->action.checked, std::optional<bool>(false));
    restored.run(item->commandId, item->arguments);
    QVERIFY(!restored.host->toolbarState("tools")->hiddenItems.contains("command.1"));
    QVERIFY(restored.button("tools", "command.1")->isVisible());
}

// A layout saved locked restores locked, with its width, even into a host
// that is unlocked and so has a larger least width.
void ChromeInteractionTest::restoringLockedMinimumWidthDoesNotUseTheCurrentUnlockedMinimum()
{
    Host original(600);
    original.addActions("tools", 4);
    original.sync();
    QVERIFY(original.host->toolbarsLocked());
    QVERIFY(original.host->setToolbarWidth("tools", 24));
    QVERIFY(original.host->moveToolbar("tools", ToolbarArea::Top, 1, 0));
    Host restored(600);
    restored.addActions("tools", 4);
    restored.sync();
    restored.host->setToolbarsLocked(false);
    restored.restore(original.layout);
    QVERIFY(restored.host->toolbarsLocked());
    // The saved layout leaves out the row the move emptied.
    QCOMPARE(rowsJson(restored.host->toolbarRows(ToolbarArea::Top)), original.layout.value("rows").toArray());
    QCOMPARE(restored.state().value("strips"), original.state().value("strips"));
}

// An elastic title fills its row wherever it is; there is no gutter at the
// row's ends. Double-clicking the title maximizes the window, as the toolbar
// area does, and an unlocked title has a move handle.
void ChromeInteractionTest::titleFirstFillsTheRowAndIsAWindowDragArea()
{
    Host h(640);
    auto* title = h.addContent("title", 80, StripSizing::Elastic);
    h.addActions("tools", 2);
    h.arrange({{"title", "tools"}});
    h.show();
    const int titleWidth = h.width("title");
    QVERIFY(titleWidth > 400);
    QTest::mouseDClick(&h.window, Qt::LeftButton, Qt::NoModifier, title->mapToScene(QPointF(10, 10)).toPoint());
    QTRY_COMPARE(h.maximizeRequests, 1);
    QVERIFY(h.host->moveToolbar("title", ToolbarArea::Top, 0, 1));
    QCOMPARE(h.width("title"), titleWidth);
    QCOMPARE(h.bounds("tools").left(), 0);
    QCOMPARE(h.bounds("title").right(), 640 - 1);
    h.host->setToolbarsLocked(false);
    QTest::mouseDClick(&h.window, Qt::LeftButton, Qt::NoModifier, title->mapToScene(QPointF(10, 10)).toPoint());
    QTRY_COMPARE(h.maximizeRequests, 2);
    // The handle starts a strip drag, not a window move.
    h.startDrag("title", h.rowPoint(0, 300));
    h.cancel();
}

// A strip without options has no tail and its content reaches the strip's
// end; the layout is the same. In a workbench, the title has no options
// while the menu and workspace strips have them.
void ChromeInteractionTest::optionsPolicyDoesNotReserveSpaceOrChangeSavedLayout()
{
    Host h(650);
    auto* bare = h.addContent("bare", 120, StripSizing::Content, {}, false);
    h.addContent("options", 120);
    h.sync();
    h.host->setToolbarsLocked(false);
    QVERIFY(!h.tail("bare"));
    QVERIFY(h.tail("options")->isVisible());
    const auto* bareStrip = h.strip("bare");
    QCOMPARE(qRound(bare->mapToItem(bareStrip, QPointF(bare->width(), 0)).x()), qRound(bareStrip->width()));
    QCOMPARE(h.width("bare"), h.width("options") - uiPixels(stripOptionsWidth));
    const auto layout = h.state();
    h.restore(h.layout);
    QCOMPARE(h.state(), layout);
    QVERIFY(!h.tail("bare"));
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto id = manager.createWindow();
    manager.addTab(id, {QStringLiteral("Content")});
    QTRY_VERIFY(workspace.window(id));
    auto* view = workspace.window(id);
    view->resize(1000, 600);
    QTRY_VERIFY(stripItem(view, "workspace"));
    QVERIFY(!stripItem(view, "title")->findChild<ButtonItem*>("StripOverflowButton"));
    QVERIFY(stripItem(view, "menu")->findChild<ButtonItem*>("StripOverflowButton"));
    QVERIFY(stripItem(view, "workspace")->findChild<ButtonItem*>("StripOverflowButton"));
}

// A row has one elastic strip, which takes the spare width; making another
// strip elastic takes it from the first. A layout without sizing restores
// the defaults; one with two elastic strips in a row keeps one of them.
void ChromeInteractionTest::oneElasticStripOwnsEachRowAndRestoresOptionalDefaults()
{
    const auto build = [](Host& h) {
        h.addActions("before", 2);
        h.addContent("elastic", 100, StripSizing::Elastic);
        h.addActions("after", 3);
        h.arrange({{"before", "elastic", "after"}});
    };
    Host h(850);
    build(h);
    const int beforeWidth = h.width("before"), afterWidth = h.width("after"), elasticWidth = h.width("elastic");
    QCOMPARE(h.bounds("after").right(), 850 - 1);
    h.resize(1000);
    QCOMPARE(h.width("before"), beforeWidth);
    QCOMPARE(h.width("after"), afterWidth);
    QCOMPARE(h.width("elastic"), elasticWidth + 150);
    QCOMPARE(h.bounds("after").right(), 1000 - 1);
    QVERIFY(h.host->setToolbarElastic("before", true));
    QVERIFY(h.host->toolbarState("before")->elastic);
    QVERIFY(!h.host->toolbarState("elastic")->elastic);
    QVERIFY(h.width("before") > h.width("elastic"));
    QCOMPARE(h.width("after"), afterWidth);
    QCOMPARE(h.bounds("after").right(), 1000 - 1);
    const auto snapshot = h.layout;
    auto optionalDefaults = snapshot;
    auto settings = optionalDefaults.value("strips").toObject();
    for (const auto& id : h.host->toolbarIds()) {
        auto value = settings.value(id).toObject(); value.remove("sizing"); settings.insert(id, value);
    }
    optionalDefaults.insert("strips", settings);
    Host restored(1000);
    build(restored);
    restored.restore(optionalDefaults);
    QVERIFY(!restored.host->toolbarState("before")->elastic);
    QVERIFY(restored.host->toolbarState("elastic")->elastic);
    restored.restore(snapshot);
    QCOMPARE(restored.state(), h.state());
    restored.addContent("second-row", 100, StripSizing::Elastic);
    auto twoRows = snapshot;
    twoRows.insert("rows", QJsonArray{snapshot.value("rows").toArray().first(), QJsonArray{"second-row"}});
    restored.restore(twoRows);
    QVERIFY(restored.host->toolbarState("second-row")->elastic);
    QVERIFY(restored.host->moveToolbar("before", ToolbarArea::Top, 1, 0));
    QVERIFY(restored.host->toolbarState("before")->elastic);
    QVERIFY(!restored.host->toolbarState("second-row")->elastic);
    auto multipleElastic = twoRows;
    auto multipleSettings = multipleElastic.value("strips").toObject();
    auto elasticEntry = multipleSettings.value("elastic").toObject();
    elasticEntry.insert("sizing", "elastic"); multipleSettings.insert("elastic", elasticEntry);
    multipleElastic.insert("strips", multipleSettings);
    restored.restore(multipleElastic);
    QVERIFY(!restored.host->toolbarState("before")->elastic);
    QVERIFY(restored.host->toolbarState("elastic")->elastic);
    const auto options = restored.options("before");
    const auto* elasticAction = entry(options, "StripElasticAction");
    QVERIFY(elasticAction); QCOMPARE(elasticAction->action.checked, std::optional<bool>(false));
}

// Dragged into another row, an elastic strip takes that row's elastic place
// for the drag; Esc gives it back, and a drop keeps the dragged one elastic.
void ChromeInteractionTest::movingElasticStripClaimsTheTargetRowAndEscRestoresTheOwner()
{
    Host h(600);
    h.addContent("source", 100, StripSizing::Elastic);
    h.addContent("target", 100, StripSizing::Elastic);
    h.arrange({{"source"}, {"target"}}, false);
    h.show();
    const auto snapshot = h.layout;
    const auto destination = h.rowPoint(1, 100);
    h.startDrag("source", destination);
    QVERIFY(h.host->toolbarState("source")->elastic);
    QVERIFY(!h.host->toolbarState("target")->elastic);
    QCOMPARE(h.layout, snapshot);
    h.cancel();
    QCOMPARE(h.layout, snapshot);
    QVERIFY(h.host->toolbarState("target")->elastic);
    h.startDrag("source", destination);
    h.drop(destination);
    QCOMPARE(h.order(1), (QStringList{"target", "source"}));
    QVERIFY(!h.host->toolbarState("target")->elastic);
    QVERIFY(h.host->toolbarState("source")->elastic);
    QCOMPARE(h.bounds("source").right(), 600 - 1);
}

// Content that takes the pointer itself is not part of the window's drag
// area even when elastic; content that does not is, whatever its sizing.
void ChromeInteractionTest::elasticContentDoesNotBecomeAWindowDragTarget()
{
    Host h(600);
    auto* interactive = h.addContent("interactive", 120, StripSizing::Elastic, {}, true, true);
    auto* caption = h.addContent("caption", 120, StripSizing::Elastic);
    h.sync();
    h.show();
    const auto doubleClick = [&](QQuickItem* item) {
        QTest::mouseDClick(&h.window, Qt::LeftButton, Qt::NoModifier, item->mapToScene(QPointF(10, 10)).toPoint());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 20);
    };
    doubleClick(interactive); QCOMPARE(h.maximizeRequests, 0);
    doubleClick(caption); QCOMPARE(h.maximizeRequests, 1);
    QVERIFY(h.host->setToolbarElastic("caption", false));
    doubleClick(caption); QCOMPARE(h.maximizeRequests, 2);
    QVERIFY(h.host->setToolbarElastic("interactive", true));
    doubleClick(interactive); QCOMPARE(h.maximizeRequests, 2);
}

// Hiding a menu root or a button narrows its strip at once; a command that
// hides itself leaves no overflow entry behind.
void ChromeInteractionTest::customizationUpdatesMenuAndActionGeometryImmediately()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto id = manager.createWindow();
    manager.addTab(id, {QStringLiteral("Content")});
    QTRY_VERIFY(workspace.window(id));
    auto* view = workspace.window(id);
    view->resize(1200, 600);
    QPointer<CommandStripItem> menu;
    QTRY_VERIFY((menu = stripItem(view, "menu")) && menu->width() > 0);
    QTRY_COMPARE(qRound(toolbarsOf(view)->width()), view->width());
    const int originalWidth = qRound(menu->width());
    auto* tools = namedItem(view->contentItem(), QStringLiteral("tools"));
    QVERIFY(tools && tools->isVisible());
    QVERIFY(manager.setToolbarItemVisible(id, "menu", "tools", false));
    QTRY_VERIFY(!tools->isVisible());
    QTRY_VERIFY(qRound(menu->width()) < originalWidth);
    QVERIFY(manager.setToolbarItemVisible(id, "menu", "tools", true));
    QTRY_COMPARE(qRound(menu->width()), originalWidth);

    Host h(900);
    h.addActions("tools", 3);
    h.sync();
    const int toolWidth = h.width("tools");
    QVERIFY(h.host->setToolbarItemVisible("tools", "command.0", false));
    QVERIFY(h.width("tools") < toolWidth);
    QVERIFY(!h.button("tools", "command.0")->isVisible());
    h.toolbars[0].actions[1].action.visible = false; h.sync();
    QVERIFY(!h.overflow("tools").contains("command.1"));
    QVERIFY(h.width("tools") < toolWidth - uiPixels(20));
}

// Clicking the tail again closes its menu once, without opening it again;
// afterwards the pointer hovers the buttons as before.
void ChromeInteractionTest::overflowToggleRestoresHoverAndPressState()
{
    Host h(400);
    h.window.setFlag(Qt::WindowStaysOnTopHint);
    h.window.setPosition(150, 150);
    h.addActions("tools", 3);
    h.sync();
    h.show();
    auto* tail = h.tail("tools");
    const auto tailPoint = tail->mapToScene(tail->boundingRect().center()).toPoint();
    native_input::mouse(&h.window, tailPoint, true);
    QTRY_VERIFY(popup(&h.window));
    QVERIFY(QTest::qWaitForWindowExposed(popup(&h.window)));
    QTRY_COMPARE(QGuiApplication::mouseButtons(), Qt::MouseButtons(Qt::NoButton));
    const QPointer<QQuickWindow> first = popup(&h.window);
    native_input::mouse(&h.window, tailPoint, true);
    QTRY_VERIFY(!first || !first->isVisible());
    // Still closed once the click has settled: it did not open again.
    QTest::qWait(300);
    QVERIFY(!popup(&h.window));
    QTRY_COMPARE(QGuiApplication::mouseButtons(), Qt::MouseButtons(Qt::NoButton));
    QVERIFY(!h.window.mouseGrabberItem());
    auto* button = h.button("tools", "command.0");
    native_input::mouse(&h.window, button->mapToScene(button->boundingRect().center()).toPoint());
    QTRY_VERIFY(button->hovered());
    QTRY_VERIFY(!tail->hovered());
}

void ChromeInteractionTest::outsidePopupDismissalRestoresNativeHover_data()
{
    QTest::addColumn<bool>("workbench");
    QTest::addColumn<QString>("closeTarget");
    QTest::newRow("standalone-blank") << false << QString("blank");
    QTest::newRow("workbench-title") << true << QString("blank");
    QTest::newRow("workbench-content") << true << QString("content");
    QTest::newRow("workbench-other-button") << true << QString("button");
    QTest::newRow("workbench-escape") << true << QString("escape");
    QTest::newRow("standalone-command") << false << QString("command");
    QTest::newRow("workbench-submenu-outside") << true << QString("submenu");
}

// However the tail's menu closes, nothing else runs, no item keeps the
// pointer, and the buttons hover normally afterwards.
void ChromeInteractionTest::outsidePopupDismissalRestoresNativeHover()
{
    QFETCH(bool, workbench);
    QFETCH(QString, closeTarget);
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    std::unique_ptr<Host> standalone;
    QQuickWindow* window = nullptr;
    QQuickItem* content = nullptr;
    QPointer<CommandStripItem> strip;
    int runs = 0;
    if (workbench) {
        Command counted;
        counted.id = "test.count"; counted.title = "Count";
        counted.execute = [&runs](const CommandContext&) { ++runs; return true; };
        QVERIFY(manager.commands().add(std::move(counted)));
        QVERIFY(manager.registerToolbar({"test.bar", "Commands", {"test.count", "window.settings"}}));
        workspace.setContentFactory([&content](const TabOptions&, PaneId) {
            content = new QQuickItem; content->setAcceptedMouseButtons(Qt::LeftButton); return content;
        });
        const auto id = manager.createWindow();
        manager.addTab(id, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(id));
        window = workspace.window(id);
        window->resize(750, 460);
        QTRY_VERIFY((strip = stripItem(window, "test.bar")));
    } else {
        standalone = std::make_unique<Host>(600);
        standalone->addActions("tools", 6);
        standalone->sync();
        if (closeTarget == "command") QVERIFY(standalone->host->setToolbarWidth("tools", 70));
        window = &standalone->window;
        strip = standalone->strip("tools");
    }
    window->setFlag(Qt::WindowStaysOnTopHint);
    window->setPosition(150, 150);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    window->requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(window));
    auto* host = toolbarsOf(window);
    QTRY_COMPARE(qRound(host->width()), window->width());
    auto* tail = strip->findChild<ButtonItem*>("StripOverflowButton");
    auto* button = strip->findChild<ButtonItem*>("StripCommandButton");
    QVERIFY(tail); QVERIFY(button);
    const auto center = [](QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); };
    // Blank toolbar space: past the last strip of the first row.
    QPoint blank = host->mapToScene(QPointF(host->width() - 30, 8)).toPoint();
    if (workbench) blank = center(stripItem(window, "title")) - QPoint(0, 4);
    native_input::mouse(window, blank);
    QTRY_VERIFY(!button->hovered());
    const auto triggered = standalone ? standalone->triggered : QStringList{};
    native_input::mouse(window, center(tail), true);
    QTRY_VERIFY(popup(window));
    auto* menu = popup(window);
    QVERIFY(QTest::qWaitForWindowExposed(menu));
    QTRY_COMPARE(QGuiApplication::mouseButtons(), Qt::MouseButtons(Qt::NoButton));
    if (closeTarget == "content") native_input::mouse(window, center(content), true);
    else if (closeTarget == "button") native_input::mouse(window, center(button), true);
    else if (closeTarget == "escape") native_input::key(menu, Qt::Key_Escape);
    else if (closeTarget == "command") {
        QQuickItem* first = nullptr;
        QTRY_VERIFY((first = namedItem(menu->contentItem(), standalone->overflow("tools").value(0))));
        native_input::mouse(menu, center(first), true);
    } else if (closeTarget == "submenu") {
        QQuickItem* customize = nullptr;
        QTRY_VERIFY((customize = namedItem(menu->contentItem(), QStringLiteral("StripCustomizeMenu"))));
        native_input::mouse(menu, center(customize), true);
        QTRY_VERIFY(popup(menu));
        native_input::mouse(window, blank, true);
    } else native_input::mouse(window, blank, true);
    QTRY_VERIFY(!popup(window));
    if (closeTarget == "command") QTRY_COMPARE(standalone->triggered.size(), triggered.size() + 1);
    else if (standalone) QCOMPARE(standalone->triggered, triggered);
    // The button under a closing click does not run its command.
    if (workbench) { QTest::qWait(100); QCOMPARE(runs, 0); }
    QTRY_COMPARE(QGuiApplication::mouseButtons(), Qt::MouseButtons(Qt::NoButton));
    QVERIFY(!window->mouseGrabberItem());
    native_input::mouse(window, center(button));
    QTRY_VERIFY(button->hovered());
    QVERIFY(!tail->hovered());
    native_input::mouse(window, blank);
    QTRY_VERIFY(!button->hovered());
}

// A drag shows a picture of the strip under the pointer at once and follows
// it; Esc removes it and leaves the layout as it was.
void ChromeInteractionTest::toolbarDragImmediatelyMovesThePresentationAndCancelsCleanly()
{
    Host h(650);
    h.addActions("tools", 6);
    h.addContent("title", 100, StripSizing::Elastic);
    h.arrange({{"tools"}, {"title"}}, false);
    h.show();
    const auto snapshot = h.layout;
    const auto destination = h.rowPoint(1, 100);
    h.startDrag("tools", destination);
    QPointer<QQuickItem> preview = h.preview();
    QVERIFY(preview);
    QCOMPARE(h.layout, snapshot);
    const auto first = preview->position();
    QTest::mouseMove(&h.window, destination + QPoint(40, 0));
    QCOMPARE(preview->position(), first + QPointF(40, 0));
    h.cancel();
    QVERIFY(!preview);
    QVERIFY(h.strip("tools")->isVisible());
    QCOMPARE(h.layout, snapshot);
    QCOMPARE(h.order(0), QStringList{"tools"});
}

// Dragging the next strip's handle left compresses the previous strip, which
// overflows; the two do not overlap.
void ChromeInteractionTest::slidingTheFollowingHandleCompressesThePreviousStrip()
{
    Host h(800);
    h.addActions("tools", 12);
    h.addContent("title", 100, StripSizing::Elastic);
    h.arrange({{"tools", "title"}}, false);
    h.show();
    const int originalWidth = h.width("tools");
    const auto destination = h.rowPoint(0, 100);
    h.startDrag("title", destination);
    h.drop(destination);
    QCOMPARE(h.order(0), (QStringList{"tools", "title"}));
    QVERIFY(h.width("tools") < originalWidth);
    QVERIFY(!h.overflow("tools").isEmpty());
    QVERIFY(h.bounds("title").left() > h.bounds("tools").right());
}

// Dragging the boundary back restores the compressed buttons; Esc on a third
// compression keeps them.
void ChromeInteractionTest::slidingTheFollowingHandleRestoresPreviouslyCompressedButtons()
{
    Host h(900);
    h.addActions("tools", 10);
    h.addContent("title", 100, StripSizing::Elastic);
    h.arrange({{"tools", "title"}}, false);
    h.show();
    const int originalWidth = h.width("tools");
    const auto compressed = h.rowPoint(0, 95);
    h.startDrag("title", compressed);
    h.drop(compressed);
    QVERIFY(h.width("tools") < originalWidth);
    QVERIFY(!h.overflow("tools").isEmpty());
    const auto expanded = h.rowPoint(0, originalWidth + 35);
    h.startDrag("title", expanded);
    h.drop(expanded);
    QCOMPARE(h.order(0), (QStringList{"tools", "title"}));
    QVERIFY(h.width("tools") >= originalWidth);
    QVERIFY(h.overflow("tools").isEmpty());
    const auto snapshot = h.layout;
    h.startDrag("title", compressed);
    h.cancel();
    QCOMPARE(h.layout, snapshot);
    QVERIFY(h.overflow("tools").isEmpty());
}

void ChromeInteractionTest::removingFollowingStripsRepairsTheVacatedBoundary_data()
{
    QTest::addColumn<bool>("compressed");
    QTest::addColumn<QString>("nextKind");
    for (bool compressed : {false, true}) for (const auto* next : {"none", "elastic", "content"})
        QTest::newRow(qPrintable(QString("%1-%2").arg(compressed ? "compressed" : "stretched", next))) << compressed << QString(next);
}

// Moving a strip away repairs the boundary it leaves: before an ordinary
// next strip the previous one grows into the gap and the next stays; before
// an elastic strip or the row's end, the previous one returns to its natural
// width. Restoring the earlier layout brings the earlier widths back.
void ChromeInteractionTest::removingFollowingStripsRepairsTheVacatedBoundary()
{
    QFETCH(bool, compressed);
    QFETCH(QString, nextKind);
    Host h(1200);
    h.addActions("before", 6);
    h.addActions("moved", 3);
    QStringList row{"before", "moved"};
    if (nextKind == "elastic") h.addContent("next", 100, StripSizing::Elastic);
    if (nextKind == "content") h.addActions("next", 3);
    if (nextKind != "none") row.append("next");
    h.arrange({row}, false);
    const int natural = h.width("before");
    QVERIFY(h.host->setToolbarWidth("before", compressed ? 45 : natural + 90));
    const int previousWidth = h.width("before");
    const auto vacated = h.bounds("moved");
    const int followingLeft = nextKind == "none" ? -1 : h.bounds("next").left();
    const auto snapshot = h.layout;
    QVERIFY(h.host->moveToolbar("moved", ToolbarArea::Top, 1, 0));
    if (nextKind == "content") {
        QCOMPARE(h.bounds("before").right(), vacated.right());
        QCOMPARE(h.bounds("next").left(), followingLeft);
    } else QCOMPARE(h.width("before"), natural);
    QCOMPARE(h.order(1), QStringList{"moved"});
    h.restore(snapshot);
    QCOMPARE(h.width("before"), previousWidth);
    QCOMPARE(h.order(0), row);
}

void ChromeInteractionTest::movingFollowingStripsRepairsLiveAndEscRestores_data()
{
    QTest::addColumn<QString>("nextKind");
    QTest::newRow("empty-after") << QString("none");
    QTest::newRow("elastic-after") << QString("elastic");
    QTest::newRow("ordinary-after") << QString("content");
}

// The same repair shows while the strip is dragged away, before the drop;
// nothing is saved, and Esc puts the previous width back.
void ChromeInteractionTest::movingFollowingStripsRepairsLiveAndEscRestores()
{
    QFETCH(QString, nextKind);
    Host h(1200);
    h.addActions("before", 6);
    h.addActions("moved", 3);
    QStringList row{"before", "moved"};
    if (nextKind == "elastic") h.addContent("next", 100, StripSizing::Elastic);
    if (nextKind == "content") h.addActions("next", 3);
    if (nextKind != "none") row.append("next");
    h.addContent("other-row", 100, StripSizing::Elastic);
    h.arrange({row, {"other-row"}}, false);
    h.show();
    const int natural = h.width("before");
    QVERIFY(h.host->setToolbarWidth("before", 45));
    const auto vacated = h.bounds("moved");
    const int followingLeft = nextKind == "none" ? -1 : h.bounds("next").left();
    const auto snapshot = h.layout;
    h.startDrag("moved", h.rowPoint(1, 200));
    if (nextKind == "content") {
        QCOMPARE(h.bounds("before").right(), vacated.right());
        QCOMPARE(h.bounds("next").left(), followingLeft);
    } else QCOMPARE(h.width("before"), natural);
    QCOMPARE(h.layout, snapshot);
    h.cancel();
    QCOMPARE(h.layout, snapshot);
    QCOMPARE(h.width("before"), uiPixels(45));
    QCOMPARE(h.order(0), row);
    QVERIFY(h.strip("moved")->isVisible());
}

void ChromeInteractionTest::rightOfElasticStripsResizeAgainstAnAnchoredRightEdge_data()
{
    QTest::addColumn<bool>("ordinaryBefore");
    QTest::addColumn<bool>("ordinaryAfter");
    for (bool before : {false, true}) for (bool after : {false, true})
        QTest::newRow(qPrintable(QString("%1-%2").arg(before ? "ordinary-before" : "elastic-before", after ? "fixed-next" : "window-edge")))
            << before << after;
}

// Right of the elastic strip the row is anchored to the right: dragging a
// strip's handle changes that strip's width with its right edge in place,
// an ordinary strip before it moves with the boundary, and the elastic strip
// absorbs the difference. Esc keeps the last drop.
void ChromeInteractionTest::rightOfElasticStripsResizeAgainstAnAnchoredRightEdge()
{
    QFETCH(bool, ordinaryBefore);
    QFETCH(bool, ordinaryAfter);
    Host h(1200);
    h.addContent("elastic", 100, StripSizing::Elastic);
    QStringList row{"elastic"};
    if (ordinaryBefore) { h.addActions("before", 6); row.append("before"); }
    h.addActions("resized", 6); row.append("resized");
    if (ordinaryAfter) { h.addActions("after", 3); row.append("after"); }
    h.arrange({row}, false);
    h.show();
    const auto beforeId = ordinaryBefore ? QStringLiteral("before") : QStringLiteral("elastic");
    const int originalWidth = h.width("resized");
    const int originalRight = h.bounds("resized").right();
    const QRect following = ordinaryAfter ? h.bounds("after") : QRect{};
    const QRect beforeBounds = h.bounds(beforeId);
    const int elasticWidth = h.width("elastic");
    const auto checkBefore = [&](int shift) {
        QCOMPARE(h.width("elastic"), elasticWidth + shift);
        if (ordinaryBefore) QCOMPARE(h.bounds("before"), beforeBounds.translated(shift, 0));
    };
    const int handle = uiPixels(stripHandleWidth) / 2;
    auto destination = h.rowPoint(0, h.bounds("resized").left() + handle + 50);
    h.startDrag("resized", destination);
    QCOMPARE(h.width("resized"), originalWidth - 50);
    QCOMPARE(h.bounds("resized").right(), originalRight);
    checkBefore(50);
    if (ordinaryAfter) QCOMPARE(h.bounds("after"), following);
    h.drop(destination);
    QCOMPARE(h.width("resized"), originalWidth - 50);
    QCOMPARE(h.bounds("resized").right(), originalRight);
    destination = h.rowPoint(0, h.bounds("resized").left() + handle - 75);
    h.startDrag("resized", destination);
    QCOMPARE(h.width("resized"), originalWidth + 25);
    QCOMPARE(h.bounds("resized").right(), originalRight);
    checkBefore(-25);
    if (ordinaryAfter) QCOMPARE(h.bounds("after"), following);
    h.drop(destination);
    const auto stretched = h.layout;
    const auto stretchedBounds = h.bounds("resized");
    h.startDrag("resized", h.rowPoint(0, h.bounds("resized").left() + handle + 45));
    h.cancel();
    QCOMPARE(h.layout, stretched);
    QCOMPARE(h.bounds("resized"), stretchedBounds);
    if (ordinaryAfter) QCOMPARE(h.bounds("after"), following);
}

// A fixed-width strip on the anchored side of its handle cannot change
// width, so dragging its handle within the row moves no boundary.
void ChromeInteractionTest::fixedWidthStripRightOfElasticOnlyReorders()
{
    Host h(1200);
    h.addContent("elastic", 100, StripSizing::Elastic);
    h.addActions("before", 6);
    h.addContent("fixed", 90, StripSizing::Content, {false, false, 12, false, true}, false);
    h.arrange({{"elastic", "before", "fixed"}}, false);
    h.show();
    const QRect fixed = h.bounds("fixed"), before = h.bounds("before"), elastic = h.bounds("elastic");
    const auto settings = h.layout.value("strips");
    const int handle = uiPixels(stripHandleWidth) / 2;
    for (const int shift : {-60, -20, 25}) {
        const auto destination = h.rowPoint(0, fixed.left() + handle + shift);
        h.startDrag("fixed", destination);
        QCOMPARE(h.bounds("before"), before);
        QCOMPARE(h.bounds("elastic"), elastic);
        h.drop(destination);
        QCOMPARE(h.bounds("fixed"), fixed);
        QCOMPARE(h.bounds("before"), before);
        QCOMPARE(h.layout.value("strips"), settings);
    }
}

// Dropped right of the elastic strip, the inserted strip starts at the
// pointer and reaches its right neighbour; the strip before it keeps its
// width and the strip after it stays where it is.
void ChromeInteractionTest::insertionRightOfElasticSpansToTheRightNeighbour()
{
    Host h(1200);
    h.addContent("elastic", 100, StripSizing::Elastic);
    h.addActions("before", 6);
    h.addActions("after", 3);
    h.addContent("other-row", 100, StripSizing::Elastic);
    h.addActions("moved", 2);
    h.arrange({{"elastic", "before", "after"}, {"other-row", "moved"}}, false);
    h.show();
    const int beforeWidth = h.width("before");
    const QRect after = h.bounds("after");
    const int offset = uiPixels(stripHandleWidth) / 2;
    for (const int inset : {beforeWidth / 2 + 10, beforeWidth / 2 + 30}) {
        const int pointer = h.bounds("before").left() + inset;
        h.startDrag("moved", h.rowPoint(0, pointer));
        QCOMPARE(h.order(0), (QStringList{"elastic", "before", "moved", "after"}));
        QCOMPARE(h.bounds("moved").left(), pointer - offset);
        QCOMPARE(h.bounds("moved").right() + 1 + uiPixels(stripSpacing), after.left());
        QCOMPARE(h.bounds("after"), after);
        QCOMPARE(h.width("before"), beforeWidth);
        h.cancel();
    }
}

// Right of the elastic strip the right neighbour fills a vacated slot, so
// the strips before it stay put.
void ChromeInteractionTest::removalRightOfElasticKeepsTheStripsBeforeInPlace()
{
    Host h(1200);
    h.addContent("elastic", 100, StripSizing::Elastic);
    h.addActions("left", 3);
    h.addActions("removed", 3);
    h.addActions("right", 3);
    h.addContent("other-row", 100, StripSizing::Elastic);
    h.arrange({{"elastic", "left", "removed", "right"}, {"other-row"}}, false);
    h.show();
    const QRect left = h.bounds("left"), right = h.bounds("right");
    const int vacatedLeft = h.bounds("removed").left();
    const auto destination = h.rowPoint(1, 200);
    h.startDrag("removed", destination);
    QCOMPARE(h.bounds("left"), left);
    QCOMPARE(h.bounds("right").right(), right.right());
    QCOMPARE(h.bounds("right").left(), vacatedLeft);
    h.drop(destination);
    QCOMPARE(h.order(0), (QStringList{"elastic", "left", "right"}));
    QCOMPARE(h.bounds("left"), left);
    QCOMPARE(h.bounds("right").right(), right.right());
}

// A strip that may neither shrink nor stretch refuses a narrower width and
// elastic sizing, keeps its natural width in a narrow window, and a saved
// layout cannot give it either.
void ChromeInteractionTest::stripConstraintsProtectContentThroughSizingAndRestore()
{
    Host h(800);
    h.addContent("elastic", 100, StripSizing::Elastic);
    h.addContent("protected", 90, StripSizing::Content, {false, false}, false);
    h.arrange({{"elastic", "protected"}}, false);
    const int natural = h.width("protected");
    QVERIFY(!h.host->setToolbarWidth("protected", natural - 1));
    QVERIFY(!h.host->setToolbarElastic("protected", true));
    QVERIFY(h.host->setToolbarWidth("protected", natural + 60));
    QCOMPARE(h.width("protected"), natural + 60);
    h.resize(h.host->minimumWidth());
    QCOMPARE(h.width("protected"), natural);
    QVERIFY(h.bounds("protected").right() < h.host->minimumWidth());
    auto saved = h.layout;
    auto settings = saved.value("strips").toObject();
    auto value = settings.value("protected").toObject();
    value.insert("width", 36); value.insert("sizing", "elastic");
    settings.insert("protected", value); saved.insert("strips", settings);
    h.restore(saved);
    QVERIFY(!h.host->toolbarState("protected")->elastic);
    QCOMPARE(h.width("protected"), natural);
    QVERIFY(!h.tail("protected"));
}

// Strips this window does not have are left out of a restored layout; its
// own strips take their rows, width and the lock. A layout with a strip
// twice, a row item that is not a name, or a wrong value type is refused.
void ChromeInteractionTest::partialRestoreIgnoresUnavailableStripsButRejectsMalformedKnownRows()
{
    Host target(600);
    target.addContent("known", 80);
    target.sync();
    const QJsonObject source{{"locked", false}, {"rows", QJsonArray{QJsonArray{"missing"}, QJsonArray{"known"}}},
        {"strips", QJsonObject{{"known", QJsonObject{{"width", 120}}}, {"missing", QJsonObject{{"width", 60}}}}}};
    target.restore(source);
    QCOMPARE(target.order(0), QStringList{});
    QCOMPARE(target.order(1), QStringList{"known"});
    QVERIFY(!target.host->toolbarsLocked());
    QCOMPARE(target.host->toolbarState("known")->width, 120);

    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto id = manager.createWindow();
    manager.addTab(id, {QStringLiteral("Content")});
    QTRY_VERIFY(workspace.window(id));
    QVERIFY(manager.setToolbarsLocked(id, false));
    QVERIFY(manager.setToolbarsLocked(id, true));
    const auto valid = manager.saveLayout();
    const auto strips = windowRecord(valid, id).value("strips").toObject();
    const auto rejected = [&](QJsonObject changed) {
        QVERIFY(!manager.restoreLayout(withStrips(valid, id, changed)));
        QCOMPARE(manager.saveLayout(), valid);
    };
    auto duplicate = strips;
    duplicate.insert("rows", QJsonArray{QJsonArray{"menu", "title", "caption-controls"}, QJsonArray{"workspace", "menu"}});
    rejected(duplicate);
    auto malformed = strips;
    malformed.insert("rows", QJsonArray{QJsonArray{42, "menu", "title", "caption-controls"}, QJsonArray{"workspace"}});
    rejected(malformed);
    auto priority = strips;
    auto settings = priority.value("strips").toObject();
    auto workspaceSettings = settings.value("workspace").toObject();
    workspaceSettings.insert("naturalWidthPriority", "invalid");
    settings.insert("workspace", workspaceSettings); priority.insert("strips", settings);
    rejected(priority);
}

// Huge requested widths stay inside the row with every strip usable, and
// the requests themselves are kept.
void ChromeInteractionTest::extremeRequestedWidthsRemainBoundedAndRestorable()
{
    Host h(640);
    for (const auto* id : {"first", "second", "third"}) h.addActions(id, 3);
    h.addContent("elastic", 100, StripSizing::Elastic);
    h.arrange({{"first", "second", "third", "elastic"}}, false);
    for (const auto* id : {"first", "second", "third"})
        QVERIFY(h.host->setToolbarWidth(id, std::numeric_limits<int>::max()));
    const auto saved = h.layout;
    const auto state = h.state();
    for (const auto& id : h.host->toolbarIds()) {
        QVERIFY(h.width(id) >= uiPixels(36));
        QVERIFY(h.bounds(id).right() < 640);
    }
    QVERIFY(h.host->moveToolbar("second", ToolbarArea::Top, 1, 0));
    h.restore(saved);
    QCOMPARE(h.state(), state);
    QCOMPARE(h.bounds("elastic").right(), 640 - 1);
}

void ChromeInteractionTest::resettingWidthsKeepsTheCorrectAnchorAndOtherRequests_data()
{
    QTest::addColumn<QString>("side");
    QTest::addColumn<bool>("compressed");
    for (const auto* side : {"no-elastic", "before-elastic", "after-elastic"})
        for (bool compressed : {false, true})
            QTest::newRow(qPrintable(QString("%1-%2").arg(side, compressed ? "compressed" : "stretched"))) << QString(side) << compressed;
}

// Resetting a strip's width keeps the edge on the row's anchored side and
// every other request; the reset is saved and survives restoring.
void ChromeInteractionTest::resettingWidthsKeepsTheCorrectAnchorAndOtherRequests()
{
    QFETCH(QString, side);
    QFETCH(bool, compressed);
    Host h(1200);
    QStringList row{"before"};
    h.addActions("before", 2);
    if (side == "after-elastic") { h.addContent("elastic", 100, StripSizing::Elastic); row.append("elastic"); }
    h.addActions("target", 6); row.append("target");
    h.addActions("after", 4); row.append("after");
    if (side == "before-elastic") { h.addContent("elastic", 100, StripSizing::Elastic); row.append("elastic"); }
    h.arrange({row}, false);
    const int natural = h.width("target");
    QVERIFY(h.host->setToolbarWidth("before", 100));
    QVERIFY(h.host->setToolbarWidth("after", 150));
    const int requested = compressed ? 45 : natural + 80;
    QVERIFY(h.host->setToolbarWidth("target", requested));
    const int head = h.bounds("target").left(), tail = h.bounds("target").right();
    const QRect after = h.bounds("after");
    const auto original = h.layout;
    QVERIFY(h.host->resetToolbarWidth("target"));
    QCOMPARE(h.width("target"), natural);
    if (side == "after-elastic") {
        QCOMPARE(h.bounds("target").right(), tail);
        QCOMPARE(h.bounds("after"), after);
    } else {
        QCOMPARE(h.bounds("target").left(), head);
        QCOMPARE(h.bounds("after").left(), after.left() + natural - requested);
    }
    const auto reset = h.layout;
    QCOMPARE(reset.value("rows"), original.value("rows"));
    for (const auto& id : h.host->toolbarIds()) if (id != "target")
        QCOMPARE(h.settings(id), original.value("strips").toObject().value(id).toObject());
    QCOMPARE(h.settings("target").value("width").toInt(), -1);
    QVERIFY(h.settings("target").value("naturalWidthPriority").toBool());
    const auto resetBounds = h.bounds("target");
    h.restore(original);
    h.restore(reset);
    QCOMPARE(h.bounds("target"), resetBounds);
    h.resize(1201); h.resize(1200);
    QCOMPARE(h.bounds("target"), resetBounds);
}

// The options menu's reset runs the reset command for that strip once.
void ChromeInteractionTest::resetWidthMenuUsesTheHostCommandCallback()
{
    Host h(600);
    h.addActions("tools", 5).toolbar.title = QStringLiteral("工具测试");
    h.sync();
    h.show();
    const int natural = h.width("tools");
    QVERIFY(h.host->setToolbarWidth("tools", 45));
    QCOMPARE(h.host->toolbarTitle("tools"), QStringLiteral("工具测试"));
    QVERIFY(h.host->toolbarTitle("missing").isEmpty());
    int requests = 0; QString requested;
    h.host->triggered = [&](const QString& id, const QVariantMap& arguments) {
        if (id != "window.toolbar.resetSize") return;
        ++requests; requested = arguments.value("strip").toString();
        QVERIFY(h.host->resetToolbarWidth(requested));
    };
    auto* tail = h.tail("tools");
    native_input::mouse(&h.window, tail->mapToScene(tail->boundingRect().center()).toPoint(), true);
    QTRY_VERIFY(popup(&h.window));
    auto* menu = popup(&h.window);
    QVERIFY(QTest::qWaitForWindowExposed(menu));
    QQuickItem* reset = nullptr;
    QTRY_VERIFY((reset = namedItem(menu->contentItem(), QStringLiteral("StripResetWidthAction"))));
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, reset->mapToScene(reset->boundingRect().center()).toPoint());
    QTRY_COMPARE(requests, 1);
    QCOMPARE(requested, QStringLiteral("tools"));
    QCOMPARE(h.width("tools"), natural);
    QVERIFY(!h.host->resetToolbarWidth("missing"));
}

// Resetting a hidden strip only clears its own request.
void ChromeInteractionTest::resettingHiddenStripsDoesNotChangeVisibleGeometry()
{
    Host h(700);
    for (const auto& [id, count] : {std::pair{"before", 2}, {"target", 6}, {"hidden", 4}, {"after", 3}}) h.addActions(id, count);
    h.arrange({{"before", "target", "hidden", "after"}}, false);
    const int natural = h.width("target");
    QVERIFY(h.host->setToolbarWidth("hidden", 70)); QVERIFY(h.host->setToolbarVisible("hidden", false));
    QVERIFY(h.host->setToolbarWidth("target", 45));
    const int head = h.bounds("target").left();
    QVERIFY(h.host->resetToolbarWidth("target"));
    QCOMPARE(h.bounds("target").left(), head); QCOMPARE(h.width("target"), natural);
    const QRect before = h.bounds("before"), target = h.bounds("target"), after = h.bounds("after");
    const auto targetSettings = h.settings("target");
    QVERIFY(h.host->resetToolbarWidth("hidden"));
    QCOMPARE(h.bounds("before"), before);
    QCOMPARE(h.bounds("target"), target);
    QCOMPARE(h.bounds("after"), after);
    QCOMPARE(h.settings("hidden").value("width").toInt(), -1);
    QCOMPARE(h.settings("target"), targetSettings);
}

// The natural-width priority a reset gives survives a cancelled drag and a
// restore; an explicit width or a move to another row clears it, and a
// restored layout keeps it on one strip of a row only.
void ChromeInteractionTest::widthResetPrioritySurvivesRestoreAndDragCancellation()
{
    Host h(500);
    for (const auto& [id, count] : {std::pair{"before", 2}, {"target", 6}, {"after", 4}}) h.addActions(id, count);
    h.addContent("second-row", 100, StripSizing::Elastic);
    h.arrange({{"before", "target", "after"}, {"second-row"}}, false);
    h.show();
    QVERIFY(h.host->setToolbarWidth("target", 45)); QVERIFY(h.host->resetToolbarWidth("target"));
    const auto reset = h.layout;
    const QRect targetBounds = h.bounds("target");
    h.startDrag("target", h.rowPoint(1, 100));
    QCOMPARE(h.layout, reset);
    h.cancel();
    QCOMPARE(h.layout, reset); QCOMPARE(h.bounds("target"), targetBounds);
    QVERIFY(h.host->setToolbarWidth("target", 50));
    QVERIFY(!h.settings("target").contains("naturalWidthPriority"));
    h.restore(reset);
    QCOMPARE(h.bounds("target"), targetBounds);
    auto multiple = reset;
    auto settings = multiple.value("strips").toObject();
    auto before = settings.value("before").toObject(); before.insert("naturalWidthPriority", true); settings.insert("before", before);
    multiple.insert("strips", settings);
    h.restore(multiple);
    // An edit commits the normalized layout.
    h.host->setToolbarsLocked(true); h.host->setToolbarsLocked(false);
    QVERIFY(!h.settings("before").contains("naturalWidthPriority"));
    QVERIFY(h.settings("target").value("naturalWidthPriority").toBool());
    auto explicitWidth = reset;
    auto explicitSettings = explicitWidth.value("strips").toObject();
    auto explicitTarget = explicitSettings.value("target").toObject();
    explicitTarget.insert("width", 90); explicitSettings.insert("target", explicitTarget);
    explicitWidth.insert("strips", explicitSettings);
    h.restore(explicitWidth);
    h.host->setToolbarsLocked(true); h.host->setToolbarsLocked(false);
    QCOMPARE(h.settings("target").value("width").toInt(), 90);
    QVERIFY(!h.settings("target").contains("naturalWidthPriority"));
    h.restore(reset);
    QVERIFY(h.host->moveToolbar("target", ToolbarArea::Top, 1, 0));
    for (const auto& value : h.layout.value("strips").toObject())
        QVERIFY(!value.toObject().contains("naturalWidthPriority"));
}

// Resetting a strip before the elastic one keeps the already compressed
// strips before it as they are, and every other request.
void ChromeInteractionTest::resetBeforeElasticKeepsAnAlreadyCompressedPrefix()
{
    Host h(600);
    h.addActions("before", 8);
    h.addActions("target", 6);
    h.addContent("elastic", 100, StripSizing::Elastic);
    h.addActions("right", 8);
    h.arrange({{"before", "target", "elastic", "right"}}, false);
    QVERIFY(h.host->setToolbarWidth("before", 400));
    QVERIFY(h.host->setToolbarWidth("target", 45));
    QVERIFY(h.host->setToolbarWidth("right", 400));
    QVERIFY(h.width("before") < uiPixels(400));
    const int head = h.bounds("target").left();
    const int prefixWidth = h.width("before");
    const QRect right = h.bounds("right");
    QVERIFY(h.host->resetToolbarWidth("target"));
    QCOMPARE(h.bounds("target").left(), head);
    QCOMPARE(h.width("before"), prefixWidth);
    QCOMPARE(h.bounds("right"), right);
    QCOMPARE(h.settings("before").value("width").toInt(), 400);
    QCOMPARE(h.settings("right").value("width").toInt(), 400);
    QCOMPARE(h.settings("target").value("width").toInt(), -1);
}

void ChromeInteractionTest::narrowWidthResetsYieldOnTheOppositeSide_data()
{
    QTest::addColumn<bool>("rightOfElastic");
    QTest::newRow("head-fixed") << false;
    QTest::newRow("tail-fixed") << true;
}

// In a short row, a strip reset to its natural width takes the room from the
// strips on the free side; widened, it is natural again, and at the least
// width every strip is still usable.
void ChromeInteractionTest::narrowWidthResetsYieldOnTheOppositeSide()
{
    QFETCH(bool, rightOfElastic);
    Host h(1200);
    QStringList row{"before"};
    h.addActions("before", 2);
    if (rightOfElastic) {
        h.addContent("elastic", 100, StripSizing::Elastic);
        h.addActions("preceding", 8);
        row << "elastic" << "preceding";
    }
    h.addActions("target", 8);
    h.addActions("after", 8);
    row << "target" << "after";
    h.arrange({row}, false);
    const int natural = h.width("target");
    QVERIFY(h.host->setToolbarWidth("before", 100)); QVERIFY(h.host->setToolbarWidth("target", 45));
    QVERIFY(h.host->setToolbarWidth("after", rightOfElastic ? 100 : 220));
    if (rightOfElastic) QVERIFY(h.host->setToolbarWidth("preceding", 220));
    h.resize(360);
    const QRect original = h.bounds("target");
    const auto snapshot = h.layout;
    QVERIFY(h.host->resetToolbarWidth("target"));
    QVERIFY(h.width("target") >= uiPixels(36)); QVERIFY(h.width("target") <= natural);
    if (rightOfElastic) {
        QCOMPARE(h.bounds("target").right(), original.right());
        QCOMPARE(h.width("preceding"), uiPixels(36));
    } else {
        QCOMPARE(h.bounds("target").left(), original.left());
        QCOMPARE(h.width("after"), uiPixels(36));
    }
    for (const auto& id : h.host->toolbarIds()) if (id != "target")
        QCOMPARE(h.settings(id), snapshot.value("strips").toObject().value(id).toObject());
    h.resize(1200);
    QCOMPARE(h.width("target"), natural);
    const int least = h.host->minimumWidth();
    h.resize(least);
    for (const auto& id : h.host->toolbarIds()) {
        QVERIFY(h.width(id) >= uiPixels(36));
        QVERIFY(h.bounds(id).right() < least);
    }
}

void ChromeInteractionTest::rightBlockTracksTheWindowEdgeAndRecoversRequestedWidths_data()
{
    QTest::addColumn<bool>("hiddenTrailing");
    QTest::newRow("two-trailing-strips") << false;
    QTest::newRow("hidden-trailing-strip") << true;
}

// The strips right of the elastic one stay at the window's right edge as it
// narrows and widens, and get their requested widths back; nothing is saved.
void ChromeInteractionTest::rightBlockTracksTheWindowEdgeAndRecoversRequestedWidths()
{
    QFETCH(bool, hiddenTrailing);
    Host h(1200);
    h.addActions("before", 10);
    h.addContent("elastic", 100, StripSizing::Elastic);
    h.addActions("right-first", 5);
    h.addActions("right-last", 3);
    h.arrange({{"before", "elastic", "right-first", "right-last"}}, false);
    QVERIFY(h.host->setToolbarWidth("before", 400)); QVERIFY(h.host->setToolbarWidth("right-first", 130));
    QVERIFY(h.host->setToolbarWidth("right-last", 90));
    if (hiddenTrailing) QVERIFY(h.host->setToolbarVisible("right-last", false));
    const auto saved = h.layout;
    const auto lastId = hiddenTrailing ? QStringLiteral("right-first") : QStringLiteral("right-last");
    for (const int width : {800, 500, h.host->minimumWidth(), 1300, 1200}) {
        h.resize(width);
        QCOMPARE(h.bounds(lastId).right(), width - 1);
        if (!hiddenTrailing)
            QCOMPARE(h.bounds("right-last").left() - h.bounds("right-first").right() - 1, uiPixels(stripSpacing));
        QCOMPARE(h.layout, saved);
        if (width >= 500) {
            QCOMPARE(h.width("right-first"), uiPixels(130));
            if (!hiddenTrailing) QCOMPARE(h.width("right-last"), uiPixels(90));
        }
    }
    h.restore(saved);
    QCOMPARE(h.width("right-first"), uiPixels(130));
    QCOMPARE(h.bounds(lastId).right(), 1200 - 1);
}

// The toolbar area's menu lists every strip of the window and no window
// commands; its entry hides a strip.
void ChromeInteractionTest::contextMenuListsEveryStripAndOmitsUnrelatedWindowKinds()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto id = manager.createWindow();
    manager.addTab(id, {QStringLiteral("Content")});
    QTRY_VERIFY(workspace.window(id));
    const QPointer<QQuickWindow> view(workspace.window(id));
    view->resize(1000, 600);
    view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
    QPointer<CommandStripItem> strip;
    QTRY_VERIFY((strip = stripItem(view, "workspace")));
    QTRY_COMPARE(qRound(toolbarsOf(view)->width()), view->width());
    QStringList listed;
    for (const auto& item : describeToolbarAreaMenu(*toolbarsOf(view)))
        if (item.id.startsWith("StripVisibility/")) listed.append(item.arguments.value("strip").toString());
    QCOMPARE(listed, (QStringList{"menu", "title", "caption-controls", "workspace"}));
    const auto point = strip->mapToScene(QPointF(strip->width() + 8, strip->height() / 2)).toPoint();
    QContextMenuEvent event(QContextMenuEvent::Mouse, point, view->mapToGlobal(point));
    QCoreApplication::sendEvent(view, &event);
    QTRY_VERIFY(popup(view));
    auto* menu = popup(view);
    QVERIFY(QTest::qWaitForWindowExposed(menu));
    QQuickItem* visibility = nullptr;
    QTRY_VERIFY((visibility = namedItem(menu->contentItem(), QStringLiteral("StripVisibility/workspace"))));
    for (const auto* command : {"window.promote", "window.redock", "window.demote"})
        QVERIFY(!namedItem(menu->contentItem(), command));
    QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, visibility->mapToScene(visibility->boundingRect().center()).toPoint());
    QTRY_VERIFY(!manager.toolbarState(id, "workspace")->visible);
}

// Each window kind keeps its own toolbar layout: a floating window's edits
// leave the workbench layout it had, which promoting brings back.
void ChromeInteractionTest::stripCustomizationsSurviveWindowKindConversions()
{
    WindowManager manager(WindowManager::Presentation::External);
    QuickWorkspace workspace(manager);
    workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
    const auto id = manager.createWindow();
    const auto other = manager.createWindow();
    manager.addTab(id, {QStringLiteral("Content")});
    manager.addTab(other, {QStringLiteral("Other")});
    QTRY_VERIFY(workspace.window(id) && manager.toolbarState(id, "workspace"));
    QVERIFY(manager.setToolbarsLocked(id, false));
    QVERIFY(manager.moveToolbar(id, "title", ToolbarArea::Top, 1, 0));
    QVERIFY(manager.setToolbarVisible(id, "workspace", false));
    QVERIFY(manager.setToolbarItemVisible(id, "workspace", "pane.split.right", false));
    const auto workbench = windowRecord(manager.saveLayout(), id).value("strips").toObject();
    QVERIFY(manager.demoteWindow(id, other));
    QTRY_VERIFY(manager.toolbarState(id, "floating-menu"));
    QVERIFY(!manager.toolbarState(id, "menu"));
    QVERIFY(!manager.toolbarState(id, "workspace"));
    QCOMPARE(windowRecord(manager.saveLayout(), id).value("stripLayouts").toObject().value("workbench").toObject(), workbench);
    QVERIFY(manager.moveToolbar(id, "caption-controls", ToolbarArea::Bottom, 0, 0));
    const auto floating = windowRecord(manager.saveLayout(), id).value("strips").toObject();
    QVERIFY(!floating.value("strips").toObject().contains("menu"));
    QVERIFY(!floating.value("strips").toObject().contains("workspace"));
    QVERIFY(manager.promoteWindow(id));
    QTRY_VERIFY(manager.toolbarState(id, "menu"));
    QCOMPARE(windowRecord(manager.saveLayout(), id).value("strips").toObject(), workbench);
    QVERIFY(manager.demoteWindow(id, other));
    QTRY_VERIFY(manager.toolbarState(id, "floating-menu"));
    QCOMPARE(windowRecord(manager.saveLayout(), id).value("strips").toObject(), floating);
    QCOMPARE(windowRecord(manager.saveLayout(), id).value("stripLayouts").toObject().value("workbench").toObject(), workbench);
}

QTEST_MAIN(ChromeInteractionTest)
#include "chrome_interaction_test.moc"
