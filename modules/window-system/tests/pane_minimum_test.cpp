// SPDX-License-Identifier: MIT
// Pane content minimums on a Quick workbench. Content declares its minimum
// with Qt Quick Layouts (Layout.minimumWidth and Layout.minimumHeight); a
// pane without one takes a default. Splits add their panes' minimums along
// their axis, bars add theirs, and the window never shrinks below the page,
// also when the content needs more than the screen. Changes propagate
// without remounting the content, and content resized by the layout may
// release the workspace and its manager.
#include "quick_settle.hpp"
#include "quick/tab_content_item.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/ui_scale.hpp>
#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QHash>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScreen>
#include <QTest>
#include "support/test_main.hpp"
#include <memory>

using namespace window_system;

namespace {
QRectF area(const QQuickItem* item) { return item->mapRectToScene(item->boundingRect()); }

// A Quick workbench whose panes get the content given for them.
struct Fixture {
    QQmlEngine& engine;
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>();
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    QHash<PaneId, QQuickItem*> given;
    explicit Fixture(QQmlEngine& engine) : engine(engine)
    {
        workspace->setContentFactory([this](const TabOptions&, PaneId pane) { return given.contains(pane) ? given.take(pane) : new QQuickItem; });
    }
    ~Fixture() { workspace.reset(); qDeleteAll(given); }
    // Content declaring a minimum through its `minimumWidth` and `minimumHeight`.
    QQuickItem* declaring(QSize minimum)
    {
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport QtQuick.Layouts\n"
                          "Item { property int minimumWidth; property int minimumHeight;"
                          " Layout.minimumWidth: minimumWidth; Layout.minimumHeight: minimumHeight }", {});
        auto* item = qobject_cast<QQuickItem*>(component.create());
        if (!item) qWarning() << component.errors();
        else { item->setProperty("minimumWidth", minimum.width()); item->setProperty("minimumHeight", minimum.height()); }
        return item;
    }
    // The content the next sync creates for the pane.
    QQuickItem* give(PaneId pane, QQuickItem* item) { given.insert(pane, item); return item; }
    PaneId active(TabId tab) const { return manager->model().tab(tab)->activePane; }
    QQuickWindow* show(WindowId window) const
    {
        QQuickWindow* view = nullptr;
        if (!QTest::qWaitFor([&] { return (view = workspace->window(window)); })) return nullptr;
        return QTest::qWaitForWindowExposed(view) ? view : nullptr;
    }
    quick::TabContentItem* page(QQuickWindow* view, TabId tab) const
    {
        for (auto* item : view->contentItem()->findChildren<quick::TabContentItem*>()) if (item->tab() == tab) return item;
        return nullptr;
    }
    int separator() const { return std::max(1, manager->theme().metrics.splitterWidth); }
};

void declare(QQuickItem* content, QSize minimum)
{
    content->setProperty("minimumWidth", minimum.width());
    content->setProperty("minimumHeight", minimum.height());
}

// Shrinks the window as far as it goes.
void shrink(QQuickWindow* view)
{
    view->resize(1, 1);
    quick_settle::settle();
}

void verifyFits(QQuickWindow* view, const QList<std::pair<QQuickItem*, QSize>>& contents)
{
    const QRectF scene(QPointF(), QSizeF(view->size()));
    for (int i = 0; i < contents.size(); ++i) {
        const auto [content, minimum] = contents[i];
        const auto bounds = area(content);
        QVERIFY2(bounds.width() >= minimum.width() && bounds.height() >= minimum.height(),
                 qPrintable(QStringLiteral("content %1 is %2x%3").arg(i).arg(bounds.width()).arg(bounds.height())));
        QVERIFY(scene.contains(bounds));
        for (int j = i + 1; j < contents.size(); ++j) QVERIFY(!bounds.intersects(area(contents[j].first)));
    }
}
} // namespace

class PaneMinimumTest final : public QObject {
    Q_OBJECT
    QQmlEngine engine_;
private slots:
    void initTestCase() { qApp->setQuitOnLastWindowClosed(false); }
    void cleanup() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }
    void splitsAndWindowHonorContentMinimums_data();
    void splitsAndWindowHonorContentMinimums();
    void nestedSplitsPropagateBothAxes();
    void aPaneWithoutADeclarationTakesTheDefault();
    void minimumChangesPropagateWithoutRemountingContent();
    void sharedAndPerPaneBarsContributeTheirOwnMinimums();
    void initialPlacementDoesNotLowerContentMinimum();
    void contentResizedByTheLayoutMayReleaseTheWorkspace();
};

void PaneMinimumTest::splitsAndWindowHonorContentMinimums_data()
{
    QTest::addColumn<Placement>("placement");
    QTest::newRow("right") << Placement::Right;
    QTest::newRow("bottom") << Placement::Bottom;
}

