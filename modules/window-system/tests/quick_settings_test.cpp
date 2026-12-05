// SPDX-License-Identifier: MIT
// Phase 10.4h: the Quick settings page from presentation-free descriptions,
// and the controls the shortcuts page needs. Dimensions: control kind (check
// box, drop-down, whole and decimal number with unit, text, slider with
// number, JSON text with apply button, key recorder, list, button, text
// area), edited here or elsewhere,
// search, opening an open page again, shortcuts while recording keys,
// binding conflicts, arguments, external edits and removing bindings.
#include "quick/settings_page_model.hpp"
#include "quick/qml_scene_component.hpp"
#include "quick/settings_style.hpp"
#include "settings/setting_description.hpp"
#include "style/tab_appearance_p.hpp"
#include "quick_menu_test_support.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "quick/tab_bar_item.hpp"
#include "translation_checks.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system/localization.hpp>
#include <window_system/interface_appearance.hpp>
#include <window_system/ui_scale.hpp>
#include <QAccessible>
#include <QElapsedTimer>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QWheelEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSignalSpy>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <algorithm>
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

namespace {
QPoint centre(const QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); }
// Scrolls the settings list so the control is shown, as a user would.
void scrollTo(QQuickItem* page, QQuickItem* control)
{
    auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
    auto* content = rows->property("contentItem").value<QQuickItem*>();
    const qreal top = control->mapToItem(content, QPointF()).y() - 40;
    const qreal end = rows->property("contentHeight").toReal() - rows->height();
    rows->setProperty("contentY", std::clamp(top, 0.0, std::max(0.0, end)));
}
// Form controls on their own, from QML given here.
std::unique_ptr<QQuickItem> createControls(quick::SettingsStyle& style, const QByteArray& body)
{
    QQmlComponent component(quick::sceneComponent(quick::SceneComponent::SettingsPage).engine());
    component.setData("import QtQuick\nimport WindowSystem.Internal\nColumn {\n"
                      "    id: root\n    required property SettingsStyle style\n    spacing: 8\n" + body + "\n}\n", QUrl());
    std::unique_ptr<QQuickItem> item(qobject_cast<QQuickItem*>(
        component.createWithInitialProperties({{"style", QVariant::fromValue(&style)}})));
    if (!item) qWarning() << component.errorString();
    return item;
}
void typeInto(QQuickWindow* window, QQuickItem* field, const QString& text)
{
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre(field));
    QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
    for (const auto letter : text) QTest::keyClick(window, letter.toLatin1());
    QTest::keyClick(window, Qt::Key_Return);
}

// Every setting the built-in page shows.
QSet<QString> allSettingKeys()
{
    return {"window.inputMethodScope", "window.newTabPosition", "window.dragOutsideKind", "window.closeEmptyWorkbench", "window.revealDuringDrag", "window.revealDelayMs",
            "window.zenFullscreenMode", "window.hideToolbarOptionsWhenLocked", "window.captionButtonOrder", "window.visibility.toolbars", "window.visibility.statusBar",
            "window.visibility.tabBars", "window.visibility.sideBars", "window.hideSingleTabWorkbench", "window.hideSingleTabFloating",
            "tabs.centralPlacement", "tabs.pinnedPlacement", "tabs.multiline", "tabs.showAllRows", "tabs.stickyMultiline", "tabs.stickyShowAllRows", "tabs.rowExpansion", "tabs.wheelExpandRows", "tabs.verticalTabWidth", "tabs.showGroupNames", "tabs.showIcons", "tabs.showNewTabButton", "tabs.showNumbers", "tabs.showSidebarIcons", "tabs.showSidebarNumbers", "tabs.clipTitles", "tabs.maximumTitleWidth", "tabs.clipSidebarTitles", "tabs.maximumSidebarTitleWidth", "tabs.colors", "tabs.stickySizing", "tabs.shrinkStickyTitleWidth", "tabs.stickyTabsOnSeparateRow", "tabs.preventStickyClose"};
}

quick::SettingsPageModel* pageModel(QQuickItem* page) { return page->property("page").value<quick::SettingsPageModel*>(); }

// A setting's entry on the page: its index, kind, choices and range.
QVariantMap settingEntry(quick::SettingsPageModel* model, const QString& id)
{
    for (const auto& value : model->entries())
        if (const auto entry = value.toMap(); entry.value("type") == QStringLiteral("setting") && entry.value("id") == id) return entry;
    return {};
}

// The number field of a number or slider control.
QQuickItem* numberField(QQuickItem* control)
{
    if (control->property("displayText").isValid()) return control;
    for (auto* child : control->childItems()) if (child->property("displayText").isValid()) return child;
    return nullptr;
}

// The value a setting's control shows.
QVariant shownValue(QQuickItem* control, const QString& kind)
{
    if (kind == QStringLiteral("toggle")) return control->property("checked");
    if (kind == QStringLiteral("choice")) return control->property("currentValue");
    auto* field = numberField(control);
    return field ? field->property("number") : QVariant();
}

// A workbench, with tabs of the host's content, whose settings page opens.
// The host's factory counts what it makes: the built-in pages are never its.
struct SettingsFixture {
    std::unique_ptr<WindowManager> manager = std::make_unique<WindowManager>();
    std::unique_ptr<QuickWorkspace> workspace = std::make_unique<QuickWorkspace>(*manager);
    WindowId window;
    int creations = 0;

    explicit SettingsFixture(QSize size = QSize(1000, 900), int tabs = 1)
    {
        workspace->setContentFactory([this](const TabOptions&, PaneId) { ++creations; return new QQuickItem; });
        window = manager->createWindow(WindowKind::Workbench, {QStringLiteral("Main"), size});
        for (int index = 0; index < tabs; ++index) manager->addTab(window, {QStringLiteral("Content %1").arg(index)});
    }
    ~SettingsFixture() { workspace.reset(); }
    // Opens the page and returns it once it is laid out in an active window.
    QQuickItem* open()
    {
        manager->showSettings(window);
        auto* shown = page();
        if (!shown) return nullptr;
        shown->window()->requestActivate();
        return QTest::qWaitForWindowActive(shown->window()) ? shown : nullptr;
    }
    QQuickItem* page() const
    {
        QQuickItem* found = nullptr;
        static_cast<void>(QTest::qWaitFor([&] {
            for (const auto& id : manager->model().windows().keys())
                if (auto* view = workspace->window(id))
                    if (auto* item = namedItem(view->contentItem(), QStringLiteral("SettingsPage")); item && item->isVisible() && item->width() > 0) {
                        found = item;
                        return true;
                    }
            return false;
        }));
        return found;
    }
    TabId tab(QQuickItem* page) const { return manager->model().tabForPane(page->property("paneId").toUuid()); }
};

QSet<QString> shownRows(QQuickItem* page)
{
    QSet<QString> result;
    for (const auto& id : allSettingKeys())
        if (auto* row = namedItem(page, QStringLiteral("SettingRow/") + id); row && row->isVisible()) result.insert(id);
    return result;
}
QSet<QString> shownHeadings(QQuickItem* page)
{
    QSet<QString> result;
    for (const auto& value : pageModel(page)->categories()) {
        const auto id = value.toMap().value("id").toString();
        if (namedItem(page, QStringLiteral("SettingsCategoryHeading/") + id)->isVisible()) result.insert(id);
    }
    return result;
}
QSet<QString> shownCategories(QQuickItem* page)
{
    QSet<QString> result;
    for (const auto& value : pageModel(page)->categories())
        if (value.toMap().value("shown").toBool()) result.insert(value.toMap().value("id").toString());
    return result;
}
QQuickItem* categoryRow(QQuickItem* page, int index)
{
    auto* list = namedItem(page, QStringLiteral("SettingsCategories"));
    QQuickItem* row = nullptr;
    QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, index));
    return row;
}
// A mouse wheel turn; Flickable ignores one stamped no later than the last.
void wheel(QQuickWindow* window, QPoint position, int notches)
{
    static QElapsedTimer clock;
    if (!clock.isValid()) clock.start();
    QTest::qWait(20);
    QWheelEvent event(QPointF(position), QPointF(window->mapToGlobal(position)), QPoint(), QPoint(0, 120 * notches),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    event.setTimestamp(quint64(clock.elapsed()) + 1);
    QGuiApplication::sendEvent(window, &event);
}
} // namespace

class QuickSettingsTest final : public QObject {
    Q_OBJECT
private slots:
    void init()
    {
        QTest::failOnWarning(QRegularExpression(".*(Unable to assign|TypeError|ReferenceError|Binding loop).*"));
    }

