// SPDX-License-Identifier: MIT
// A Quick toolbar host in a window of its own, set up as a window sets it
// up, for the toolbar suites.
#pragma once

#include "quick/button_item.hpp"
#include "quick/command_strip_host_item.hpp"
#include "quick/command_strip_item.hpp"
#include "quick/picture_item.hpp"
#include "chrome/strip_constraints.hpp"
#include "chrome/toolbar_description.hpp"

#include <window_system/theme.hpp>
#include <window_system/ui_scale.hpp>
#include <window_system/window_manager.hpp>

#include <QJsonArray>
#include <QJsonObject>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QTest>

namespace quick_toolbar_test {

using namespace window_system;
using quick::ButtonItem;
using quick::CommandStripHostItem;
using quick::CommandStripItem;

inline MenuItemDescription command(const QString& id)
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

inline QJsonArray rowsJson(const QVector<QStringList>& rows)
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

inline const MenuItemDescription* entry(const QVector<MenuItemDescription>& items, const QString& id)
{
    for (const auto& item : items) {
        if (item.id == id) return &item;
        if (const auto* found = entry(item.children, id)) return found;
    }
    return nullptr;
}
// The entry would point into a temporary.
const MenuItemDescription* entry(QVector<MenuItemDescription>&&, const QString&) = delete;

inline quick::CommandStripHostItem* toolbarsOf(QQuickWindow* view)
{
    return view->contentItem()->findChild<quick::CommandStripHostItem*>();
}

inline quick::CommandStripItem* stripItem(QQuickWindow* view, const QString& id)
{
    for (auto* item : view->contentItem()->findChildren<quick::CommandStripItem*>())
        if (item->property("stripId").toString() == id) return item;
    return nullptr;
}

// A window's record in a saved layout, and the layout with its strips replaced.
inline QJsonObject windowRecord(const QJsonObject& snapshot, WindowId window)
{
    for (const auto& value : snapshot.value("windows").toArray())
        if (value.toObject().value("id").toString() == window.toString(QUuid::WithoutBraces)) return value.toObject();
    return {};
}

inline QJsonObject withStrips(QJsonObject snapshot, WindowId window, const QJsonObject& strips)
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

} // namespace quick_toolbar_test
