// SPDX-License-Identifier: MIT
// The Quick settings page: each kind of control edits its setting and
// follows changes made elsewhere, typing and the wheel keep focus and place,
// search and categories, the page as a tab that moves, splits and restores,
// and hosts that close it inside a setting's notice. Which settings apply
// with which others is in setting-descriptions, the shortcuts page in
// shortcut-settings.
#include "quick/settings_page_model.hpp"
#include "quick/qml_scene_component.hpp"
#include "quick/settings_style.hpp"
#include "settings/setting_description.hpp"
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

    // The bar settings are the page's window's: moved to another window, the
    // page shows and edits that window's bars and leaves the first one's.
    void barSettingsFollowThePageToAnotherWindow()
    {
        SettingsFixture f;
        auto& manager = *f.manager;
        const auto second = manager.createWindow(WindowKind::Workbench, {QStringLiteral("Second"), QSize(1000, 900)});
        manager.addTab(second, {QStringLiteral("Other")});
        auto* page = f.open(); QVERIFY(page);
        auto* bars = namedItem(page, QStringLiteral("SettingControl/window.visibility.toolbars")); QVERIFY(bars);
        scrollTo(page, bars);
        QTest::mouseClick(page->window(), Qt::LeftButton, Qt::NoModifier, centre(bars));
        QTRY_VERIFY(!manager.barVisibility(f.window).toolbars);
        QVERIFY(manager.barVisibility(second).toolbars);
        QVERIFY(manager.moveTabToWindow(f.tab(page), second));
        auto* target = f.workspace->window(second);
        QTRY_COMPARE(page->window(), target);
        QTRY_VERIFY(bars->property("checked").toBool());
        target->requestActivate(); QVERIFY(QTest::qWaitForWindowActive(target));
        scrollTo(page, bars);
        QTest::mouseClick(target, Qt::LeftButton, Qt::NoModifier, centre(bars));
        QTRY_VERIFY(!manager.barVisibility(second).toolbars);
        QVERIFY(manager.setToolbarsVisible(second, true));
        QTRY_VERIFY(bars->property("checked").toBool());
        QVERIFY(!manager.barVisibility(f.window).toolbars);
    }

    // A value written elsewhere, as a command or another page does, shows on
    // the setting's control, at both ends of a number's range, and changes
    // no other setting.
    void everyControlFollowsAChangeMadeElsewhere()
    {
        SettingsFixture f;
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        for (const auto& setting : describeSettings(f.manager.get(), [&] { return f.window; })) {
            if (setting.kind == SettingDescription::Kind::Json) continue; // tabColorsApplyEditedJson
            const auto entry = settingEntry(model, setting.id);
            const int index = entry.value("setting").toInt();
            const auto kind = entry.value("kind").toString();
            auto* control = namedItem(page, QStringLiteral("SettingControl/") + setting.id); QVERIFY(control);
            const auto before = model->values();
            const auto current = before.at(index);
            QVariantList targets;
            if (kind == QStringLiteral("toggle")) targets = {!current.toBool()};
            else if (kind == QStringLiteral("choice")) {
                for (const auto& choice : setting.choices) if (choice.value != current) targets.append(choice.value);
            } else targets = {setting.minimum, setting.maximum};
            targets.append(current);
            for (const auto& target : std::as_const(targets)) {
                QVERIFY2(setting.write(target), qPrintable(setting.id));
                QTRY_VERIFY2(shownValue(control, kind).toString() == target.toString(), qPrintable(setting.id));
                auto expected = before;
                expected[index] = model->values().at(index);
                QVERIFY2(model->values() == expected, qPrintable(setting.id));
            }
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
        SettingsFixture f;
        auto& manager = *f.manager;
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        auto* text = namedItem(page, QStringLiteral("SettingJson/tabs.colors"));
        auto* apply = namedItem(page, QStringLiteral("SettingApply/tabs.colors"));
        auto* message = namedItem(page, QStringLiteral("SettingMessage/tabs.colors"));
        QVERIFY(text && apply && message);
        QCOMPARE(text->property("text").toString(), tabColorsText(manager.tabAppearance()));
        scrollTo(page, text);

        const auto original = manager.tabAppearance();
        auto* editor = text->property("editor").value<QQuickItem*>();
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

    // As the Widgets controls: Space toggles a check box, a number box's up
    // arrow adds one step, and a drop-down opens and closes its list, whose
    // rows read their labels and the default row says so.
    void formControlsAnswerKeysArrowsAndTheirList()
    {
        quick::SettingsStyle style(defaultTheme());
        auto controls = createControls(style, R"(
            property int picked: -1
            SettingCheckBox { objectName: "check"; style: root.style; text: "Reveal target" }
            SettingSpinBox { objectName: "spin"; style: root.style; minimum: 200; maximum: 2000; step: 100; number: 500 }
            SettingComboBox {
                objectName: "combo"; style: root.style; width: 200; currentChoice: 0
                onActivated: (index) => root.picked = index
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
        auto* bottom = rows().value(QStringLiteral("Bottom"));
        QVERIFY(description(bottom).isEmpty());
        QVERIFY(QTest::qWaitForWindowExposed(bottom->window()));
        QTest::mouseClick(bottom->window(), Qt::LeftButton, Qt::NoModifier, centre(bottom));
        QTRY_VERIFY(!list->property("visible").toBool());
        QCOMPARE(controls->property("picked").toInt(), 1);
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
        auto* accessible = QAccessible::queryAccessibleInterface(control("window.newTabPosition")); QVERIFY(accessible);
        QCOMPARE(accessible->text(QAccessible::Name),
                 settingEntry(pageModel(page), QStringLiteral("window.newTabPosition")).value("title").toString());
        auto* delay = control("window.revealDelayMs");
        scrollTo(page, delay);
        typeInto(view, delay, QStringLiteral("900 ms")); // The unit is only shown.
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

    // Typing a title width keeps the focus and the search at every key and
    // applies each number in range as it is typed without rewriting the text; Return shows the unit again,
    // a step applies at once, and a change to another setting keeps the text
    // and cursor.
    void numberFieldsKeepFocusWhileTyping()
    {
        SettingsFixture f;
        auto& manager = *f.manager;
        auto appearance = manager.tabAppearance();
        appearance.clipTitles = true;
        QVERIFY(manager.setTabAppearance(appearance));
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        auto* control = namedItem(page, QStringLiteral("SettingControl/tabs.maximumTitleWidth"));
        auto* field = control ? numberField(control) : nullptr;
        auto* search = namedItem(page, QStringLiteral("SettingsSearch"));
        QVERIFY(field && search);
        const auto width = [&] { return manager.tabAppearance().maximumTitleWidth; };
        const int other = manager.tabAppearance().maximumSidebarTitleWidth;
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
        QTRY_COMPARE(width(), 1732);
        QCOMPARE(input->property("text").toString(), QStringLiteral("1732"));
        QCOMPARE(input->property("cursorPosition").toInt(), 4);
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_VERIFY(input->property("text").toString() != QStringLiteral("1732"));
        QCOMPARE(width(), 1732);
        QCOMPARE(manager.tabAppearance().maximumSidebarTitleWidth, other);
        QVERIFY(field->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_Up);
        QTRY_COMPARE(width(), 1733);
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

    // Typing, stepping or dragging a title width keeps the same page in its
    // group, does not scroll it, and keeps its tab fully shown in a strip of
    // many tabs whose widths change.
    void titleWidthEditsKeepThePageAndItsPlace()
    {
        SettingsFixture f(QSize(900, 650), 30);
        auto& manager = *f.manager;
        auto appearance = manager.tabAppearance();
        appearance.clipTitles = true;
        QVERIFY(manager.setTabAppearance(appearance));
        QPointer<QQuickItem> page = f.open(); QVERIFY(page);
        auto* view = page->window();
        const auto tab = f.tab(page);
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        auto* control = namedItem(page, QStringLiteral("SettingControl/tabs.maximumTitleWidth"));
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
        const auto width = [&] { return manager.tabAppearance().maximumTitleWidth; };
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

    // A restored layout brings back the built-in page, without the host's
    // factory, with the saved values.
    // Opening the settings again finds that page.
    void restoredPageShowsTheSavedValues()
    {
        WindowManager original;
        const auto window = original.createWindow();
        original.showSettings(window);
        auto behavior = original.behavior();
        behavior.revealDelayMs = 1100;
        behavior.newTabPosition = NewTabPosition::Beginning;
        original.setBehavior(behavior);
        WindowManager restored;
        QuickWorkspace workspace(restored);
        int creations = 0;
        workspace.setContentFactory([&](const TabOptions&, PaneId) { ++creations; return new QQuickItem; });
        QVERIFY(restored.restoreLayout(original.saveLayout()));
        QQuickItem* page = nullptr;
        QTRY_VERIFY(workspace.window(window) && (page = namedItem(workspace.window(window)->contentItem(), QStringLiteral("SettingsPage"))));
        QCOMPARE(restored.model().tabs().size(), 1);
        QCOMPARE(restored.behavior().newTabPosition, NewTabPosition::Beginning);
        QCOMPARE(restored.behavior().revealDelayMs, 1100);
        QTRY_COMPARE(namedItem(page, QStringLiteral("SettingControl/window.newTabPosition"))->property("currentValue").toInt(), int(NewTabPosition::Beginning));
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
        // One setting for each kind of control; they share the write itself.
        for (const auto* id : {"window.revealDuringDrag", "window.newTabPosition", "window.revealDelayMs", "tabs.maximumTitleWidth", "tabs.colors"})
            for (const bool host : {false, true})
                QTest::addRow("%s-%s", id, host ? "host" : "tab") << QString::fromLatin1(id) << host;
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
        appearance.clipTitles = true; // The width can be edited.
        QVERIFY(f.manager->setTabAppearance(appearance));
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