    void windowSettingsEditTheBehavior()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1000, 900)});
        manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        manager.showSettings(window);
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = namedItem(view->contentItem(), QStringLiteral("SettingsPage"))) && page->isVisible() && page->width() > 0);
        const auto tabs = manager.model().orderedTabs(window).size();
        // Opening it again brings the same page forward.
        manager.showSettings(window);
        QCOMPARE(manager.model().orderedTabs(window).size(), tabs);

        auto* reveal = namedItem(page, QStringLiteral("SettingControl/window.revealDuringDrag"));
        auto* delay = namedItem(page, QStringLiteral("SettingControl/window.revealDelayMs"));
        QVERIFY(reveal && delay);
        scrollTo(page, reveal);
        QTRY_VERIFY(delay->isEnabled() == manager.behavior().revealDuringDrag);
        const bool revealed = manager.behavior().revealDuringDrag;
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(reveal));
        QTRY_COMPARE(manager.behavior().revealDuringDrag, !revealed);
        QTRY_COMPARE(delay->isEnabled(), !revealed);
        if (!delay->isEnabled()) {
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(reveal));
            QTRY_VERIFY(delay->isEnabled());
        }
        // The unit is only shown: the leading number is read.
        typeInto(view, delay, QStringLiteral("800 ms"));
        QTRY_COMPARE(manager.behavior().revealDelayMs, 800);
        QTRY_COMPARE(delay->property("displayText").toString(), QStringLiteral("800 ms"));

        // The drop-down marks the default entry and applies a choice.
        auto* position = namedItem(page, QStringLiteral("SettingControl/window.newTabPosition"));
        QVERIFY(position);
        scrollTo(page, position);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(position));
        QQuickWindow* list = nullptr;
        QTRY_VERIFY((list = popup(view)));
        QVERIFY(QTest::qWaitForWindowExposed(list));
        QQuickItem* start = nullptr;
        bool marked = false;
        QTRY_VERIFY([&] {
            QList<QQuickItem*> items{list->contentItem()};
            while (!items.isEmpty()) {
                auto* item = items.takeFirst();
                const auto text = item->property("text").toString();
                if (text == QStringLiteral("Start of tab group")) start = item;
                if (text == QStringLiteral("Default") && item->isVisible()) marked = true;
                items += item->childItems();
            }
            return start && marked;
        }());
        QTest::mouseClick(list, Qt::LeftButton, Qt::NoModifier, centre(start));
        QTRY_COMPARE(manager.behavior().newTabPosition, NewTabPosition::Beginning);

        // A change made elsewhere reaches the controls.
        auto behavior = manager.behavior();
        behavior.newTabPosition = NewTabPosition::End;
        manager.setBehavior(behavior);
        QTRY_COMPARE(position->property("currentText").toString(), QStringLiteral("End of tab group"));

        // Search keeps the matching settings, their category and its parents,
        // as the Widgets page does.
        auto* search = namedItem(page, QStringLiteral("SettingsSearch"));
        QVERIFY(search);
        typeInto(view, search, QStringLiteral("delay"));
        QTRY_VERIFY(!namedItem(page, QStringLiteral("SettingRow/window.newTabPosition"))->isVisible());
        QVERIFY(namedItem(page, QStringLiteral("SettingRow/window.revealDelayMs"))->isVisible());
        QVERIFY(namedItem(page, QStringLiteral("SettingsCategoryHeading/window/drag"))->isVisible());
        QVERIFY(namedItem(page, QStringLiteral("SettingsCategoryHeading/window"))->isVisible());
        typeInto(view, search, QStringLiteral("window.newTabPosition"));
        QTRY_VERIFY(namedItem(page, QStringLiteral("SettingRow/window.newTabPosition"))->isVisible());
        QVERIFY(!namedItem(page, QStringLiteral("SettingsCategoryHeading/window/drag"))->isVisible());
        QCOMPARE(namedItem(page, QStringLiteral("SettingsResultCount"))->property("text").toString(), QStringLiteral("1 settings"));
    }

    // The input method drop-down takes the keyboard as any drop-down: Home
    // and End pick the first and last value and keep the focus; Tab moves on.
    void dropDownKeysPickTheInputMethodScope()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1000, 900)});
        manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        manager.showSettings(window);
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = namedItem(view->contentItem(), QStringLiteral("SettingsPage"))) && page->isVisible() && page->width() > 0);
        auto* scope = namedItem(page, QStringLiteral("SettingControl/window.inputMethodScope"));
        QVERIFY(scope);
        scrollTo(page, scope);
        scope->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(scope->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_Home);
        QTRY_COMPARE(manager.behavior().inputMethodScope, InputMethodScope::Application);
        QTest::keyClick(view, Qt::Key_End);
        QTRY_COMPARE(manager.behavior().inputMethodScope, InputMethodScope::Pane);
        QVERIFY(scope->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_Tab);
        QTRY_VERIFY(!scope->hasActiveFocus());
    }

    void visibilityEditsFollowTheSettingsPage()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto first = manager.createWindow(WindowKind::Workbench, {QStringLiteral("First"), QSize(1000, 900)});
        manager.addTab(first, {QStringLiteral("Content")});
        const auto second = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Second"), QSize(1000, 900)});
        manager.addTab(second, {QStringLiteral("Other")});
        manager.showSettings(first);
        QTRY_VERIFY(workspace.window(first));
        auto* view = workspace.window(first);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = namedItem(view->contentItem(), QStringLiteral("SettingsPage"))) && page->width() > 0);
        auto* compact = namedItem(page, QStringLiteral("SettingControl/window.hideToolbarOptionsWhenLocked"));
        auto* bars = namedItem(page, QStringLiteral("SettingControl/window.visibility.toolbars"));
        QVERIFY(compact && bars);
        scrollTo(page, compact);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(compact));
        QTRY_VERIFY(manager.behavior().hideToolbarOptionsWhenLocked);
        auto behavior = manager.behavior();
        behavior.hideToolbarOptionsWhenLocked = false;
        manager.setBehavior(behavior);
        QTRY_VERIFY(!compact->property("checked").toBool());
        scrollTo(page, bars);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(bars));
        QTRY_VERIFY(!manager.barVisibility(first).toolbars);
        QVERIFY(manager.barVisibility(second).toolbars);

        const auto pane = page->property("paneId").toUuid();
        const auto tab = manager.model().tabForPane(pane);
        QVERIFY(manager.moveTabToWindow(tab, second));
        auto* target = workspace.window(second);
        QTRY_COMPARE(page->window(), target);
        QTRY_VERIFY(bars->property("checked").toBool());
        target->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(target));
        scrollTo(page, bars);
        QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, centre(bars));
        QTRY_VERIFY(!manager.barVisibility(second).toolbars);
        // A change made through commands or another page reaches this one.
        QVERIFY(manager.setToolbarsVisible(second, true));
        QTRY_VERIFY(bars->property("checked").toBool());
        QVERIFY(!manager.barVisibility(first).toolbars);
        QCOMPARE(workspace.content(pane), page);
    }

    void tabSettingsKeepDependentValues()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1000, 900)});
        manager.addTab(window, {QStringLiteral("Content")});
        manager.showSettings(window);
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = namedItem(view->contentItem(), QStringLiteral("SettingsPage"))) && page->width() > 0);
        auto* clip = namedItem(page, QStringLiteral("SettingControl/tabs.clipTitles"));
        auto* width = namedItem(page, QStringLiteral("SettingControl/tabs.maximumTitleWidth"));
        auto* allRows = namedItem(page, QStringLiteral("SettingControl/tabs.showAllRows"));
        auto* sizing = namedItem(page, QStringLiteral("SettingControl/tabs.stickySizing"));
        auto* shrink = namedItem(page, QStringLiteral("SettingControl/tabs.shrinkStickyTitleWidth"));
        auto* separate = namedItem(page, QStringLiteral("SettingControl/tabs.stickyTabsOnSeparateRow"));
        QVERIFY(clip && width && allRows && sizing && shrink && separate);
        QVERIFY(!width->isEnabled());
        scrollTo(page, clip);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(clip));
        QTRY_VERIFY(manager.tabAppearance().clipTitles);
        QTRY_VERIFY(width->isEnabled());
        scrollTo(page, width);
        QQuickItem* box = nullptr;
        for (auto* child : width->childItems()) if (child->property("displayText").isValid()) box = child;
        QVERIFY(box);
        typeInto(view, box, QStringLiteral("5000"));
        QTRY_COMPARE(manager.tabAppearance().maximumTitleWidth, 5000);
        auto appearance = manager.tabAppearance();
        appearance.clipTitles = false;
        appearance.maximumTitleWidth = 420;
        appearance.multiline = true;
        manager.setTabAppearance(appearance);
        QTRY_VERIFY(!width->isEnabled());
        QTRY_COMPARE(box->property("displayText").toString(), QStringLiteral("420 px"));
        QTRY_VERIFY(allRows->isEnabled());
        QVERIFY(!shrink->isEnabled());

        scrollTo(page, sizing);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(sizing));
        QQuickWindow* choices = nullptr;
        QTRY_VERIFY((choices = popup(view)));
        QVERIFY(QTest::qWaitForWindowExposed(choices));
        QQuickItem* shrinkChoice = nullptr;
        QTRY_VERIFY([&] {
            QList<QQuickItem*> items{choices->contentItem()};
            while (!items.isEmpty()) {
                auto* item = items.takeFirst();
                if (item->property("text").toString() == QStringLiteral("Shrink: the start of the title")) shrinkChoice = item;
                items += item->childItems();
            }
            return shrinkChoice;
        }());
        QTest::mouseClick(choices, Qt::LeftButton, Qt::NoModifier, centre(shrinkChoice));
        QTRY_COMPARE(manager.tabAppearance().stickySizing, StickyTabSizing::Shrink);
        QTRY_VERIFY(shrink->isEnabled());
        scrollTo(page, separate);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(separate));
        QTRY_VERIFY(manager.tabAppearance().stickyTabsOnSeparateRow);
        appearance = manager.tabAppearance();
        appearance.stickySizing = StickyTabSizing::Compact;
        appearance.centralPlacement = appearance.pinnedPlacement = TabBarPlacement::Right;
        manager.setTabAppearance(appearance);
        QTRY_VERIFY(!allRows->isEnabled());
        QTRY_VERIFY(!shrink->isEnabled());
        QTRY_COMPARE(sizing->property("currentText").toString(), QStringLiteral("Compact: icon or first letter only"));
        QVERIFY(manager.tabAppearance().multiline);
        QCOMPARE(manager.tabAppearance().maximumTitleWidth, 420);
    }

    void dependentControlsFollowOnlyTheirOwnSwitches_data()
    {
        QTest::addColumn<QString>("setting"); QTest::addColumn<QJsonObject>("appearance"); QTest::addColumn<bool>("enabled");
        const auto row = [](const char* name, const char* setting, const QJsonObject& appearance, bool enabled) {
            QTest::newRow(name) << QString::fromLatin1(setting) << appearance << enabled;
        };
        const auto* wheel = "tabs.wheelExpandRows";
        row("wheel-one-row", wheel, {{"multiline", false}}, false);
        row("wheel-all-rows-shown", wheel, {{"multiline", true}, {"showAllRows", true}}, false);
        row("wheel-rows-folded", wheel, {{"multiline", true}, {"showAllRows", false}}, true);
        row("wheel-sticky-rows-folded", wheel, {{"multiline", false}, {"stickyTabsOnSeparateRow", true},
            {"stickyMultiline", true}, {"stickyShowAllRows", false}}, true);
        row("wheel-vertical-bars", wheel, {{"multiline", true}, {"showAllRows", false},
            {"centralPlacement", "left"}, {"pinnedPlacement", "right"}}, false);
        row("title-width-clipped", "tabs.maximumTitleWidth", {{"clipTitles", true}, {"clipSidebarTitles", false}}, true);
        row("title-width-sidebar-clipped", "tabs.maximumTitleWidth", {{"clipTitles", false}, {"clipSidebarTitles", true}}, false);
        row("sidebar-width-clipped", "tabs.maximumSidebarTitleWidth", {{"clipTitles", false}, {"clipSidebarTitles", true}}, true);
        row("sidebar-width-title-clipped", "tabs.maximumSidebarTitleWidth", {{"clipTitles", true}, {"clipSidebarTitles", false}}, false);
    }
    // A control that applies only with another setting is disabled without
    // it and keeps its value; the neighbouring switch does not enable it.
    // The wheel expands rows only where some rows are folded away.
    void dependentControlsFollowOnlyTheirOwnSwitches()
    {
        QFETCH(QString, setting); QFETCH(QJsonObject, appearance); QFETCH(bool, enabled);
        SettingsFixture f;
        auto json = tabAppearanceToJson(f.manager->tabAppearance());
        json.insert("wheelExpandRows", true);
        json.insert("maximumTitleWidth", 137);
        json.insert("maximumSidebarTitleWidth", 211);
        for (auto it = appearance.begin(); it != appearance.end(); ++it) json.insert(it.key(), it.value());
        TabAppearance next;
        QVERIFY(parseTabAppearance(json, next));
        QVERIFY(f.manager->setTabAppearance(next));
        auto* page = f.open(); QVERIFY(page);
        auto* control = namedItem(page, QStringLiteral("SettingControl/") + setting); QVERIFY(control);
        QCOMPARE(control->isEnabled(), enabled);
        const auto kind = settingEntry(pageModel(page), setting).value("kind").toString();
        const auto kept = json.value(setting.mid(setting.indexOf('.') + 1)).toVariant();
        QCOMPARE(shownValue(control, kind).toString(), kept.toString());
    }

    void everyControlFollowsAChangeMadeElsewhere_data()
    {
        QTest::addColumn<QString>("setting");
        auto ids = allSettingKeys().values();
        std::sort(ids.begin(), ids.end());
        for (const auto& id : std::as_const(ids))
            if (id != QStringLiteral("tabs.colors")) QTest::newRow(qPrintable(id)) << id;
    }
    // A value written elsewhere, as a command or another page does, shows on
    // the setting's control, at both ends of a number's range, and changes
    // no other setting.
    void everyControlFollowsAChangeMadeElsewhere()
    {
        QFETCH(QString, setting);
        SettingsFixture f;
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        const auto entry = settingEntry(model, setting);
        const int index = entry.value("setting").toInt();
        const auto kind = entry.value("kind").toString();
        auto* control = namedItem(page, QStringLiteral("SettingControl/") + setting); QVERIFY(control);
        const auto settings = describeSettings(f.manager.get(), [&] { return f.window; });
        const auto described = std::find_if(settings.cbegin(), settings.cend(), [&](const auto& value) { return value.id == setting; });
        QVERIFY(described != settings.cend());
        const auto current = model->values().at(index);
        QVariantList targets;
        if (kind == QStringLiteral("toggle")) targets = {!current.toBool(), current};
        else if (kind == QStringLiteral("choice")) {
            for (const auto& option : entry.value("choices").toList())
                if (option.toMap().value("value") != current) targets.append(option.toMap().value("value"));
            targets.append(current);
        } else targets = {entry.value("minimum"), entry.value("maximum"), current};
        const auto before = model->values();
        for (const auto& target : std::as_const(targets)) {
            QVERIFY2(described->write(target), qPrintable(target.toString()));
            if (kind == QStringLiteral("toggle") || kind == QStringLiteral("choice"))
                QTRY_COMPARE(shownValue(control, kind).toString(), target.toString());
            else QTRY_COMPARE(shownValue(control, kind).toDouble(), target.toDouble());
            const auto now = model->values();
            for (int other = 0; other < now.size(); ++other)
                QVERIFY2(other == index || now.at(other) == before.at(other), qPrintable(QString::number(other)));
        }
    }

    // The display language is the application's: chosen on one manager's
    // page, the other manager's page shows it at once. It waits for a
    // restart, and no window layout records it.
    void displayLanguageIsSharedAndStaysOutOfTheLayout()
    {
        TranslationManager translations;
        QVERIFY(translations.installLanguage(UiLanguage::SimplifiedChinese));
        SettingsFixture first, second;
        auto* page = first.open(); QVERIFY(page);
        auto* otherPage = second.open(); QVERIFY(otherPage);
        auto* control = namedItem(page, QStringLiteral("SettingControl/workbench.language"));
        auto* other = namedItem(otherPage, QStringLiteral("SettingControl/workbench.language"));
        QVERIFY(control && other);
        QCOMPARE(shownValue(control, QStringLiteral("choice")).toString(), QStringLiteral("zh_CN"));
        QCOMPARE(shownValue(other, QStringLiteral("choice")).toString(), QStringLiteral("zh_CN"));
        const auto choices = settingEntry(pageModel(page), QStringLiteral("workbench.language")).value("choices").toList();
        const auto english = std::find_if(choices.cbegin(), choices.cend(), [](const QVariant& choice) {
            return choice.toMap().value("value") == QStringLiteral("en");
        });
        QVERIFY(english != choices.cend());
        QVERIFY(QMetaObject::invokeMethod(control, "activated", Q_ARG(int, int(english - choices.cbegin()))));
        QTRY_COMPARE(translations.requestedLanguage(), UiLanguage::English);
        QCOMPARE(translations.activeLanguage(), UiLanguage::SimplifiedChinese);
        QVERIFY(translations.restartRequired());
        QTRY_COMPARE(shownValue(other, QStringLiteral("choice")).toString(), QStringLiteral("en"));
        QCOMPARE(shownValue(control, QStringLiteral("choice")).toString(), QStringLiteral("en"));
        const auto layout = first.manager->saveLayout();
        QVERIFY(!QJsonDocument(layout).toJson().contains("workbench.language"));
        QVERIFY(!layout.contains(QStringLiteral("language")));
        QVERIFY(!layout.value(QStringLiteral("behavior")).toObject().contains(QStringLiteral("language")));
    }

    // The font size and zoom have one state: the commands, the page's
    // controls and the controller all show the same values.
    void fontSizeAndZoomShareOneStateWithTheirCommands()
    {
        InterfaceAppearanceController controller;
        SettingsFixture f;
        auto* page = f.open(); QVERIFY(page);
        auto* size = namedItem(page, QStringLiteral("SettingControl/workbench.fontSize"));
        auto* zoom = namedItem(page, QStringLiteral("SettingControl/window.zoomLevel"));
        QVERIFY(size && zoom);
        const auto sizeKind = settingEntry(pageModel(page), QStringLiteral("workbench.fontSize")).value("kind").toString();
        const auto zoomKind = settingEntry(pageModel(page), QStringLiteral("window.zoomLevel")).value("kind").toString();
        const int original = controller.appearance().fontSize;
        QCOMPARE(shownValue(size, sizeKind).toInt(), original);
        QVERIFY(f.manager->execute("workbench.action.increaseInterfaceFontSize", {}, f.window));
        QTRY_COMPARE(shownValue(size, sizeKind).toInt(), original + 1);
        QVERIFY(QMetaObject::invokeMethod(size, "edited", Q_ARG(double, original + 2)));
        QTRY_COMPARE(controller.appearance().fontSize, original + 2);
        QVERIFY(f.manager->execute("workbench.action.zoomIn", {}, f.window));
        QCOMPARE(controller.appearance().zoomLevel, 1);
        QTRY_COMPARE(shownValue(zoom, zoomKind).toDouble(), interfaceScaleForZoom(1) * 100);
        QVERIFY(f.manager->execute("workbench.action.zoomReset", {}, f.window));
        QCOMPARE(interfaceScale(), 1);
        QTRY_COMPARE(shownValue(zoom, zoomKind).toDouble(), 100.0);
        QVERIFY(f.manager->execute("workbench.action.resetInterfaceFontSize", {}, f.window));
        QTRY_COMPARE(shownValue(size, sizeKind).toInt(), original);
        QCOMPARE(controller.appearance().fontSize, original);
    }

    void shortcutKeySearchKeepsCommandsInactive()
    {
        WindowManager manager;
        int executed = 0;
        const QString id = QStringLiteral("test.recorded");
        const QKeySequence keys(QStringLiteral("Ctrl+Alt+F10, Ctrl+Alt+F11"));
        QVERIFY(manager.commands().add({id, QStringLiteral("Recorded"), {}, keys, {},
            [&executed](const CommandContext&) { ++executed; return true; }}));
        QVERIFY(manager.commands().add({QStringLiteral("test.otherModifiers"), QStringLiteral("Other modifiers"), {},
            QKeySequence(QStringLiteral("Ctrl+Alt+Shift+F10")), {}, [&executed](const CommandContext&) { ++executed; return true; }}));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1000, 900)});
        manager.addTab(window, {QStringLiteral("Content")});
        QVERIFY(manager.execute(QStringLiteral("preferences.openKeyboardShortcuts"), {}, window));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = namedItem(view->contentItem(), QStringLiteral("ShortcutsPage"))) && page->width() > 0);
        auto* search = namedItem(page, QStringLiteral("ShortcutSearch"));
        auto* record = namedItem(page, QStringLiteral("RecordShortcutSearch"));
        auto* capture = namedItem(page, QStringLiteral("ShortcutSearchCapture"));
        auto* commands = namedItem(page, QStringLiteral("ShortcutCommands"));
        QVERIFY(search && record && capture && commands);
        QTRY_VERIFY(search->hasActiveFocus());
        typeInto(view, search, id);
        QTRY_COMPARE(commands->property("count").toInt(), 1);
        QCOMPARE(commands->property("rows").toList().first().toMap().value("id").toString(), id);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(record));
        QTRY_VERIFY(capture->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_F10, Qt::ControlModifier | Qt::AltModifier);
        QTest::keyClick(view, Qt::Key_F11, Qt::ControlModifier | Qt::AltModifier);
        QTRY_COMPARE(commands->property("count").toInt(), 1);
        QCOMPARE(commands->property("rows").toList().first().toMap().value("id").toString(), id);
        QCOMPARE(executed, 0);
        QCOMPARE(manager.commands().bindings(id).first().sequence, keys);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(record));
        QTRY_VERIFY(!capture->isVisible());
        QTRY_VERIFY(search->hasActiveFocus());
    }

    void shortcutBindingsValidateAndPreserveDrafts()
    {
        WindowManager manager;
        const QString id = QStringLiteral("test.editable");
        QVERIFY(manager.commands().add({id, QStringLiteral("Editable"), {}, {}, {}, [](const CommandContext&) { return true; }}));
        QVERIFY(manager.commands().add({QStringLiteral("test.conflict"), QStringLiteral("Conflict"), {},
            QKeySequence(QStringLiteral("Ctrl+Alt+F12")), {}, [](const CommandContext&) { return true; }}));
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1000, 900)});
        manager.addTab(window, {QStringLiteral("Content")});
        QVERIFY(manager.execute(QStringLiteral("preferences.openKeyboardShortcuts"), {}, window));
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = namedItem(view->contentItem(), QStringLiteral("ShortcutsPage"))) && page->width() > 0);
        auto* search = namedItem(page, QStringLiteral("ShortcutSearch"));
        auto* add = namedItem(page, QStringLiteral("AddShortcut"));
        auto* apply = namedItem(page, QStringLiteral("ApplyShortcut"));
        auto* remove = namedItem(page, QStringLiteral("ClearShortcut"));
        auto* capture = namedItem(page, QStringLiteral("ShortcutCapture"));
        auto* arguments = namedItem(page, QStringLiteral("ShortcutArguments"));
        QVERIFY(search && add && apply && remove && capture && arguments);
        typeInto(view, search, id);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(add));
        QTRY_VERIFY(capture->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_F10, Qt::ControlModifier | Qt::AltModifier);
        auto* editor = arguments->property("editor").value<QQuickItem*>();
        QVERIFY(editor);
        typeInto(view, editor, QStringLiteral("{"));
        QTRY_VERIFY(!apply->isEnabled());
        typeInto(view, editor, QStringLiteral("{\"value\":2}"));
        QTRY_VERIFY(apply->isEnabled());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(apply));
        QTRY_COMPARE(manager.commands().bindings(id).size(), 1);
        QCOMPARE(manager.commands().bindings(id).first().args.value("value").toInt(), 2);

        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(add));
        QTest::keyClick(view, Qt::Key_F12, Qt::ControlModifier | Qt::AltModifier);
        QTRY_VERIFY(!apply->isEnabled());
        QCOMPARE(manager.commands().bindings(id).size(), 1);
        // Reselect the command and edit the existing binding. An external
        // change preserves the draft and blocks overwriting that binding.
        typeInto(view, search, id);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(capture));
        QTest::keyClick(view, Qt::Key_F11, Qt::ControlModifier | Qt::AltModifier);
        QVERIFY(manager.commands().setShortcut(id, QKeySequence(QStringLiteral("Ctrl+Alt+F9"))));
        QTRY_COMPARE(capture->property("sequence").toString(), QStringLiteral("Ctrl+Alt+F11"));
        QTRY_VERIFY(!apply->isEnabled() && !remove->isEnabled());
        typeInto(view, search, QStringLiteral("test."));
        typeInto(view, search, id);
        QTRY_COMPARE(capture->property("sequence").toString(), QStringLiteral("Ctrl+Alt+F9"));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(remove));
        QTRY_VERIFY(manager.commands().bindings(id).isEmpty());
    }

    // Text, decimal and slider controls, from descriptions made up here.
    void textDecimalAndSliderControls()
    {
        QString text = QStringLiteral("first");
        double scale = 120;
        int width = 160;
        QVector<SettingDescription> settings;
        SettingDescription field{QStringLiteral("test"), QStringLiteral("test.text"), QStringLiteral("Text"), {}, SettingDescription::Kind::Text};
        field.read = [&] { return text; };
        field.write = [&](const QVariant& value) { text = value.toString(); return true; };
        settings.append(field);
        SettingDescription real{QStringLiteral("test"), QStringLiteral("test.real"), QStringLiteral("Real"), {}, SettingDescription::Kind::Real};
        real.minimum = 50; real.maximum = 300; real.step = 10; real.decimals = 1; real.suffix = QStringLiteral(" %");
        real.read = [&] { return scale; };
        real.write = [&](const QVariant& value) { scale = value.toDouble(); return true; };
        settings.append(real);
        SettingDescription slider{QStringLiteral("test"), QStringLiteral("test.slider"), QStringLiteral("Slider"), {}, SettingDescription::Kind::IntegerSlider};
        slider.minimum = 0; slider.maximum = 1000000; slider.sliderMaximum = 1000; slider.suffix = QStringLiteral(" px");
        slider.read = [&] { return width; };
        slider.write = [&](const QVariant& value) { width = value.toInt(); return true; };
        settings.append(slider);
        auto* model = new quick::SettingsPageModel({{QStringLiteral("test"), QStringLiteral("Test")}}, settings, defaultTheme());
        std::unique_ptr<QQuickItem> page(qobject_cast<QQuickItem*>(
            quick::sceneComponent(quick::SceneComponent::SettingsPage).createWithInitialProperties({{"page", QVariant::fromValue(model)}})));
        QVERIFY(page);
        model->setParent(page.get());
        QQuickWindow window;
        window.resize(900, 700);
        page->setParentItem(window.contentItem());
        page->setSize(window.size());
        window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));

        auto* textField = namedItem(page.get(), QStringLiteral("SettingControl/test.text"));
        QVERIFY(textField);
        QCOMPARE(textField->property("text").toString(), QStringLiteral("first"));
        // Focusing the field keeps its text.
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centre(textField));
        QTRY_VERIFY(textField->hasActiveFocus());
        QCOMPARE(textField->property("text").toString(), QStringLiteral("first"));
        typeInto(&window, textField, QStringLiteral("second"));
        QTRY_COMPARE(text, QStringLiteral("second"));

        auto* realBox = namedItem(page.get(), QStringLiteral("SettingControl/test.real"));
        QVERIFY(realBox);
        QCOMPARE(realBox->property("displayText").toString(), QStringLiteral("120.0 %"));
        typeInto(&window, realBox, QStringLiteral("144"));
        QTRY_COMPARE(scale, 144.0);

        // The number box takes the whole range; the slider keeps a value
        // beyond its own and changes it only when moved.
        auto* sliderRow = namedItem(page.get(), QStringLiteral("SettingControl/test.slider"));
        QVERIFY(sliderRow);
        width = 5000;
        model->refresh();
        QQuickItem* box = nullptr;
        for (auto* child : sliderRow->childItems()) if (child->property("displayText").isValid()) box = child;
        QVERIFY(box);
        QTRY_COMPARE(box->property("displayText").toString(), QStringLiteral("5000 px"));
        QCOMPARE(width, 5000);
        auto* bar = sliderRow->childItems().first();
        bar->forceActiveFocus();
        QTest::keyClick(&window, Qt::Key_Left);
        QTRY_COMPARE(width, 999);
    }

    // The tab color list is JSON applied with a button, as on the Widgets
    // page: edited text stays until applied, an invalid text is reported and
    // changes nothing, an applied one shows as saved.
    void tabColorsApplyEditedJson()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(1000, 900)});
        manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        manager.showSettings(window);
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = namedItem(view->contentItem(), QStringLiteral("SettingsPage"))) && page->width() > 0);
        auto* text = namedItem(page, QStringLiteral("SettingJson/tabs.colors"));
        auto* apply = namedItem(page, QStringLiteral("SettingApply/tabs.colors"));
        auto* message = namedItem(page, QStringLiteral("SettingMessage/tabs.colors"));
        QVERIFY(text && apply && message);
        QCOMPARE(text->property("text").toString(), tabColorsText(manager.tabAppearance()));
        scrollTo(page, apply);

        const auto original = manager.tabAppearance();
        auto* editor = text->property("editor").value<QQuickItem*>();
        // The text is taller than the box; click its visible part.
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(text));
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(view, 'x');
        QCOMPARE(text->property("text").toString(), QStringLiteral("x"));
        // A change made elsewhere leaves the edited text.
        auto other = original;
        other.colors.first().name = QStringLiteral("Elsewhere");
        other.showNumbers = !original.showNumbers;
        QVERIFY(manager.setTabAppearance(other));
        QCOMPARE(text->property("text").toString(), QStringLiteral("x"));
        scrollTo(page, apply);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(apply));
        QTRY_VERIFY(message->isVisible());
        QCOMPARE(message->property("text").toString(), QStringLiteral("Color list unchanged: enter a valid JSON array."));
        QCOMPARE(manager.tabAppearance(), other);

        // The applied list replaces the colors and only them.
        auto local = original;
        local.colors = {original.colors.first()};
        local.colors.first().id = QStringLiteral("local");
        local.colors.first().name = QStringLiteral("Renamed");
        text->setProperty("text", tabColorsText(local));
        scrollTo(page, apply);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(apply));
        QTRY_VERIFY(manager.tabColorPreset(QStringLiteral("local")));
        QCOMPARE(manager.tabAppearance().colors.size(), 1);
        QCOMPARE(manager.tabAppearance().colors.first().name, QStringLiteral("Renamed"));
        QVERIFY(!manager.tabColorPreset(original.colors.first().id));
        QCOMPARE(manager.tabAppearance().showNumbers, other.showNumbers);
        QCOMPARE(message->property("text").toString(), QStringLiteral("Color list applied."));
        // Unedited again, it follows changes made elsewhere.
        QVERIFY(manager.setTabAppearance(original));
        QTRY_COMPARE(text->property("text").toString(), tabColorsText(original));
    }

    // While the recorder has the focus, keys bound to commands are recorded
    // and run nothing; elsewhere they run their command.
    void keyRecorderKeepsBoundKeys()
    {
        WindowManager manager;
        QuickWorkspace workspace(manager);
        workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
        const auto window = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Main"), QSize(800, 600)});
        manager.addTab(window, {QStringLiteral("Content")});
        QTRY_VERIFY(workspace.window(window));
        auto* view = workspace.window(window);
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        int runs = 0;
        QVERIFY(manager.commands().add({"test.run", "Run", "Test", {}, {}, [&runs](const CommandContext&) { ++runs; return true; }}));
        QVERIFY(manager.commands().setBindings("test.run", {{QKeySequence(QStringLiteral("Ctrl+K, A")), {}}}));
        QTest::keyClick(view, Qt::Key_K, Qt::ControlModifier);
        QTest::keyClick(view, Qt::Key_A);
        QTRY_COMPARE(runs, 1);

        quick::SettingsStyle style(manager.interfaceTheme());
        auto controls = createControls(style, R"(SettingKeySequenceField { objectName: "keys"; style: root.style; placeholderText: "Press keys" })");
        QVERIFY(controls);
        controls->setParentItem(view->contentItem());
        controls->setZ(100);
        auto* keys = namedItem(controls.get(), QStringLiteral("keys"));
        QVERIFY(keys);
        QSignalSpy edits(keys, SIGNAL(edited()));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(keys));
        QTRY_VERIFY(keys->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_K, Qt::ControlModifier);
        QTest::keyClick(view, Qt::Key_A);
        QTest::keyClick(view, Qt::Key_B);
        QCOMPARE(runs, 1);
        QCOMPARE(keys->property("sequence").toString(), QStringLiteral("Ctrl+K, A, B"));
        QCOMPARE(edits.count(), 3);
        // The fourth stroke ends the sequence; Backspace then clears it and
        // the next stroke starts anew.
        QTest::keyClick(view, Qt::Key_D);
        QCOMPARE(keys->property("sequence").toString(), QStringLiteral("Ctrl+K, A, B, D"));
        QTest::keyClick(view, Qt::Key_Backspace);
        QCOMPARE(keys->property("sequence").toString(), QString());
        QTest::keyClick(view, Qt::Key_E);
        QCOMPARE(keys->property("sequence").toString(), QStringLiteral("E"));
        QCOMPARE(runs, 1);
    }

    void listButtonAndTextArea()
    {
        quick::SettingsStyle style(defaultTheme());
        auto controls = createControls(style, R"(
            property int activated: -1
            SettingTable {
                objectName: "table"; style: root.style; width: 400; height: 160
                columns: [{title: "Command", role: "title"}, {title: "Shortcut", role: "keys", fit: true}]
                rows: [{title: "Open", keys: "Ctrl+O"}, {title: "Close", keys: "Ctrl+Shift+Alt+W"}, {title: "Save", keys: ""}]
                onActivated: (index) => root.activated = index
            }
            SettingButton { objectName: "button"; style: root.style; text: "Record keys"; checkable: true }
            SettingTextArea { objectName: "area"; style: root.style; width: 300; placeholderText: "Arguments" })");
        QVERIFY(controls);
        QQuickWindow window;
        window.resize(500, 400);
        controls->setParentItem(window.contentItem());
        window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));

        auto* table = namedItem(controls.get(), QStringLiteral("table"));
        auto* rows = namedItem(table, QStringLiteral("SettingTableRows"));
        QVERIFY(table && rows);
        QTRY_COMPARE(table->property("count").toInt(), 3);
        // The fit column is as wide as its widest text; the other takes the rest.
        const auto widths = table->property("widths").toList();
        QFontMetricsF metrics(style.font());
        QVERIFY(widths.at(1).toReal() >= metrics.horizontalAdvance(QStringLiteral("Ctrl+Shift+Alt+W")));
        QCOMPARE(widths.at(0).toReal() + widths.at(1).toReal(), table->width() - 2 * style.unit());
        const qreal rowHeight = table->property("rowHeight").toReal();
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, rows->mapToScene(QPointF(20, rowHeight * 1.5)).toPoint());
        QTRY_COMPARE(table->property("currentIndex").toInt(), 1);
        QVERIFY(rows->hasActiveFocus());
        QTest::keyClick(&window, Qt::Key_Down);
        QCOMPARE(table->property("currentIndex").toInt(), 2);
        QTest::keyClick(&window, Qt::Key_Return);
        QCOMPARE(controls->property("activated").toInt(), 2);

        auto* button = namedItem(controls.get(), QStringLiteral("button"));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centre(button));
        QTRY_VERIFY(button->property("checked").toBool());

        auto* area = namedItem(controls.get(), QStringLiteral("area"));
        auto* editor = area->property("editor").value<QQuickItem*>();
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centre(editor));
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::keyClick(&window, '{');
        QTest::keyClick(&window, '}');
        QCOMPARE(area->property("text").toString(), QStringLiteral("{}"));
    }

    // As the Widgets controls: Space toggles a check box, a number box's up
    // arrow adds one step, and a drop-down opens and closes its list, whose
    // rows read their labels and the default row says so.
    void formControlsAnswerKeysArrowsAndTheirList()
    {
        quick::SettingsStyle style(defaultTheme());
        auto controls = createControls(style, R"(
            SettingCheckBox { objectName: "check"; style: root.style; text: "Reveal target" }
            SettingSpinBox { objectName: "spin"; style: root.style; minimum: 200; maximum: 2000; step: 100; number: 500 }
            SettingComboBox {
                objectName: "combo"; style: root.style; width: 200; currentChoice: 0
                model: [{label: "Top", value: 0}, {label: "Bottom", value: 1, isDefault: true}]
            })");
        QVERIFY(controls);
        QQuickWindow window;
        window.resize(400, 300);
        controls->setParentItem(window.contentItem());
        window.show(); window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));

        auto* check = namedItem(controls.get(), QStringLiteral("check"));
        check->forceActiveFocus(Qt::TabFocusReason); QTRY_VERIFY(check->hasActiveFocus());
        QTest::keyClick(&window, Qt::Key_Space); QVERIFY(check->property("checked").toBool());
        QTest::keyClick(&window, Qt::Key_Space); QVERIFY(!check->property("checked").toBool());

        auto* spin = namedItem(controls.get(), QStringLiteral("spin"));
        spin->forceActiveFocus(Qt::TabFocusReason); QTRY_VERIFY(spin->hasActiveFocus());
        auto* up = spin->property("up").value<QObject*>()->property("indicator").value<QQuickItem*>();
        QTRY_VERIFY(up && up->isVisible());
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centre(up));
        QCOMPARE(spin->property("value").toInt(), 600);

        auto* combo = namedItem(controls.get(), QStringLiteral("combo"));
        auto* list = combo->property("popup").value<QObject*>();
        const auto rows = [] {
            QHash<QString, QQuickItem*> found;
            for (auto* candidate : QGuiApplication::topLevelWindows()) {
                auto* shown = qobject_cast<QQuickWindow*>(candidate);
                if (!shown || !shown->isVisible()) continue;
                for (QList<QQuickItem*> items{shown->contentItem()}; !items.isEmpty();) {
                    auto* item = items.takeFirst();
                    if (QByteArray(item->metaObject()->className()).contains("ItemDelegate")) found.insert(item->property("text").toString(), item);
                    items += item->childItems();
                }
            }
            return found;
        };
        const auto description = [](QQuickItem* row) {
            auto* accessible = QAccessible::queryAccessibleInterface(row);
            return accessible ? accessible->text(QAccessible::Description) : QStringLiteral("?");
        };
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centre(combo));
        QTRY_VERIFY(list->property("visible").toBool());
        QTRY_COMPARE(rows().size(), 2);
        QCOMPARE(description(rows().value(QStringLiteral("Bottom"))), style.defaultText());
        QVERIFY(description(rows().value(QStringLiteral("Top"))).isEmpty());
        QVERIFY(QMetaObject::invokeMethod(list, "close"));
        QTRY_VERIFY(!list->property("visible").toBool());
        QTRY_VERIFY(!popup(&window));
        // Without a default, no row says it is one.
        combo->setProperty("model", QVariantList{QVariantMap{{"label", "Top"}, {"value", 0}}, QVariantMap{{"label", "Bottom"}, {"value", 1}}});
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centre(combo));
        QTRY_COMPARE(rows().size(), 2);
        QVERIFY(description(rows().value(QStringLiteral("Bottom"))).isEmpty());
        QVERIFY(QMetaObject::invokeMethod(list, "close"));
        QTRY_VERIFY(!list->property("visible").toBool());
    }

    // A drop-down list wider than its control and with no room below opens
    // above it with the right edges together, as the menus do; with room it
    // opens below with the left edges together. Neither changes the choice.
    void dropDownListsKeepToTheirControl()
    {
        quick::SettingsStyle style(defaultTheme());
        auto controls = createControls(style, R"(
            SettingComboBox {
                objectName: "combo"; style: root.style; width: 80; currentChoice: 0
                model: [{label: "A first choice with a long label", value: 0}, {label: "Second", value: 1},
                        {label: "Third", value: 2}, {label: "Fourth", value: 3}]
            })");
        QVERIFY(controls);
        QQuickWindow window;
        window.setFlags(Qt::Tool | Qt::FramelessWindowHint);
        window.resize(320, 200);
        controls->setParentItem(window.contentItem());
        auto* combo = namedItem(controls.get(), QStringLiteral("combo"));
        auto* list = combo->property("popup").value<QObject*>();
        const auto area = window.screen()->availableGeometry();
        for (const bool corner : {true, false}) {
            if (corner) {
                window.setPosition(area.right() + 1 - window.width(), area.bottom() + 1 - window.height());
                controls->setPosition({230, 170});
            } else {
                window.setPosition(area.topLeft() + QPoint(20, 20));
                controls->setPosition({});
            }
            window.show(); window.requestActivate();
            QVERIFY(QTest::qWaitForWindowActive(&window));
            const QRect trigger(combo->mapToGlobal(QPointF()).toPoint(), combo->size().toSize());
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, centre(combo));
            QTRY_VERIFY(popup(&window));
            auto* shown = popup(&window);
            QVERIFY(QTest::qWaitForWindowExposed(shown));
            QVERIFY(shown->width() > trigger.width());
            const auto expected = corner
                ? QPoint(trigger.right() + 1 - shown->width(), trigger.top() - shown->height())
                : trigger.bottomLeft() + QPoint(0, 1);
            QTRY_COMPARE(shown->position(), expected);
            QVERIFY(area.contains(shown->geometry()));
            QVERIFY(QMetaObject::invokeMethod(list, "close"));
            QTRY_VERIFY(!popup(&window));
            QCOMPARE(combo->property("currentIndex").toInt(), 0);
        }
    }

    // Settings and shortcuts open as one tab each; opening again finds that
    // tab, also once it has moved to a window of its own. The host's factory
    // makes neither page.
    void settingsAndShortcutsOpenAsOneMovableTabEach()
    {
        SettingsFixture f;
        auto& manager = *f.manager;
        const auto tabs = manager.model().tabs().size();
        auto* page = f.open(); QVERIFY(page);
        QCOMPARE(manager.model().tabs().size(), tabs + 1);
        const auto tab = f.tab(page); QVERIFY(!tab.isNull());
        manager.showSettings(f.window);
        QCOMPARE(manager.model().tabs().size(), tabs + 1);
        QCOMPARE(f.page(), page);
        const auto floating = manager.detachTab(tab);
        QVERIFY(!floating.isNull());
        QTRY_VERIFY(f.workspace->window(floating));
        manager.showSettings(f.window);
        QCOMPARE(manager.model().tabs().size(), tabs + 1);
        QTRY_COMPARE(page->window(), f.workspace->window(floating));
        QCOMPARE(manager.context().tab, tab);
        for (int time = 0; time < 2; ++time)
            QVERIFY(manager.execute(QStringLiteral("preferences.openKeyboardShortcuts"), {}, f.window));
        QCOMPARE(manager.model().tabs().size(), tabs + 2);
        QCOMPARE(f.creations, int(tabs));
    }

    // The page holds every setting under its translated categories. Choosing
    // a category filters nothing; a search keeps the matching settings with
    // their categories and those categories' parents, also by a category's
    // name; no match hides them all and clearing the search brings back all.
    void searchKeepsEverySettingAndItsCategories()
    {
        translation_test::ChineseUiCatalog chinese;
        QVERIFY(chinese.install());
        SettingsFixture f;
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        QSet<QString> ids;
        for (const auto& value : model->entries())
            if (value.toMap().value("type") == QStringLiteral("setting")) ids.insert(value.toMap().value("id").toString());
        QCOMPARE(ids, allSettingKeys());
        const QSet<QString> everyCategory{"window", "window/drag", "window/display", "window/tabs", "window/tabs/sticky"};
        QSet<QString> categoryIds;
        for (const auto& value : model->categories()) categoryIds.insert(value.toMap().value("id").toString());
        QCOMPARE(categoryIds, everyCategory);
        QCOMPARE(model->categories().first().toMap().value("title").toString(), QStringLiteral("窗口"));
        QTRY_COMPARE(shownRows(page), allSettingKeys());
        auto* view = page->window();
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(categoryRow(page, 1)));
        QTRY_COMPARE(model->current(), QStringLiteral("window/drag"));
        QCOMPARE(shownRows(page), allSettingKeys());
        auto* search = namedItem(page, QStringLiteral("SettingsSearch"));
        const auto find = [&](const QString& text) { search->setProperty("text", text); };
        find(QStringLiteral("window.revealDelayMs"));
        QTRY_COMPARE(shownRows(page), QSet<QString>{"window.revealDelayMs"});
        QCOMPARE(shownHeadings(page), (QSet<QString>{"window", "window/drag"}));
        QCOMPARE(shownCategories(page), (QSet<QString>{"window", "window/drag"}));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(categoryRow(page, 0)));
        QCOMPARE(shownRows(page), QSet<QString>{"window.revealDelayMs"});
        find(QStringLiteral("tabs.stickySizing"));
        QTRY_COMPARE(shownRows(page), QSet<QString>{"tabs.stickySizing"});
        QCOMPARE(shownHeadings(page), (QSet<QString>{"window", "window/tabs", "window/tabs/sticky"}));
        find(QStringLiteral("window.closeEmptyWorkbench"));
        QTRY_COMPARE(shownRows(page), QSet<QString>{"window.closeEmptyWorkbench"});
        QCOMPARE(shownHeadings(page), QSet<QString>{"window"});
        QCOMPARE(shownCategories(page), QSet<QString>{"window"});
        const auto dragTitle = model->categories().at(1).toMap().value("title").toString();
        find(dragTitle);
        QTRY_VERIFY(shownRows(page).contains(QStringLiteral("window.revealDelayMs")));
        QVERIFY(shownRows(page).contains(QStringLiteral("window.revealDuringDrag")));
        find(QStringLiteral("window.visibility."));
        QTRY_COMPARE(shownRows(page), (QSet<QString>{"window.visibility.toolbars", "window.visibility.statusBar",
                                                     "window.visibility.tabBars", "window.visibility.sideBars"}));
        QCOMPARE(shownHeadings(page), (QSet<QString>{"window", "window/display"}));
        find(QStringLiteral("window.zenFullscreenMode"));
        QTRY_COMPARE(shownRows(page), QSet<QString>{"window.zenFullscreenMode"});
        QCOMPARE(shownHeadings(page), (QSet<QString>{"window", "window/display"}));
        // The view mode and zen are commands: no setting answers to them.
        for (const auto* removed : {"window.zenMode", "window.viewMode"}) {
            find(QString::fromLatin1(removed));
            QTRY_VERIFY(shownRows(page).isEmpty());
            QVERIFY(shownHeadings(page).isEmpty());
        }
        find(QStringLiteral("no-such-setting"));
        QTRY_VERIFY(shownRows(page).isEmpty());
        QVERIFY(shownHeadings(page).isEmpty());
        QVERIFY(shownCategories(page).isEmpty());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(search));
        QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(view, Qt::Key_Backspace);
        QTRY_COMPARE(shownRows(page), allSettingKeys());
        QCOMPARE(shownHeadings(page), everyCategory);
        QCOMPARE(shownCategories(page), everyCategory);
        QCOMPARE(f.page(), page);
    }

    // A category takes the page to its heading; scrolling the page makes the
    // category at the top current, at the end the last one.
    void categoryNavigationFollowsThePage()
    {
        SettingsFixture f(QSize(780, 480));
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        auto* view = page->window();
        auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
        const auto end = [rows] { return rows->property("contentHeight").toReal() - rows->height(); };
        QTRY_VERIFY(end() > 0);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(categoryRow(page, 1)));
        QTRY_VERIFY(rows->property("contentY").toReal() > 0);
        QCOMPARE(model->current(), QStringLiteral("window/drag"));
        QCOMPARE(shownRows(page), allSettingKeys());
        rows->setProperty("contentY", 0);
        QTRY_COMPARE(model->current(), QStringLiteral("window"));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(categoryRow(page, 2)));
        QTRY_COMPARE(model->current(), model->categories().at(2).toMap().value("id").toString());
        rows->setProperty("contentY", end());
        QTRY_COMPARE(model->current(), model->categories().last().toMap().value("id").toString());
    }

    // As a tree view: Left folds a category or goes to its parent,
    // Right unfolds it, Down moves to the next listed category, and the
    // disclosure glyph folds on a click. Folding leaves the settings in place;
    // a folded category's parent marks where the page is.
    void categoryTreeFoldsFromTheKeyboard()
    {
        SettingsFixture f(QSize(780, 480));
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        auto* view = page->window();
        auto* list = namedItem(page, QStringLiteral("SettingsCategories"));
        auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
        QCOMPARE(model->categories().at(1).toMap().value("id"), QVariant(QStringLiteral("window/drag")));
        const auto listed = [&] { auto* row = categoryRow(page, 1); return row && row->isVisible(); };
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(categoryRow(page, 0)));
        QTRY_VERIFY(list->hasActiveFocus());
        QCOMPARE(model->current(), QStringLiteral("window"));
        QVERIFY(listed());
        QTest::keyClick(view, Qt::Key_Left);
        QTRY_VERIFY(!listed());
        QCOMPARE(shownRows(page), allSettingKeys());
        QTest::keyClick(view, Qt::Key_Right);
        QTRY_VERIFY(listed());
        QTest::keyClick(view, Qt::Key_Down);
        QTRY_COMPARE(model->current(), QStringLiteral("window/drag"));
        QVERIFY(categoryRow(page, 1)->property("current").toBool());
        QTest::keyClick(view, Qt::Key_Left);
        QTRY_COMPARE(model->current(), QStringLiteral("window"));
        auto* glyph = namedItem(page, QStringLiteral("SettingsCategoryDisclosure/window"));
        QVERIFY(glyph && glyph->isVisible());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(glyph));
        QTRY_VERIFY(!listed());
        QCOMPARE(model->current(), QStringLiteral("window"));
        QCOMPARE(shownRows(page), allSettingKeys());
        rows->setProperty("contentY", namedItem(page, QStringLiteral("SettingsCategoryHeading/window/drag"))->y());
        QTRY_COMPARE(model->current(), QStringLiteral("window/drag"));
        QVERIFY(categoryRow(page, 0)->property("current").toBool());
    }

    // Each drop-down marks its default, the current value on a fresh
    // manager, instead of naming it in the options.
    void choiceSettingsMarkTheirDefaults()
    {
        SettingsFixture f;
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        int choices = 0;
        for (const auto& value : model->entries()) {
            const auto entry = value.toMap();
            if (entry.value("kind") != QStringLiteral("choice")) continue;
            ++choices;
            int marked = 0;
            for (const auto& option : entry.value("choices").toList()) {
                const auto choice = option.toMap();
                QVERIFY2(!choice.value("label").toString().contains(QStringLiteral("default"), Qt::CaseInsensitive),
                         qPrintable(choice.value("label").toString()));
                if (!choice.value("isDefault").toBool()) continue;
                ++marked;
                QCOMPARE(choice.value("value"), model->values().at(entry.value("setting").toInt()));
            }
            QVERIFY2(marked == 1, qPrintable(entry.value("id").toString()));
        }
        QVERIFY(choices >= 8);
    }

    // Controls write at once and show changes made elsewhere, with the
    // controls that depend on them.
    void controlsWriteAndFollowChangesMadeElsewhere()
    {
        SettingsFixture f;
        auto& manager = *f.manager;
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        const auto control = [&](const char* id) { return namedItem(page, QStringLiteral("SettingControl/") + QLatin1String(id)); };
        const auto pick = [&](const char* id, QVector<Qt::Key> keys) {
            auto* box = control(id);
            scrollTo(page, box);
            box->forceActiveFocus(Qt::TabFocusReason);
            QTRY_VERIFY(box->hasActiveFocus());
            for (const auto key : keys) QTest::keyClick(view, key);
        };
        QSignalSpy changes(&manager, &WindowManager::layoutChanged);
        pick("window.dragOutsideKind", {Qt::Key_End});
        QTRY_COMPARE(manager.behavior().dragOutsideKind, WindowKind::Workbench);
        pick("window.closeEmptyWorkbench", {Qt::Key_End});
        QTRY_VERIFY(manager.behavior().closeEmptyWorkbench);
        pick("window.newTabPosition", {Qt::Key_Home, Qt::Key_Down});
        QTRY_COMPARE(manager.behavior().newTabPosition, NewTabPosition::BeforeActive);
        auto* delay = control("window.revealDelayMs");
        scrollTo(page, delay);
        typeInto(view, delay, QStringLiteral("900"));
        QTRY_COMPARE(manager.behavior().revealDelayMs, 900);
        auto* reveal = control("window.revealDuringDrag");
        scrollTo(page, reveal);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(reveal));
        QTRY_VERIFY(!manager.behavior().revealDuringDrag);
        QTRY_VERIFY(!delay->isEnabled());
        QVERIFY(changes.count() >= 5);
        auto behavior = manager.behavior();
        behavior.dragOutsideKind = WindowKind::Floating;
        behavior.closeEmptyWorkbench = false;
        behavior.revealDuringDrag = true;
        behavior.revealDelayMs = 700;
        behavior.newTabPosition = NewTabPosition::End;
        manager.setBehavior(behavior);
        auto* model = pageModel(page);
        for (const auto* id : {"window.dragOutsideKind", "window.closeEmptyWorkbench", "window.newTabPosition"}) {
            const auto entry = settingEntry(model, QLatin1String(id));
            const auto current = model->values().at(entry.value("setting").toInt());
            QString label;
            for (const auto& option : entry.value("choices").toList())
                if (option.toMap().value("value") == current) label = option.toMap().value("label").toString();
            QTRY_COMPARE(control(id)->property("currentText").toString(), label);
        }
        QTRY_VERIFY(reveal->property("checked").toBool());
        QTRY_COMPARE(delay->property("displayText").toString(), QStringLiteral("700 ms"));
        QVERIFY(delay->isEnabled());
        // The shrunk width shows a change made elsewhere while it cannot be edited.
        auto appearance = manager.tabAppearance();
        appearance.shrinkStickyTitleWidth = 64;
        appearance.stickySizing = StickyTabSizing::Compact;
        QVERIFY(manager.setTabAppearance(appearance));
        auto* shrink = numberField(control("tabs.shrinkStickyTitleWidth"));
        QVERIFY(shrink);
        QTRY_COMPARE(shrink->property("displayText").toString(), QStringLiteral("64 px"));
        QVERIFY(!shrink->isEnabled());
    }

    void numberFieldsKeepFocusWhileTyping_data()
    {
        QTest::addColumn<bool>("floating"); QTest::addColumn<bool>("sidebar");
        QTest::newRow("workbench-regular") << false << false;
        QTest::newRow("workbench-sidebar") << false << true;
        QTest::newRow("floating-regular") << true << false;
        QTest::newRow("floating-sidebar") << true << true;
    }
    // Typing a title width keeps the focus and the search at every key, in a
    // workbench and in a floating window, and applies each number in range
    // as it is typed without rewriting the text; Return shows the unit again,
    // a step applies at once, and a change to another setting keeps the text
    // and cursor.
    void numberFieldsKeepFocusWhileTyping()
    {
        QFETCH(bool, floating); QFETCH(bool, sidebar);
        SettingsFixture f;
        auto& manager = *f.manager;
        auto appearance = manager.tabAppearance();
        appearance.clipTitles = appearance.clipSidebarTitles = true;
        QVERIFY(manager.setTabAppearance(appearance));
        auto* page = f.open(); QVERIFY(page);
        if (floating) {
            const auto window = manager.detachTab(f.tab(page));
            QVERIFY(!window.isNull());
            QTRY_VERIFY(f.workspace->window(window) && page->window() == f.workspace->window(window));
            page->window()->requestActivate();
            QVERIFY(QTest::qWaitForWindowActive(page->window()));
        }
        auto* view = page->window();
        auto* control = namedItem(page, sidebar ? QStringLiteral("SettingControl/tabs.maximumSidebarTitleWidth")
                                                : QStringLiteral("SettingControl/tabs.maximumTitleWidth"));
        auto* field = control ? numberField(control) : nullptr;
        auto* search = namedItem(page, QStringLiteral("SettingsSearch"));
        QVERIFY(field && search);
        const auto width = [&](bool own) {
            return own == sidebar ? manager.tabAppearance().maximumSidebarTitleWidth : manager.tabAppearance().maximumTitleWidth;
        };
        const int other = width(false);
        scrollTo(page, control);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(field));
        QTRY_VERIFY(field->hasActiveFocus());
        const auto query = search->property("text").toString();
        QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
        for (const auto digit : QStringLiteral("1732")) {
            QTest::keyClick(view, digit.toLatin1());
            QCoreApplication::processEvents();
            QVERIFY(field->hasActiveFocus());
            QCOMPARE(search->property("text").toString(), query);
        }
        auto* input = field->property("contentItem").value<QQuickItem*>();
        QVERIFY(input);
        QTRY_COMPARE(width(true), 1732);
        QCOMPARE(input->property("text").toString(), QStringLiteral("1732"));
        QCOMPARE(input->property("cursorPosition").toInt(), 4);
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_VERIFY(input->property("text").toString() != QStringLiteral("1732"));
        QCOMPARE(width(true), 1732);
        QCOMPARE(width(false), other);
        QVERIFY(field->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_Up);
        QTRY_COMPARE(width(true), 1733);
        QVERIFY(field->hasActiveFocus());
        const auto text = input->property("text").toString();
        const int cursor = input->property("cursorPosition").toInt();
        appearance = manager.tabAppearance();
        appearance.showNumbers = !appearance.showNumbers;
        QVERIFY(manager.setTabAppearance(appearance));
        QCoreApplication::processEvents();
        QVERIFY(field->hasActiveFocus());
        QCOMPARE(input->property("text").toString(), text);
        QCOMPARE(input->property("cursorPosition").toInt(), cursor);
        QCOMPARE(search->property("text").toString(), query);
    }

    void titleWidthEditsKeepThePageAndItsPlace_data()
    {
        QTest::addColumn<bool>("sidebar");
        QTest::newRow("regular") << false;
        QTest::newRow("sidebar") << true;
    }
    // Typing, stepping or dragging a title width keeps the same page in its
    // group, does not scroll it, and keeps its tab fully shown in a strip of
    // many tabs whose widths change.
    void titleWidthEditsKeepThePageAndItsPlace()
    {
        QFETCH(bool, sidebar);
        SettingsFixture f(QSize(900, 650), 30);
        auto& manager = *f.manager;
        auto appearance = manager.tabAppearance();
        appearance.clipTitles = appearance.clipSidebarTitles = true;
        QVERIFY(manager.setTabAppearance(appearance));
        QPointer<QQuickItem> page = f.open(); QVERIFY(page);
        auto* view = page->window();
        const auto tab = f.tab(page);
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        auto* control = namedItem(page, sidebar ? QStringLiteral("SettingControl/tabs.maximumSidebarTitleWidth")
                                                : QStringLiteral("SettingControl/tabs.maximumTitleWidth"));
        auto* field = control ? numberField(control) : nullptr;
        QQuickItem* slider = nullptr;
        if (control) for (auto* child : control->childItems()) if (child->property("visualPosition").isValid()) slider = child;
        QVERIFY(field && slider);
        auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
        auto* content = rows->property("contentItem").value<QQuickItem*>();
        rows->setProperty("contentY", control->mapToItem(content, QPointF()).y() - 30);
        const qreal offset = rows->property("contentY").toReal();
        QVERIFY(offset > 0 && offset < rows->property("contentHeight").toReal() - rows->height());
        const auto settingsShown = [&] {
            auto* group = dock->group(manager.model().groupForTab(tab));
            if (!group || group->currentTab() != tab) return false;
            const auto& strip = group->tabBar()->controller();
            const auto shown = strip.tabRect(strip.currentIndex());
            return !shown.isEmpty() && strip.scrollViewport().contains(shown);
        };
        QTRY_VERIFY(settingsShown());
        const auto unchanged = [&](const char* step) {
            QVERIFY2(page && f.page() == page.data(), step);
            QVERIFY2(qFuzzyCompare(rows->property("contentY").toReal(), offset), step);
            QVERIFY2(settingsShown(), step);
        };
        const auto width = [&] {
            return sidebar ? manager.tabAppearance().maximumSidebarTitleWidth : manager.tabAppearance().maximumTitleWidth;
        };
        typeInto(view, field, QStringLiteral("300"));
        QTRY_COMPARE(width(), 300);
        unchanged("typing");
        QTest::keyClick(view, Qt::Key_Up);
        QTRY_COMPARE(width(), 301);
        unchanged("step");
        auto* handle = slider->property("handle").value<QQuickItem*>(); QVERIFY(handle);
        const QPoint start = centre(handle);
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, start);
        int last = width();
        for (const int distance : {20, 60, 120}) {
            QTest::mouseMove(view, start + QPoint(distance, 0));
            QTRY_VERIFY(width() > last);
            last = width();
            QVERIFY(slider->property("pressed").toBool());
            unchanged("dragging");
        }
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, start + QPoint(120, 0));
        QTRY_VERIFY(!slider->property("pressed").toBool());
        unchanged("release");
        QCOMPARE(field->property("value").toInt(), width());
    }

    void newTabPositionKeysSaveAndRestore_data()
    {
        QTest::addColumn<int>("choice"); QTest::addColumn<int>("policy");
        QTest::newRow("after-active-default") << 0 << int(NewTabPosition::AfterActive);
        QTest::newRow("before-active") << 1 << int(NewTabPosition::BeforeActive);
        QTest::newRow("beginning") << 2 << int(NewTabPosition::Beginning);
        QTest::newRow("end") << 3 << int(NewTabPosition::End);
    }
    // The new tab position drop-down, named after its setting, takes each
    // value from the keyboard and leaves the other settings alone; the
    // value is saved and restored, and a change made elsewhere shows
    // without being written back.
    void newTabPositionKeysSaveAndRestore()
    {
        QFETCH(int, choice); QFETCH(int, policy);
        SettingsFixture f;
        auto& manager = *f.manager;
        QCOMPARE(manager.behavior().newTabPosition, NewTabPosition::AfterActive);
        auto behavior = manager.behavior();
        behavior.dragOutsideKind = WindowKind::Workbench; behavior.closeEmptyWorkbench = true;
        behavior.revealDuringDrag = false; behavior.revealDelayMs = 1100;
        manager.setBehavior(behavior);
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        auto* model = pageModel(page);
        const auto entry = settingEntry(model, QStringLiteral("window.newTabPosition"));
        auto* combo = namedItem(page, QStringLiteral("SettingControl/window.newTabPosition")); QVERIFY(combo);
        const QVector<int> ordered{int(NewTabPosition::AfterActive), int(NewTabPosition::BeforeActive),
                                   int(NewTabPosition::Beginning), int(NewTabPosition::End)};
        const auto options = entry.value("choices").toList();
        QCOMPARE(options.size(), ordered.size());
        for (int index = 0; index < ordered.size(); ++index) {
            QCOMPARE(options.at(index).toMap().value("value").toInt(), ordered.at(index));
            QVERIFY(!options.at(index).toMap().value("label").toString().isEmpty());
        }
        auto* accessible = QAccessible::queryAccessibleInterface(combo); QVERIFY(accessible);
        QCOMPARE(accessible->text(QAccessible::Name), entry.value("title").toString());
        scrollTo(page, combo);
        combo->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(combo->hasActiveFocus());
        QSignalSpy changes(&manager, &WindowManager::layoutChanged);
        QTest::keyClick(view, Qt::Key_End);
        QTest::keyClick(view, Qt::Key_Home);
        for (int index = 0; index < choice; ++index) QTest::keyClick(view, Qt::Key_Down);
        QTRY_COMPARE(int(manager.behavior().newTabPosition), policy);
        QTRY_COMPARE(combo->property("currentValue").toInt(), policy);
        QVERIFY(changes.count() >= 2);
        QCOMPARE(manager.behavior().dragOutsideKind, WindowKind::Workbench);
        QVERIFY(manager.behavior().closeEmptyWorkbench); QVERIFY(!manager.behavior().revealDuringDrag);
        QCOMPARE(manager.behavior().revealDelayMs, 1100);
        const auto snapshot = manager.saveLayout();
        {
            WindowManager restored;
            QuickWorkspace workspace(restored);
            workspace.setContentFactory([](const TabOptions&, PaneId) { return new QQuickItem; });
            QVERIFY(restored.restoreLayout(snapshot));
            QCOMPARE(int(restored.behavior().newTabPosition), policy);
            QQuickItem* restoredCombo = nullptr;
            QTRY_VERIFY(workspace.window(f.window)
                && (restoredCombo = namedItem(workspace.window(f.window)->contentItem(), QStringLiteral("SettingControl/window.newTabPosition"))));
            QTRY_COMPARE(restoredCombo->property("currentValue").toInt(), policy);
        }
        changes.clear();
        const auto next = policy == int(NewTabPosition::Beginning) ? NewTabPosition::End : NewTabPosition::Beginning;
        behavior = manager.behavior(); behavior.newTabPosition = next; manager.setBehavior(behavior);
        QTRY_COMPARE(combo->property("currentValue").toInt(), int(next));
        QCoreApplication::processEvents();
        QCOMPARE(manager.behavior().newTabPosition, next);
        QCOMPARE(changes.count(), 1);
        QCOMPARE(manager.behavior().revealDelayMs, 1100);
    }

    void restoredPageShowsTheSavedValues_data()
    {
        QTest::addColumn<bool>("omitted");
        QTest::newRow("saved") << false;
        QTest::newRow("omitted-new-tab-position") << true;
    }
    // A restored layout brings back the built-in page, without the host's
    // factory, with the saved values; an omitted value is its default.
    // Opening the settings again finds that page.
    void restoredPageShowsTheSavedValues()
    {
        QFETCH(bool, omitted);
        WindowManager original;
        const auto window = original.createWindow();
        original.showSettings(window);
        auto behavior = original.behavior();
        behavior.revealDelayMs = 1100;
        behavior.newTabPosition = NewTabPosition::Beginning;
        original.setBehavior(behavior);
        auto snapshot = original.saveLayout();
        if (omitted) {
            auto settings = snapshot.value("behavior").toObject();
            QVERIFY(settings.contains("newTabPosition"));
            settings.remove("newTabPosition");
            snapshot.insert("behavior", settings);
        }
        WindowManager restored;
        QuickWorkspace workspace(restored);
        int creations = 0;
        workspace.setContentFactory([&](const TabOptions&, PaneId) { ++creations; return new QQuickItem; });
        QVERIFY(restored.restoreLayout(snapshot));
        QQuickItem* page = nullptr;
        QTRY_VERIFY(workspace.window(window) && (page = namedItem(workspace.window(window)->contentItem(), QStringLiteral("SettingsPage"))));
        QCOMPARE(restored.model().tabs().size(), 1);
        const auto expected = omitted ? NewTabPosition::AfterActive : NewTabPosition::Beginning;
        QCOMPARE(restored.behavior().newTabPosition, expected);
        QCOMPARE(restored.behavior().revealDelayMs, 1100);
        QTRY_COMPARE(namedItem(page, QStringLiteral("SettingControl/window.newTabPosition"))->property("currentValue").toInt(), int(expected));
        QTRY_COMPARE(namedItem(page, QStringLiteral("SettingControl/window.revealDelayMs"))->property("displayText").toString(),
                     QStringLiteral("1100 ms"));
        QTRY_COMPARE(shownRows(page), allSettingKeys());
        restored.showSettings(window);
        QCOMPARE(restored.model().tabs().size(), 1);
        QCOMPARE(namedItem(workspace.window(window)->contentItem(), QStringLiteral("SettingsPage")), page);
        QCOMPARE(creations, 0);
    }

    void settingNotificationsMayCloseThePageOrTheHost_data()
    {
        QTest::addColumn<QString>("setting"); QTest::addColumn<bool>("host");
        auto ids = allSettingKeys().values();
        std::sort(ids.begin(), ids.end());
        for (const auto& id : std::as_const(ids)) {
            for (const bool host : {false, true})
                QTest::newRow(qPrintable(id + (host ? QStringLiteral("-host") : QStringLiteral("-tab")))) << id << host;
        }
    }
    // The host may close the page's tab, or take the whole workspace and
    // manager away, inside the notice of a setting edited on the page, the
    // color list's apply included. The value is written once and the page
    // goes without a crash.
    void settingNotificationsMayCloseThePageOrTheHost()
    {
        QFETCH(QString, setting); QFETCH(bool, host);
        SettingsFixture f;
        auto appearance = f.manager->tabAppearance();
        appearance.clipTitles = appearance.clipSidebarTitles = true;
        appearance.multiline = appearance.stickyMultiline = appearance.stickyTabsOnSeparateRow = true;
        appearance.showAllRows = appearance.stickyShowAllRows = false;
        appearance.stickySizing = StickyTabSizing::Shrink;
        QVERIFY(f.manager->setTabAppearance(appearance));
        auto behavior = f.manager->behavior();
        behavior.revealDuringDrag = true;
        f.manager->setBehavior(behavior);
        QPointer<QQuickItem> page = f.open(); QVERIFY(page);
        QPointer<QQuickWindow> view = page->window();
        QPointer<quick::SettingsPageModel> model = pageModel(page);
        const auto entry = settingEntry(model, setting);
        const int index = entry.value("setting").toInt();
        QVERIFY2(model->editable().at(index).toBool(), qPrintable(setting));
        const auto kind = entry.value("kind").toString();
        QPointer<QQuickItem> control = namedItem(page, (kind == QStringLiteral("json") ? QStringLiteral("SettingApply/")
            : QStringLiteral("SettingControl/")) + setting);
        QVERIFY(control);
        const auto current = model->values().at(index);
        QVariant target;
        int choice = -1;
        if (kind == QStringLiteral("toggle")) target = !current.toBool();
        else if (kind == QStringLiteral("json")) {
            auto colors = f.manager->tabAppearance();
            colors.colors = {colors.colors.first()};
            colors.colors.first().id = QStringLiteral("safe-callback");
            target = tabColorsText(colors);
            QVERIFY(namedItem(page, QStringLiteral("SettingJson/") + setting)->setProperty("text", target));
        }
        else if (kind == QStringLiteral("choice")) {
            const auto options = entry.value("choices").toList();
            for (int option = options.size() - 1; option >= 0 && choice < 0; --option)
                if (options.at(option).toMap().value("value") != current) choice = option;
            QVERIFY(choice >= 0);
            target = options.at(choice).toMap().value("value");
        } else {
            QVERIFY2(kind == QStringLiteral("integer") || kind == QStringLiteral("slider"), qPrintable(kind));
            const double step = entry.value("step").toDouble() > 0 ? entry.value("step").toDouble() : 1;
            double number = current.toDouble() + step;
            if (number > entry.value("maximum").toDouble()) number = current.toDouble() - step;
            target = number;
        }
        const auto tab = f.tab(page);
        QPointer<WindowManager> owner = f.manager.get();
        int notices = 0;
        QVariant written;
        // Other notices may come first; the one that matters carries the
        // write, which the page has already followed.
        connect(f.manager.get(), &WindowManager::layoutChanged, this, [&] {
            if (notices || !model || model->values().at(index) == current) return;
            ++notices;
            written = model->values().at(index);
            if (host) { f.workspace.reset(); f.manager.reset(); }
            else f.manager->closeTab(tab);
        });
        if (kind == QStringLiteral("toggle")) {
            control->setProperty("checked", target);
            QVERIFY(QMetaObject::invokeMethod(control, "toggled"));
        } else if (kind == QStringLiteral("json")) {
            QVERIFY(QMetaObject::invokeMethod(control, "clicked"));
        } else if (kind == QStringLiteral("choice")) {
            QVERIFY(QMetaObject::invokeMethod(control, "activated", Q_ARG(int, choice)));
        } else {
            QVERIFY(QMetaObject::invokeMethod(control, "edited", Q_ARG(double, target.toDouble())));
        }
        QTRY_VERIFY(notices > 0);
        if (kind == QStringLiteral("integer") || kind == QStringLiteral("slider")) QCOMPARE(written.toDouble(), target.toDouble());
        else QCOMPARE(written, target);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        if (host) {
            QVERIFY(!owner);
            QTRY_VERIFY(!page && !view && !model);
        } else {
            QVERIFY(owner);
            QVERIFY(!f.manager->model().tab(tab));
            QTRY_VERIFY(!page && !model);
        }
    }

    // A window type's single-tab setting hides or shows the strip of that
    // type's windows only; a change made elsewhere shows on both check
    // boxes without being written back, and the content stays.
    void singleTabSettingsEditTheirOwnWindows()
    {
        SettingsFixture f(QSize(1000, 900), 0);
        auto& manager = *f.manager;
        const auto floating = manager.createWindow(WindowKind::Floating, {QStringLiteral("Floating"), QSize(600, 400)}, f.window);
        const auto tab = manager.addTab(floating, {QStringLiteral("Floating")});
        const auto pane = manager.model().tab(tab)->activePane;
        QTRY_VERIFY(f.workspace->content(pane));
        const QPointer<QQuickItem> content = f.workspace->content(pane);
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        auto* workbenchPolicy = namedItem(page, QStringLiteral("SettingControl/window.hideSingleTabWorkbench"));
        auto* floatingPolicy = namedItem(page, QStringLiteral("SettingControl/window.hideSingleTabFloating"));
        QVERIFY(workbenchPolicy && floatingPolicy);
        QVERIFY(!workbenchPolicy->property("checked").toBool()); QVERIFY(floatingPolicy->property("checked").toBool());
        const auto stripShown = [&](WindowId window, TabId shown) {
            auto* dock = f.workspace->window(window)->contentItem()->findChild<quick::DockSurfaceItem*>();
            auto* group = dock ? dock->group(manager.model().groupForTab(shown)) : nullptr;
            return group && group->tabBar()->isVisible();
        };
        const auto settingsTab = f.tab(page);
        QTRY_VERIFY(stripShown(f.window, settingsTab)); QTRY_VERIFY(!stripShown(floating, tab));
        scrollTo(page, workbenchPolicy);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(workbenchPolicy));
        QTRY_VERIFY(manager.behavior().hideSingleTabWorkbench); QVERIFY(manager.behavior().hideSingleTabFloating);
        QTRY_VERIFY(!stripShown(f.window, settingsTab)); QVERIFY(!stripShown(floating, tab));
        scrollTo(page, floatingPolicy);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(floatingPolicy));
        QTRY_VERIFY(!manager.behavior().hideSingleTabFloating); QVERIFY(manager.behavior().hideSingleTabWorkbench);
        QTRY_VERIFY(stripShown(floating, tab)); QVERIFY(!stripShown(f.window, settingsTab));
        QSignalSpy changes(&manager, &WindowManager::layoutChanged);
        auto behavior = manager.behavior();
        behavior.hideSingleTabWorkbench = false; behavior.hideSingleTabFloating = true;
        manager.setBehavior(behavior);
        QTRY_VERIFY(!workbenchPolicy->property("checked").toBool()); QTRY_VERIFY(floatingPolicy->property("checked").toBool());
        QTRY_VERIFY(stripShown(f.window, settingsTab)); QTRY_VERIFY(!stripShown(floating, tab));
        QCoreApplication::processEvents();
        QCOMPARE(changes.count(), 1);
        QCOMPARE(f.workspace->content(pane), content.data());
        QCOMPARE(shownRows(page), allSettingKeys());
    }

    // Full screen and zen are commands, not settings: the page sets only
    // which full screen zen starts from a normal window, from the keyboard,
    // and shows the value set elsewhere. Zen enters the actual full screen,
    // is not saved as a window state and leaves the layout and page alone.
    void fullscreenAndZenAreCommandsNotSettings_data()
    {
        QTest::addColumn<ViewMode>("mode"); QTest::addColumn<int>("steps");
        QTest::newRow("window") << ViewMode::WindowFullscreen << 0;
        QTest::newRow("group") << ViewMode::GroupFullscreen << 1;
        QTest::newRow("pane") << ViewMode::PaneFullscreen << 2;
    }
    void fullscreenAndZenAreCommandsNotSettings()
    {
        QFETCH(ViewMode, mode); QFETCH(int, steps);
        SettingsFixture f;
        auto& manager = *f.manager;
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        auto* model = pageModel(page);
        QVERIFY(settingEntry(model, QStringLiteral("window.viewMode")).isEmpty());
        QVERIFY(settingEntry(model, QStringLiteral("window.zenMode")).isEmpty());
        QList<int> values;
        for (const auto& choice : settingEntry(model, QStringLiteral("window.zenFullscreenMode")).value("choices").toList())
            values.append(choice.toMap().value("value").toInt());
        QCOMPARE(values, (QList<int>{int(ViewMode::WindowFullscreen), int(ViewMode::GroupFullscreen), int(ViewMode::PaneFullscreen)}));
        auto* zen = namedItem(page, QStringLiteral("SettingControl/window.zenFullscreenMode")); QVERIFY(zen);
        QCOMPARE(zen->property("currentIndex").toInt(), 0);
        scrollTo(page, zen);
        zen->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(zen->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_End);
        QTRY_COMPARE(manager.behavior().zenFullscreenMode, ViewMode::PaneFullscreen);
        QTest::keyClick(view, Qt::Key_Home);
        QTRY_COMPARE(manager.behavior().zenFullscreenMode, ViewMode::WindowFullscreen);
        for (int step = 1; step <= steps; ++step) {
            QTest::keyClick(view, Qt::Key_Down);
            QTRY_COMPARE(int(manager.behavior().zenFullscreenMode), int(ViewMode::WindowFullscreen) + step);
        }
        QCOMPARE(manager.behavior().zenFullscreenMode, mode);
        QCOMPARE(manager.viewMode(f.window), ViewMode::Normal); QVERIFY(!manager.zenMode(f.window));
        const auto preferred = manager.preferredBarVisibility(f.window);
        const auto layout = manager.model().toJson();
        const auto pane = page->property("paneId").toUuid();
        QVERIFY(manager.execute(QStringLiteral("window.zen.toggle"), {}, f.window));
        QCOMPARE(manager.viewMode(f.window), mode); QVERIFY(manager.zenMode(f.window));
        QTRY_VERIFY(view->windowStates() & Qt::WindowFullScreen);
        QCOMPARE(manager.barVisibility(f.window), (BarVisibility{false, false, false, false}));
        QVERIFY(!manager.saveLayout().value("windows").toArray().first().toObject().contains("viewState"));
        QVERIFY(manager.execute(QStringLiteral("window.zen.toggle"), {}, f.window));
        QVERIFY(!manager.zenMode(f.window)); QCOMPARE(manager.viewMode(f.window), mode);
        QCOMPARE(manager.barVisibility(f.window), preferred);
        QVERIFY(manager.execute(QStringLiteral("window.fullscreen.exit"), {}, f.window));
        QCOMPARE(manager.viewMode(f.window), ViewMode::Normal);
        QTRY_VERIFY(!(view->windowStates() & Qt::WindowFullScreen));
        QCOMPARE(manager.model().toJson(), layout);
        QCOMPARE(f.workspace->content(pane), page);
        QCOMPARE(manager.behavior().zenFullscreenMode, mode);
        auto behavior = manager.behavior();
        behavior.zenFullscreenMode = ViewMode::WindowFullscreen;
        manager.setBehavior(behavior);
        QTRY_COMPARE(zen->property("currentIndex").toInt(), 0);
        QTRY_COMPARE(shownRows(page), allSettingKeys());
    }

    // In zen every bar control shows its bar hidden. Choosing one, on a page
    // moved to another window, leaves zen in that window only: full screen
    // stays, and the window's preferences return with that bar shown.
    void visibilityControlsLeaveZenInTheirCurrentWindow_data()
    {
        QTest::addColumn<int>("bar");
        QTest::newRow("toolbars") << 0; QTest::newRow("status") << 1;
        QTest::newRow("tabs") << 2; QTest::newRow("sidebars") << 3;
    }
    void visibilityControlsLeaveZenInTheirCurrentWindow()
    {
        QFETCH(int, bar);
        SettingsFixture f;
        auto& manager = *f.manager;
        const auto second = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Second"), QSize(1000, 900)});
        manager.addTab(second, {QStringLiteral("Other")});
        const auto prefer = [&](WindowId window, const BarVisibility& bars) {
            manager.setToolbarsVisible(window, bars.toolbars); manager.setStatusBarVisible(window, bars.statusBar);
            manager.setTabBarsVisible(window, bars.tabBars); manager.setSideBarsVisible(window, bars.sideBars);
        };
        const BarVisibility source{true, true, false, false}, target{false, false, true, true};
        prefer(f.window, source); prefer(second, target);
        auto* page = f.open(); QVERIFY(page);
        const auto pane = page->property("paneId").toUuid();
        QVERIFY(manager.moveTabToWindow(f.tab(page), second));
        auto* view = f.workspace->window(second);
        QTRY_COMPARE(page->window(), view);
        const QStringList ids{"window.visibility.toolbars", "window.visibility.statusBar", "window.visibility.tabBars", "window.visibility.sideBars"};
        const auto shows = [&](const BarVisibility& bars) {
            const bool values[]{bars.toolbars, bars.statusBar, bars.tabBars, bars.sideBars};
            for (int index = 0; index < ids.size(); ++index)
                if (namedItem(page, QStringLiteral("SettingControl/") + ids.at(index))->property("checked").toBool() != values[index]) return false;
            return true;
        };
        QTRY_VERIFY(shows(target));
        QVERIFY(manager.execute(QStringLiteral("window.fullscreen.toggle"), {}, second));
        QVERIFY(manager.execute(QStringLiteral("window.zen.toggle"), {}, second));
        QVERIFY(manager.zenMode(second)); QCOMPARE(manager.viewMode(second), ViewMode::WindowFullscreen);
        QVERIFY(!manager.zenMode(f.window)); QCOMPARE(manager.viewMode(f.window), ViewMode::Normal);
        QTRY_VERIFY(shows({false, false, false, false}));
        view->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(view));
        auto* control = namedItem(page, QStringLiteral("SettingControl/") + ids.at(bar));
        scrollTo(page, control);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(control));
        QTRY_VERIFY(!manager.zenMode(second));
        QCOMPARE(manager.viewMode(second), ViewMode::WindowFullscreen);
        auto expected = target;
        bool* fields[]{&expected.toolbars, &expected.statusBar, &expected.tabBars, &expected.sideBars};
        *fields[bar] = true;
        QCOMPARE(manager.preferredBarVisibility(second), expected);
        QCOMPARE(manager.barVisibility(second), expected);
        QTRY_VERIFY(shows(expected));
        QCOMPARE(manager.preferredBarVisibility(f.window), source);
        QCOMPARE(f.workspace->content(pane), page);
    }

    // Splitting the settings tab makes a second built-in page, not one from
    // the host's factory; extracting that pane keeps both pages.
    void settingsPagesSplitAndExtractWithoutTheHost()
    {
        SettingsFixture f;
        auto& manager = *f.manager;
        auto* page = f.open(); QVERIFY(page);
        const auto tab = f.tab(page);
        const auto first = manager.model().tab(tab)->activePane;
        const int creations = f.creations;
        QVERIFY(manager.execute(QStringLiteral("pane.split.right"), {}, f.window));
        QCOMPARE(manager.model().panes(tab).size(), 2);
        const auto second = manager.model().tab(tab)->activePane;
        QVERIFY(second != first);
        QTRY_VERIFY(f.workspace->content(second));
        const QPointer<QQuickItem> created = f.workspace->content(second);
        QCOMPARE(created->objectName(), QStringLiteral("SettingsPage"));
        QVERIFY(created != page);
        const auto extracted = manager.extractPane(tab, second);
        QVERIFY(!extracted.isNull());
        QTRY_COMPARE(f.workspace->content(second), created.data());
        QCOMPARE(f.workspace->content(first), page);
        QCOMPARE(f.creations, creations);
    }

    // The wheel over a drop-down, number, slider or check box scrolls the
    // page both ways and neither edits nor focuses the control; the keyboard
    // still edits it.
    void wheelScrollsThePageWithoutEditing()
    {
        SettingsFixture f(QSize(780, 480));
        auto& manager = *f.manager;
        auto appearance = manager.tabAppearance();
        appearance.clipTitles = true;
        QVERIFY(manager.setTabAppearance(appearance));
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        auto* model = pageModel(page);
        auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
        QTRY_VERIFY(rows->property("contentHeight").toReal() > rows->height());
        const auto values = model->values();
        for (const auto* id : {"window.zenFullscreenMode", "window.revealDelayMs", "tabs.maximumTitleWidth", "window.revealDuringDrag"}) {
            auto* control = namedItem(page, QStringLiteral("SettingControl/") + QLatin1String(id)); QVERIFY(control);
            // The control sits mid-page, so one notch either way keeps it under the pointer.
            auto* content = rows->property("contentItem").value<QQuickItem*>();
            const qreal middle = control->mapToItem(content, QPointF()).y() - rows->height() / 2;
            const qreal end = rows->property("contentHeight").toReal() - rows->height();
            rows->setProperty("contentY", std::clamp(middle, 0.0, end));
            auto* target = numberField(control) ? numberField(control) : control;
            const qreal start = rows->property("contentY").toReal();
            const int first = start > 0 ? 1 : -1;
            const auto moved = [&](int notches, qreal from) {
                const qreal now = rows->property("contentY").toReal();
                return notches > 0 ? now < from : now > from;
            };
            wheel(view, centre(target), first);
            QTRY_VERIFY2(moved(first, start), id);
            QTRY_VERIFY(!rows->property("moving").toBool());
            const qreal after = rows->property("contentY").toReal();
            wheel(view, centre(target), -first);
            QTRY_VERIFY2(moved(-first, after), id);
            QCOMPARE(model->values(), values);
            QVERIFY2(!target->hasActiveFocus(), id);
        }
        auto* delay = namedItem(page, QStringLiteral("SettingControl/window.revealDelayMs"));
        scrollTo(page, delay);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(delay));
        QTRY_VERIFY(delay->hasActiveFocus());
        const int before = manager.behavior().revealDelayMs;
        QTest::keyClick(view, Qt::Key_Up);
        QTRY_VERIFY(manager.behavior().revealDelayMs > before);
    }
};

QTEST_MAIN(QuickSettingsTest)
#include "quick_settings_test.moc"