void PaneMinimumTest::splitsAndWindowHonorContentMinimums()
{
    QFETCH(Placement, placement);
    Fixture f(engine_);
    auto& manager = *f.manager;
    const QSize firstMinimum(210, 170), secondMinimum(160, 130);
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("Content minimum")});
    auto* first = f.give(f.active(tab), f.declaring(firstMinimum));
    const auto split = manager.splitPane(tab, f.active(tab), placement);
    QVERIFY(!split.isNull());
    auto* second = f.give(split, f.declaring(secondMinimum));
    auto* view = f.show(window); QVERIFY(view);
    const bool horizontal = placement == Placement::Right;
    const QSize expected(horizontal ? firstMinimum.width() + secondMinimum.width() + f.separator()
                                    : std::max(firstMinimum.width(), secondMinimum.width()),
                         horizontal ? std::max(firstMinimum.height(), secondMinimum.height())
                                    : firstMinimum.height() + secondMinimum.height() + f.separator());
    auto* page = f.page(view, tab); QVERIFY(page);
    QTRY_COMPARE(page->minimumSize(), expected);
    QTRY_VERIFY(view->minimumWidth() >= expected.width() && view->minimumHeight() >= expected.height());
    shrink(view);
    QVERIFY(view->width() >= expected.width() && view->height() >= expected.height());
    verifyFits(view, {{first, firstMinimum}, {second, secondMinimum}});
}

void PaneMinimumTest::nestedSplitsPropagateBothAxes()
{
    Fixture f(engine_);
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("Nested")});
    auto* first = f.give(f.active(tab), f.declaring({190, 120}));
    const auto secondPane = manager.splitPane(tab, f.active(tab), Placement::Right);
    auto* second = f.give(secondPane, f.declaring({170, 140}));
    const auto thirdPane = manager.splitPane(tab, secondPane, Placement::Bottom);
    QVERIFY(!thirdPane.isNull());
    auto* third = f.give(thirdPane, f.declaring({220, 100}));
    auto* view = f.show(window); QVERIFY(view);
    auto* page = f.page(view, tab); QVERIFY(page);
    QTRY_COMPARE(page->minimumSize(), QSize(190 + f.separator() + 220, 140 + f.separator() + 100));
    shrink(view);
    verifyFits(view, {{first, {190, 120}}, {second, {170, 140}}, {third, {220, 100}}});
}

// A declaration smaller than the default stands; an axis left open takes it.
void PaneMinimumTest::aPaneWithoutADeclarationTakesTheDefault()
{
    Fixture f(engine_);
    auto& manager = *f.manager;
    const QSize fallback(uiPixels(140), uiPixels(85));
    const auto window = manager.createWindow();
    const auto plain = manager.addTab(window, {QStringLiteral("Plain")});
    const auto declared = manager.addTab(window, {QStringLiteral("Declared")});
    auto* content = f.give(f.active(declared), f.declaring({}));
    auto* view = f.show(window); QVERIFY(view);
    // A tab has no page before it is shown.
    QVERIFY(manager.activateTab(plain));
    quick::TabContentItem* page = nullptr;
    QTRY_VERIFY((page = f.page(view, plain)));
    QTRY_COMPARE(page->minimumSize(), fallback);
    QVERIFY(manager.activateTab(declared));
    QTRY_VERIFY((page = f.page(view, declared)));
    QTRY_COMPARE(page->minimumSize(), fallback);
    declare(content, {28, 19});
    QTRY_COMPARE(page->minimumSize(), QSize(28, 19));
    declare(content, {0, 22});
    QTRY_COMPARE(page->minimumSize(), QSize(fallback.width(), 22));
}

void PaneMinimumTest::minimumChangesPropagateWithoutRemountingContent()
{
    Fixture f(engine_);
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("Dynamic")});
    const auto pane = f.active(tab);
    auto* first = f.give(pane, f.declaring({170, 95}));
    const auto split = manager.splitPane(tab, pane, Placement::Right);
    QVERIFY(!split.isNull());
    auto* second = f.give(split, f.declaring({130, 90}));
    auto* view = f.show(window); QVERIFY(view);
    auto* page = f.page(view, tab); QVERIFY(page);
    const QPointer<QQuickItem> frame = first->parentItem();
    const int separator = f.separator();
    QTRY_COMPARE(page->minimumSize(), QSize(170 + separator + 130, 95));
    declare(first, {390, 210});
    QTRY_COMPARE(page->minimumSize(), QSize(390 + separator + 130, 210));
    QTRY_VERIFY(view->minimumWidth() >= 390 + separator + 130);
    shrink(view);
    verifyFits(view, {{first, {390, 210}}, {second, {130, 90}}});
    declare(first, {450, 240});
    QTRY_COMPARE(page->minimumSize(), QSize(450 + separator + 130, 240));
    QTRY_VERIFY(view->minimumWidth() >= 450 + separator + 130);
    const int expanded = view->minimumWidth();
    declare(first, {45, 30});
    QTRY_COMPARE(page->minimumSize(), QSize(45 + separator + 130, 90));
    QTRY_VERIFY(view->minimumWidth() < expanded);
    QCOMPARE(f.page(view, tab), page);
    QCOMPARE(first->parentItem(), frame.data());
    QCOMPARE(f.workspace->content(pane), first);
}

void PaneMinimumTest::sharedAndPerPaneBarsContributeTheirOwnMinimums()
{
    Fixture f(engine_);
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("Bars")});
    const auto firstPane = f.active(tab);
    auto* first = f.give(firstPane, f.declaring({120, 100}));
    const auto secondPane = manager.splitPane(tab, firstPane, Placement::Right);
    QVERIFY(!secondPane.isNull());
    auto* second = f.give(secondPane, f.declaring({90, 80}));
    QPointer<QQuickItem> top = new QQuickItem, bottom = new QQuickItem;
    top->setImplicitWidth(300); top->setImplicitHeight(24);
    bottom->setImplicitWidth(200); bottom->setImplicitHeight(17);
    QVERIFY(f.workspace->setPaneBar(firstPane, top, true));
    QVERIFY(f.workspace->setPaneBar(firstPane, bottom, false));
    QVERIFY(manager.focusPane(tab, firstPane));
    auto* view = f.show(window); QVERIFY(view);
    const int separator = f.separator();
    auto* page = f.page(view, tab); QVERIFY(page);
    QTRY_COMPARE(page->minimumSize(), QSize(300, 100 + 24 + 17));
    QVERIFY(manager.setTabTopBarSharing(tab, PaneBarSharing::PerPane));
    QVERIFY(manager.setTabBottomBarSharing(tab, PaneBarSharing::PerPane));
    QTRY_COMPARE(page->minimumSize(), QSize(300 + separator + 90, 100 + 24 + 17));
    shrink(view);
    verifyFits(view, {{first, {120, 100}}, {second, {90, 80}}});
    // Per pane, the bars sit in the first pane's column, beside the second.
    const auto column = area(first->parentItem());
    QVERIFY(column.contains(area(top)) && column.contains(area(bottom)));
    QVERIFY(!area(top).intersects(area(second)));
    top->setImplicitWidth(420);
    QTRY_COMPARE(page->minimumSize().width(), 420 + separator + 90);
    QTRY_VERIFY(view->minimumWidth() >= 420 + separator + 90);
    const int perPane = view->minimumWidth();
    QVERIFY(manager.setTabTopBarSharing(tab, PaneBarSharing::Shared));
    QVERIFY(manager.setTabBottomBarSharing(tab, PaneBarSharing::Shared));
    QTRY_COMPARE(page->minimumSize(), QSize(420, 100 + 24 + 17));
    QTRY_VERIFY(view->minimumWidth() < perPane);
    shrink(view);
    verifyFits(view, {{first, {120, 100}}, {second, {90, 80}}});
    // Shared, they span the page above and below both panes.
    QTRY_VERIFY(area(top).bottom() <= area(second).top() && area(bottom).top() >= area(second).bottom());
}

void PaneMinimumTest::initialPlacementDoesNotLowerContentMinimum()
{
    Fixture f(engine_);
    auto& manager = *f.manager;
    const QSize minimum(QGuiApplication::primaryScreen()->availableGeometry().width() + 80, 160);
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("Oversized content")});
    auto* content = f.give(f.active(tab), f.declaring(minimum));
    auto* view = f.show(window); QVERIFY(view);
    QVERIFY(view->minimumWidth() >= minimum.width());
    QVERIFY(view->width() >= minimum.width());
    verifyFits(view, {{content, minimum}});
    shrink(view);
    QVERIFY(view->width() >= minimum.width());
    verifyFits(view, {{content, minimum}});
    QCOMPARE(f.workspace->content(f.active(tab)), content);
}

// Content resized when a policy change lays the page out again may release
// the workspace and its manager; the content then goes with them.
void PaneMinimumTest::contentResizedByTheLayoutMayReleaseTheWorkspace()
{
    Fixture f(engine_);
    auto& manager = *f.manager;
    const auto window = manager.createWindow();
    const auto tab = manager.addTab(window, {QStringLiteral("Resize lifetime")});
    const auto pane = f.active(tab);
    QPointer<QQuickItem> content = f.give(pane, f.declaring({120, 100}));
    const auto split = manager.splitPane(tab, pane, Placement::Right);
    QVERIFY(!split.isNull());
    f.give(split, f.declaring({90, 80}));
    auto* top = new QQuickItem;
    top->setImplicitWidth(300); top->setImplicitHeight(24);
    QVERIFY(f.workspace->setPaneBar(pane, top, true));
    QVERIFY(manager.focusPane(tab, pane));
    QPointer<QQuickWindow> view = f.show(window); QVERIFY(view);
    shrink(view);
    bool released = false;
    connect(content, &QQuickItem::heightChanged, this, [&] {
        if (std::exchange(released, true)) return;
        f.workspace.reset();
        f.manager.reset();
    });
    QVERIFY(manager.setTabTopBarSharing(tab, PaneBarSharing::PerPane));
    QTRY_VERIFY(released);
    QVERIFY(!f.workspace && !f.manager);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!view && !content);
}

WINDOW_SYSTEM_TEST_MAIN(PaneMinimumTest, "pane-minimum", Gui)
#include "pane_minimum_test.moc"
