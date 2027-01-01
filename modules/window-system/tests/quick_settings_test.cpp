// SPDX-License-Identifier: MIT
// The Quick settings page: each kind of control edits its setting and
// follows changes made elsewhere, typing and the wheel keep focus and place,
// pages, the way back and what a search finds, the page as a tab that moves,
// splits and restores, and hosts that close it inside a setting's notice.
// Which settings apply with which others is in setting-descriptions, the
// shortcuts page in shortcut-settings.
#include "quick/settings_page_model.hpp"
#include "quick/qml_scene_component.hpp"
#include "settings/setting_description.hpp"
#include "style/tab_appearance_p.hpp"
#include <QJsonArray>
#include "quick_menu_test_support.hpp"
#include "quick_tabs.hpp"
#include "quick/dock_surface_item.hpp"
#include "quick/group_item.hpp"
#include "translation_checks.hpp"
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>
#include <window_system/localization.hpp>
#include <window_system/interface_appearance.hpp>
#include <window_system/ui_scale.hpp>
#include <QAccessible>
#include <QClipboard>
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
#include "support/test_main.hpp"
#include <algorithm>
#include <memory>

using namespace window_system;
using namespace quick_menu_test;

static QString tabColorsText(const TabAppearance& appearance)
{
    return QString::fromUtf8(QJsonDocument(tabColorsToJson(appearance.colors)).toJson()).trimmed();
}

namespace {
QPoint centre(const QQuickItem* item) { return item->mapToScene(item->boundingRect().center()).toPoint(); }
// Scrolls the settings so the control is shown, as a user would.
void scrollTo(QQuickItem* page, QQuickItem* control)
{
    quick::arrangeItems(page);
    auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
    auto* content = rows->property("contentItem").value<QQuickItem*>();
    const qreal top = control->mapToItem(content, QPointF()).y() - 40;
    const qreal end = rows->property("contentHeight").toReal() - rows->height();
    rows->setProperty("contentY", std::clamp(top, 0.0, std::max(0.0, end)));
}
void typeInto(QQuickWindow* window, QQuickItem* field, const QString& text)
{
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre(field));
    QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
    for (const auto letter : text) QTest::keyClick(window, letter.toLatin1());
    QTest::keyClick(window, Qt::Key_Return);
}

// Every setting of the window system; the application's own need its controllers.
QSet<QString> allSettingKeys()
{
    WindowManager manager;
    QSet<QString> result;
    for (const auto& setting : describeSettings(&manager, [] { return WindowId{}; })) result.insert(setting.id);
    return result;
}

quick::SettingsPageModel* pageModel(QQuickItem* page) { return page->property("page").value<quick::SettingsPageModel*>(); }

// The settings of the page that is shown, as the model describes them.
QHash<QString, QVariantMap> shownSettings(const quick::SettingsPageModel* model)
{
    QHash<QString, QVariantMap> result;
    for (const auto& section : model->sections())
        for (const auto& setting : section.toMap().value("settings").toList()) result.insert(setting.toMap().value("id").toString(), setting.toMap());
    return result;
}

// Opens the page a setting is on, and returns what the model says of it.
QVariantMap openSetting(quick::SettingsPageModel* model, const QString& id)
{
    for (int page = 0; !shownSettings(model).contains(id) && page < model->pages().size(); ++page) model->open(page);
    return shownSettings(model).value(id);
}

QQuickItem* controlOf(QQuickItem* page, const QString& id)
{
    openSetting(pageModel(page), id);
    auto* control = namedItem(page, QStringLiteral("SettingControl/") + id);
    if (control) scrollTo(page, control);
    return control;
}

QString currentPage(const quick::SettingsPageModel* model) { return model->pages().at(model->current()).toMap().value("id").toString(); }

// The number field of a number or slider control.
QQuickItem* numberField(QQuickItem* control)
{
    if (control->property("displayText").isValid() && control->property("number").isValid()) return control;
    for (auto* child : control->childItems()) if (child->property("number").isValid()) return child;
    return nullptr;
}

// The value a setting's control shows.
QVariant shownValue(QQuickItem* control, const QVariantMap& setting)
{
    const auto kind = setting.value("kind").toString();
    if (kind == QStringLiteral("toggle")) return control->property("checked");
    if (kind == QStringLiteral("choice"))
        return setting.value("choices").toList().value(control->property("currentIndex").toInt()).toMap().value("value");
    auto* field = numberField(control);
    return field ? field->property("number") : QVariant();
}

// A window by its name, once it is shown.
QQuickWindow* dialogWindow(const QString& name)
{
    QQuickWindow* found = nullptr;
    static_cast<void>(QTest::qWaitFor([&] {
        for (auto* window : QGuiApplication::allWindows())
            if (window->objectName() == name && window->isExposed()) found = qobject_cast<QQuickWindow*>(window);
        return found != nullptr;
    }));
    return found;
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
        auto* bars = controlOf(page, QStringLiteral("window.visibility.toolbars")); QVERIFY(bars);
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
            if (setting.kind == SettingDescription::Kind::Json) continue; // aListIsEditedInADialogThatChecksIt
            auto* control = controlOf(page, setting.id); QVERIFY(control);
            const auto entry = openSetting(model, setting.id);
            const int index = entry.value("setting").toInt();
            const auto kind = entry.value("kind").toString();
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
                QTRY_VERIFY2(shownValue(control, entry).toString() == target.toString(), qPrintable(setting.id));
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
        const auto language = QStringLiteral("workbench.language");
        auto* control = controlOf(page, language);
        auto* other = controlOf(otherPage, language);
        QVERIFY(control && other);
        const auto entry = openSetting(pageModel(page), language);
        QCOMPARE(shownValue(control, entry).toString(), QStringLiteral("zh_CN"));
        QCOMPARE(shownValue(other, entry).toString(), QStringLiteral("zh_CN"));
        const auto choices = entry.value("choices").toList();
        const auto english = std::find_if(choices.cbegin(), choices.cend(), [](const QVariant& choice) {
            return choice.toMap().value("value") == QStringLiteral("en");
        });
        QVERIFY(english != choices.cend());
        QVERIFY(QMetaObject::invokeMethod(control, "activated", Q_ARG(int, int(english - choices.cbegin()))));
        QTRY_COMPARE(translations.requestedLanguage(), UiLanguage::English);
        QCOMPARE(translations.activeLanguage(), UiLanguage::SimplifiedChinese);
        QVERIFY(translations.restartRequired());
        QTRY_COMPARE(shownValue(other, entry).toString(), QStringLiteral("en"));
        QCOMPARE(shownValue(control, entry).toString(), QStringLiteral("en"));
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
        auto* size = controlOf(page, QStringLiteral("workbench.fontSize"));
        auto* zoom = controlOf(page, QStringLiteral("window.zoomLevel"));
        QVERIFY(size && zoom);
        const int original = controller.appearance().fontSize;
        QCOMPARE(size->property("number").toInt(), original);
        QVERIFY(f.manager->execute("workbench.action.increaseInterfaceFontSize", {}, f.window));
        QTRY_COMPARE(size->property("number").toInt(), original + 1);
        QVERIFY(QMetaObject::invokeMethod(size, "edited", Q_ARG(double, original + 2)));
        QTRY_COMPARE(controller.appearance().fontSize, original + 2);
        QVERIFY(f.manager->execute("workbench.action.zoomIn", {}, f.window));
        QCOMPARE(controller.appearance().zoomLevel, 1);
        QTRY_COMPARE(zoom->property("number").toDouble(), interfaceScaleForZoom(1) * 100);
        QVERIFY(f.manager->execute("workbench.action.zoomReset", {}, f.window));
        QCOMPARE(interfaceScale(), 1);
        QTRY_COMPARE(zoom->property("number").toDouble(), 100.0);
        QVERIFY(f.manager->execute("workbench.action.resetInterfaceFontSize", {}, f.window));
        QTRY_COMPARE(size->property("number").toInt(), original);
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
        auto* model = new quick::SettingsPageModel({{QStringLiteral("test"), QStringLiteral("Test")}}, settings, [](DialogRequest) {});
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
        auto* box = numberField(sliderRow);
        QVERIFY(box);
        QTRY_COMPARE(box->property("displayText").toString(), QStringLiteral("5000 px"));
        QCOMPARE(width, 5000);
        auto* bar = sliderRow->childItems().first();
        bar->forceActiveFocus();
        QTest::keyClick(&window, Qt::Key_Left);
        QTRY_COMPARE(width, 999);
    }

    // A list is edited as text in a dialog: what is not valid is said and
    // cannot be saved, a cancelled change is none, and a saved one replaces
    // the list and nothing else.
    void aListIsEditedInADialogThatChecksIt()
    {
        SettingsFixture f;
        auto& manager = *f.manager;
        auto* page = f.open(); QVERIFY(page);
        const auto original = manager.tabAppearance();
        auto local = original;
        local.colors = {original.colors.first()};
        local.colors.first().id = QStringLiteral("local");
        for (const bool save : {false, true}) {
            auto* button = controlOf(page, QStringLiteral("tabs.colors")); QVERIFY(button);
            QTest::mouseClick(page->window(), Qt::LeftButton, Qt::NoModifier, centre(button));
            auto* dialog = dialogWindow(QStringLiteral("SettingDialog")); QVERIFY(dialog);
            auto* root = dialog->contentItem();
            auto* text = namedItem(root, QStringLiteral("text"));
            auto* accept = namedItem(root, QStringLiteral("DialogAccept"));
            QVERIFY(text && accept);
            QCOMPARE(text->property("text").toString(), tabColorsText(original));
            const auto edit = [&](const QString& value) {
                text->setProperty("text", value);
                return QMetaObject::invokeMethod(text, "textEdited");
            };
            QVERIFY(edit(QStringLiteral("x")));
            QTRY_VERIFY(!accept->isEnabled());
            QVERIFY(!namedItem(root, QStringLiteral("DialogProblem"))->property("text").toString().isEmpty());
            QVERIFY(edit(tabColorsText(local)));
            QTRY_VERIFY(accept->isEnabled());
            QCOMPARE(manager.tabAppearance(), original);
            const QPointer<QQuickWindow> shown = dialog;
            QVERIFY(QMetaObject::invokeMethod(namedItem(root, save ? QStringLiteral("DialogAccept") : QStringLiteral("DialogCancel")), "clicked"));
            QTRY_VERIFY(!shown || !shown->isVisible());
            QCOMPARE(manager.tabAppearance(), save ? local : original);
        }
    }

    // The menu of a row puts back the default and copies the ID that commands
    // and the settings file use.
    void aRowOffersItsDefaultAndItsId()
    {
        SettingsFixture f;
        auto& manager = *f.manager;
        auto* page = f.open(); QVERIFY(page);
        const auto id = QStringLiteral("window.revealDelayMs");
        QVERIFY(controlOf(page, id));
        auto* model = pageModel(page);
        const int index = openSetting(model, id).value("setting").toInt();
        const int usual = WindowBehavior().revealDelayMs;
        QVERIFY(model->isDefault(index));
        QVERIFY(manager.settings().setValue(id, usual + 100));
        QTRY_VERIFY(!model->isDefault(index));
        auto* row = namedItem(page, QStringLiteral("SettingRow/") + id);
        auto* menu = page->findChild<QObject*>(QStringLiteral("SettingMenu")); QVERIFY(menu);
        const auto choose = [&](int item) {
            const auto at = row->mapToScene(QPointF(30, row->height() / 2)).toPoint();
            QTest::mouseClick(page->window(), Qt::RightButton, Qt::NoModifier, at);
            if (!QTest::qWaitFor([&] { return menu->property("opened").toBool(); })) return false;
            QQuickItem* entry = nullptr;
            QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, entry), Q_ARG(int, item));
            return entry && QMetaObject::invokeMethod(entry, "triggered") && QMetaObject::invokeMethod(menu, "close");
        };
        QVERIFY(choose(0));
        QTRY_COMPARE(manager.behavior().revealDelayMs, usual);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(menu->property("setting").toInt(), index);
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

    // Every setting is on one of the pages, under a translated title.
    void thePagesHoldEverySetting()
    {
        translation_test::ChineseUiCatalog chinese;
        QVERIFY(chinese.install());
        SettingsFixture f;
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        QSet<QString> ids;
        QStringList titles;
        for (int index = 0; index < model->pages().size(); ++index) {
            model->open(index);
            titles << model->pages().at(index).toMap().value("title").toString();
            const auto shown = shownSettings(model);
            for (auto it = shown.begin(); it != shown.end(); ++it) {
                QVERIFY2(namedItem(page, QStringLiteral("SettingRow/") + it.key()), qPrintable(it.key()));
                ids.insert(it.key());
            }
        }
        QCOMPARE(ids, allSettingKeys());
        QCOMPARE(titles, (QStringList{QStringLiteral("通用"), QStringLiteral("标签"), QStringLiteral("窗口")}));
    }

    // A search lists the settings that have every word in their title, text,
    // ID or place, whatever page is open; choosing one opens its page and
    // brings the row into sight.
    void aSearchLeadsToASetting()
    {
        SettingsFixture f(QSize(900, 480));
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        auto* view = page->window();
        auto* search = namedItem(page, QStringLiteral("SettingsSearch"));
        auto* results = namedItem(page, QStringLiteral("SettingsResults"));
        auto* nothing = namedItem(page, QStringLiteral("SettingsNothingFound"));
        const auto found = [&](const QString& text) {
            search->setProperty("text", text);
            QStringList titles;
            for (const auto& result : model->results()) titles << result.toMap().value("title").toString();
            return titles;
        };
        QTest::keyClick(view, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(search->hasActiveFocus());
        QVERIFY(!results->isVisible());
        QCOMPARE(found(QStringLiteral("window.revealDelayMs")).size(), 1);
        const auto dragging = found(QStringLiteral("dragging window")); // The section's name.
        QVERIFY(dragging.size() >= 2);
        QVERIFY(found(QStringLiteral("no-such-setting")).isEmpty());
        QTRY_VERIFY(nothing->isVisible());
        QVERIFY(found(QString()).isEmpty());
        QVERIFY(!results->isVisible() && !nothing->isVisible());

        QCOMPARE(currentPage(model), QStringLiteral("application"));
        const auto id = QStringLiteral("window.zenFullscreenMode"); // The last one of its page.
        QCOMPARE(found(id).size(), 1);
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_COMPARE(currentPage(model), QStringLiteral("window"));
        auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
        auto* row = namedItem(page, QStringLiteral("SettingRow/") + id); QVERIFY(row);
        const auto shown = [&] { return QRectF(QPointF(), rows->size()).contains(row->mapRectToItem(rows, QRectF(QPointF(), row->size()))); };
        QTRY_VERIFY(shown());
        // The results stay for another look; the arrows go through them.
        QVERIFY(results->isVisible());
        QVERIFY(found(QStringLiteral("sticky")).size() > 1);
        QTest::keyClick(view, Qt::Key_Down);
        QTRY_VERIFY(results->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_Down);
        QTRY_COMPARE(currentPage(model), QStringLiteral("tabs"));
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(search->hasActiveFocus());
        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(namedItem(page, QStringLiteral("SettingsPages"))->isVisible());
    }

    // The arrows go from page to page and the back and forward keys through
    // the pages seen, which a new choice cuts off. A page starts at its top.
    void pagesHaveAWayBack()
    {
        SettingsFixture f(QSize(900, 480));
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        auto* view = page->window();
        auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
        const auto click = [&](const char* id) {
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(namedItem(page, QStringLiteral("SettingsPage/") + QLatin1String(id))));
        };
        QCOMPARE(currentPage(model), QStringLiteral("application"));
        QVERIFY(!model->canGoBack() && !model->canGoForward());
        click("tabs");
        QTRY_COMPARE(currentPage(model), QStringLiteral("tabs"));
        controlOf(page, QStringLiteral("tabs.preventStickyClose"));
        QVERIFY(rows->property("contentY").toReal() > 0);
        click("window");
        QTRY_COMPARE(currentPage(model), QStringLiteral("window"));
        QCOMPARE(rows->property("contentY").toReal(), 0.0);
        QTest::keyClick(view, Qt::Key_Up);
        QTRY_COMPARE(currentPage(model), QStringLiteral("tabs"));
        QTest::keyClick(view, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(currentPage(model), QStringLiteral("window"));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(namedItem(page, QStringLiteral("SettingsBack"))));
        QTRY_COMPARE(currentPage(model), QStringLiteral("tabs"));
        QTest::keyClick(view, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(currentPage(model), QStringLiteral("application"));
        QVERIFY(!model->canGoBack());
        QTest::keyClick(view, Qt::Key_Right, Qt::AltModifier);
        QTRY_COMPARE(currentPage(model), QStringLiteral("tabs"));
        QTest::keyClick(view, Qt::Key_Right, Qt::AltModifier);
        QTRY_COMPARE(currentPage(model), QStringLiteral("window"));
        QVERIFY(model->canGoForward());
        QTest::keyClick(view, Qt::Key_Left, Qt::AltModifier);
        click("window");
        QTRY_COMPARE(currentPage(model), QStringLiteral("window"));
        QVERIFY(!model->canGoForward());
    }

    // Without room for both, the list leads to a page and the page back to
    // the list; with room again both are there.
    void aNarrowPageShowsTheListOrAPage()
    {
        SettingsFixture f(QSize(420, 600));
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        auto* list = namedItem(page, QStringLiteral("SettingsPages"));
        auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
        QTRY_VERIFY(list->isVisible() && !rows->isVisible());
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(namedItem(page, QStringLiteral("SettingsPage/window"))));
        QTRY_VERIFY(!list->isVisible() && rows->isVisible());
        QCOMPARE(currentPage(pageModel(page)), QStringLiteral("window"));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(namedItem(page, QStringLiteral("SettingsBack"))));
        QTRY_VERIFY(list->isVisible() && !rows->isVisible());
        view->resize(900, 600);
        QTRY_VERIFY(list->isVisible() && rows->isVisible());
    }

    // Controls write at once; a control that needs another setting can be
    // edited only while that one allows it.
    void controlsWriteAndFollowTheSettingsTheyNeed()
    {
        SettingsFixture f;
        auto& manager = *f.manager;
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        const auto control = [&](const char* id) { return controlOf(page, QLatin1String(id)); };
        const auto pick = [&](const char* id, QVector<Qt::Key> keys) {
            auto* box = control(id);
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
                 openSetting(pageModel(page), QStringLiteral("window.newTabPosition")).value("title").toString());
        auto* delay = control("window.revealDelayMs");
        typeInto(view, delay, QStringLiteral("900 ms")); // The unit is only shown.
        QTRY_COMPARE(manager.behavior().revealDelayMs, 900);
        auto* reveal = control("window.revealDuringDrag");
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(reveal));
        QTRY_VERIFY(!manager.behavior().revealDuringDrag);
        QTRY_VERIFY(!delay->isEnabled());
        QVERIFY(changes.count() >= 5);
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(reveal));
        QTRY_VERIFY(manager.behavior().revealDuringDrag);
        QTRY_VERIFY(delay->isEnabled());
        auto* sidebarWidth = numberField(control("tabs.maximumSidebarTitleWidth"));
        QVERIFY(sidebarWidth);
        for (const bool clip : {true, false}) {
            auto appearance = manager.tabAppearance();
            appearance.clipSidebarTitles = clip;
            QVERIFY(manager.setTabAppearance(appearance));
            QTRY_COMPARE(sidebarWidth->isEnabled(), clip);
        }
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
        appearance.clipSidebarTitles = true;
        QVERIFY(manager.setTabAppearance(appearance));
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        auto* control = controlOf(page, QStringLiteral("tabs.maximumSidebarTitleWidth"));
        auto* field = control ? numberField(control) : nullptr;
        auto* search = namedItem(page, QStringLiteral("SettingsSearch"));
        QVERIFY(field && search);
        const auto width = [&] { return manager.tabAppearance().maximumSidebarTitleWidth; };
        const int other = manager.tabAppearance().minimumTabWidth;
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
        QCOMPARE(manager.tabAppearance().minimumTabWidth, other);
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

    // Typing or stepping a tab width and dragging a title-width slider keep the
    // same page in its group, do not scroll it, and keep its tab fully shown in
    // a strip of many tabs whose widths change.
    void tabWidthEditsKeepThePageAndItsPlace()
    {
        SettingsFixture f(QSize(900, 650), 30);
        auto& manager = *f.manager;
        auto appearance = manager.tabAppearance();
        appearance.clipSidebarTitles = true;
        QVERIFY(manager.setTabAppearance(appearance));
        QPointer<QQuickItem> page = f.open(); QVERIFY(page);
        auto* view = page->window();
        const auto tab = f.tab(page);
        auto* dock = view->contentItem()->findChild<quick::DockSurfaceItem*>(); QVERIFY(dock);
        auto* minControl = controlOf(page, QStringLiteral("tabs.minimumTabWidth"));
        auto* minField = minControl ? numberField(minControl) : nullptr;
        QVERIFY(minField);
        auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
        auto* content = rows->property("contentItem").value<QQuickItem*>();
        rows->setProperty("contentY", minControl->mapToItem(content, QPointF()).y() - 30);
        qreal offset = rows->property("contentY").toReal();
        QVERIFY(offset > 0 && offset < rows->property("contentHeight").toReal() - rows->height());
        const auto settingsShown = [&] {
            quick::arrangeItems(view->contentItem());
            auto* group = dock->group(manager.model().groupForTab(tab));
            if (!group || group->current() != tab) return false;
            auto* item = test::tabItem(group, tab);
            if (!item || !item->isVisible()) return false;
            const QRect shown = QRectF(item->mapToGlobal(QPointF()), item->size()).toRect();
            return group->barRectGlobal().adjusted(-1, -1, 1, 1).contains(shown);
        };
        QTRY_VERIFY(settingsShown());
        const auto unchanged = [&](const char* step) {
            QVERIFY2(page && f.page() == page.data(), step);
            QVERIFY2(qFuzzyCompare(rows->property("contentY").toReal(), offset), step);
            QVERIFY2(settingsShown(), step);
        };
        typeInto(view, minField, QStringLiteral("240"));
        QTRY_COMPARE(manager.tabAppearance().minimumTabWidth, 240);
        unchanged("typing");
        QTest::keyClick(view, Qt::Key_Up);
        QTRY_COMPARE(manager.tabAppearance().minimumTabWidth, 241);
        unchanged("step");

        auto* control = controlOf(page, QStringLiteral("tabs.maximumSidebarTitleWidth"));
        auto* field = control ? numberField(control) : nullptr;
        QQuickItem* slider = nullptr;
        if (control) for (auto* child : control->childItems()) if (child->property("visualPosition").isValid()) slider = child;
        QVERIFY(field && slider);
        offset = rows->property("contentY").toReal();
        const auto width = [&] { return manager.tabAppearance().maximumSidebarTitleWidth; };
        // The slider begins at its value, as far as it reaches.
        const QPoint start = slider->mapToScene(QPointF(slider->property("knobMiddle").toReal(), slider->height() / 2)).toPoint();
        QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, start);
        int last = width();
        for (const int distance : {10, 25, 40}) {
            QTest::mouseMove(view, start + QPoint(distance, 0));
            QTRY_VERIFY(width() > last);
            last = width();
            QVERIFY(slider->property("held").toBool());
            unchanged("dragging");
        }
        QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, start + QPoint(40, 0));
        QTRY_VERIFY(!slider->property("held").toBool());
        unchanged("release");
        QCOMPARE(field->property("value").toInt(), width());
    }

    // A restored layout brings back the built-in page, without the host's
    // factory, with the current settings.
    // Opening the settings again finds that page.
    void restoredPageShowsTheSavedValues()
    {
        WindowManager original;
        const auto window = original.createWindow();
        original.showSettings(window);
        auto behavior = original.behavior();
        behavior.revealDelayMs = 1100;
        behavior.newTabPosition = NewTabPosition::Beginning;
        WindowManager restored;
        restored.setBehavior(behavior);
        QuickWorkspace workspace(restored);
        int creations = 0;
        workspace.setContentFactory([&](const TabOptions&, PaneId) { ++creations; return new QQuickItem; });
        QVERIFY(restored.restoreLayout(original.saveLayout()));
        QQuickItem* page = nullptr;
        QTRY_VERIFY(workspace.window(window) && (page = namedItem(workspace.window(window)->contentItem(), QStringLiteral("SettingsPage"))));
        QCOMPARE(restored.model().tabs().size(), 1);
        QCOMPARE(restored.behavior().newTabPosition, NewTabPosition::Beginning);
        QCOMPARE(restored.behavior().revealDelayMs, 1100);
        auto* position = controlOf(page, QStringLiteral("window.newTabPosition")); QVERIFY(position);
        QCOMPARE(shownValue(position, openSetting(pageModel(page), QStringLiteral("window.newTabPosition"))).toInt(), int(NewTabPosition::Beginning));
        auto* delay = controlOf(page, QStringLiteral("window.revealDelayMs")); QVERIFY(delay);
        QCOMPARE(delay->property("displayText").toString(), QStringLiteral("1100 ms"));
        restored.showSettings(window);
        QCOMPARE(restored.model().tabs().size(), 1);
        QCOMPARE(namedItem(workspace.window(window)->contentItem(), QStringLiteral("SettingsPage")), page);
        QCOMPARE(creations, 0);
    }

    // Settings declared or removed while the page is open, as a script does on
    // load or reload, appear and go away without reopening the page.
    void settingsDeclaredAndRemovedWhileThePageIsOpen()
    {
        SettingsFixture f;
        auto* page = f.open(); QVERIFY(page);
        auto* model = pageModel(page);
        const auto id = QStringLiteral("user.hosts");
        model->search(id);
        QVERIFY(model->results().isEmpty());
        f.manager->settings().add({.category = QStringLiteral("application"), .id = id,
            .title = QStringLiteral("Hosts"), .kind = SettingDefinition::Kind::StringList, .defaultValue = QJsonArray()});
        QCOMPARE(model->results().size(), 1);
        QVERIFY(controlOf(page, id));
        f.manager->settings().remove(id);
        QVERIFY(model->results().isEmpty());
        QTRY_VERIFY(!namedItem(page, QStringLiteral("SettingRow/") + id));
    }

    void anActionRunsAndTellsWhatItChanged()
    {
        SettingsFixture f;
        int runs = 0;
        bool running = false;
        const auto id = QStringLiteral("user.agent");
        f.manager->settings().addAction({.category = QStringLiteral("application"), .id = id, .title = QStringLiteral("Agent"),
            .description = [&running] { return running ? QStringLiteral("Running") : QStringLiteral("Stopped"); },
            .button = QStringLiteral("Start"), .run = [&runs] { ++runs; },
            .enabled = [&running] { return !running; }});
        auto* page = f.open(); QVERIFY(page);
        openSetting(pageModel(page), id);
        auto* row = namedItem(page, QStringLiteral("SettingRow/") + id); QVERIFY(row);
        auto* button = controlOf(page, id); QVERIFY(button && button->isEnabled());
        QCOMPARE(row->property("detail").toString(), QStringLiteral("Stopped"));
        QTest::mouseClick(page->window(), Qt::LeftButton, Qt::NoModifier, centre(button));
        QCOMPARE(runs, 1);
        running = true;
        f.manager->settings().refreshActions();
        QTRY_COMPARE(row->property("detail").toString(), QStringLiteral("Running"));
        QVERIFY(!button->isEnabled());
        f.manager->settings().removeAction(id);
        QTRY_VERIFY(!namedItem(page, QStringLiteral("SettingRow/") + id));
    }

    void settingNotificationsMayCloseThePageOrTheHost_data()
    {
        QTest::addColumn<QString>("setting"); QTest::addColumn<bool>("host");
        // One setting for each kind of control; they share the write itself.
        for (const auto* id : {"window.revealDuringDrag", "window.newTabPosition", "window.revealDelayMs", "tabs.maximumSidebarTitleWidth"})
            for (const bool host : {false, true})
                QTest::addRow("%s-%s", id, host ? "host" : "tab") << QString::fromLatin1(id) << host;
    }
    // The host may close the page's tab, or take the whole workspace and
    // manager away, inside the notice of a setting edited on the page. The
    // value is written once and the page goes without a crash.
    void settingNotificationsMayCloseThePageOrTheHost()
    {
        QFETCH(QString, setting); QFETCH(bool, host);
        SettingsFixture f;
        auto appearance = f.manager->tabAppearance();
        appearance.clipSidebarTitles = true; // The width can be edited.
        QVERIFY(f.manager->setTabAppearance(appearance));
        QPointer<QQuickItem> page = f.open(); QVERIFY(page);
        QPointer<QQuickWindow> view = page->window();
        QPointer<quick::SettingsPageModel> model = pageModel(page);
        const auto entry = openSetting(model, setting);
        const int index = entry.value("setting").toInt();
        QVERIFY2(model->editable().at(index).toBool(), qPrintable(setting));
        const auto kind = entry.value("kind").toString();
        QPointer<QQuickItem> control = controlOf(page, setting);
        QVERIFY(control);
        const auto current = model->values().at(index);
        QVariant target;
        int choice = -1;
        if (kind == QStringLiteral("toggle")) target = !current.toBool();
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
        } else if (kind == QStringLiteral("choice")) {
            QVERIFY(QMetaObject::invokeMethod(control, "activated", Q_ARG(int, choice)));
        } else {
            QVERIFY(QMetaObject::invokeMethod(numberField(control), "edited", Q_ARG(double, target.toDouble())));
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
        appearance.clipSidebarTitles = true;
        QVERIFY(manager.setTabAppearance(appearance));
        auto* page = f.open(); QVERIFY(page);
        auto* view = page->window();
        auto* model = pageModel(page);
        auto* rows = namedItem(page, QStringLiteral("SettingsRows"));
        const auto values = model->values();
        for (const auto* id : {"tabs.centralPlacement", "window.revealDelayMs", "tabs.maximumSidebarTitleWidth", "window.revealDuringDrag"}) {
            auto* control = controlOf(page, QLatin1String(id)); QVERIFY(control);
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
        auto* delay = controlOf(page, QStringLiteral("window.revealDelayMs"));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(delay));
        QTRY_VERIFY(delay->hasActiveFocus());
        const int before = manager.behavior().revealDelayMs;
        QTest::keyClick(view, Qt::Key_Up);
        QTRY_VERIFY(manager.behavior().revealDelayMs > before);
    }

    // If a JSON setting changes elsewhere while its editor dialog is open,
    // saving is refused with a problem message and keeps both the user's draft
    // and the newer external value.
    void jsonDialogRefusesToOverwriteAnExternalChange()
    {
        SettingsFixture f;
        auto& manager = *f.manager;
        auto* page = f.open(); QVERIFY(page);
        const auto original = manager.tabAppearance();
        auto external = original;
        external.colors = {original.colors.first()};
        external.colors.first().id = QStringLiteral("external");
        auto local = original;
        local.colors = {original.colors.first()};
        local.colors.first().id = QStringLiteral("local");

        auto* button = controlOf(page, QStringLiteral("tabs.colors")); QVERIFY(button);
        QTest::mouseClick(page->window(), Qt::LeftButton, Qt::NoModifier, centre(button));
        QPointer<QQuickWindow> dialog = dialogWindow(QStringLiteral("SettingDialog"));
        QVERIFY(dialog);
        auto* root = dialog->contentItem();
        auto* text = namedItem(root, QStringLiteral("text"));
        auto* accept = namedItem(root, QStringLiteral("DialogAccept"));
        auto* problem = namedItem(root, QStringLiteral("DialogProblem"));
        QVERIFY(text && accept && problem);

        const QString draft = tabColorsText(local);
        text->setProperty("text", draft);
        QVERIFY(QMetaObject::invokeMethod(text, "textEdited"));
        QTRY_VERIFY(accept->isEnabled());

        QVERIFY(manager.setTabAppearance(external));
        QVERIFY(QMetaObject::invokeMethod(accept, "clicked"));
        QCoreApplication::processEvents();
        QVERIFY(dialog && dialog->isVisible());
        QTRY_VERIFY(!problem->property("text").toString().isEmpty());
        QVERIFY(!accept->isEnabled());
        QCOMPARE(text->property("text").toString(), draft);
        QCOMPARE(manager.tabAppearance(), external);
    }

    // Settings navigation (Alt+Left/Right) wins over split-pane focus while
    // history exists, and search/results Escape wins over fullscreen exit.
    void settingsKeysWinOverWindowShortcuts()
    {
        SettingsFixture f(QSize(1240, 640));
        auto& manager = *f.manager;
        auto* leftPage = f.open(); QVERIFY(leftPage);
        auto* view = leftPage->window();
        const auto tab = f.tab(leftPage);
        const auto firstPane = manager.model().tab(tab)->activePane;
        QVERIFY(manager.execute(QStringLiteral("pane.split.right"), {}, f.window));
        const auto secondPane = manager.model().tab(tab)->activePane;
        QVERIFY(secondPane != firstPane);
        QQuickItem* rightPage = nullptr;
        QTRY_VERIFY((rightPage = f.workspace->content(secondPane)) && rightPage->width() >= 560);

        auto* rightModel = pageModel(rightPage);
        QCOMPARE(currentPage(rightModel), QStringLiteral("application"));
        QQuickItem* tabsItem = nullptr;
        QTRY_VERIFY((tabsItem = namedItem(rightPage, QStringLiteral("SettingsPage/tabs"))));
        QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, centre(tabsItem));
        QTRY_COMPARE(currentPage(rightModel), QStringLiteral("tabs"));
        QCOMPARE(manager.context(f.window).pane, secondPane);

        QTest::keyClick(view, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(currentPage(rightModel), QStringLiteral("application"));
        QCOMPARE(manager.context(f.window).pane, secondPane);

        QTest::keyClick(view, Qt::Key_Right, Qt::AltModifier);
        QTRY_COMPARE(currentPage(rightModel), QStringLiteral("tabs"));
        QCOMPARE(manager.context(f.window).pane, secondPane);

        QTest::keyClick(view, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(currentPage(rightModel), QStringLiteral("application"));
        QVERIFY(!rightModel->canGoBack());
        QTest::keyClick(view, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(manager.context(f.window).pane, firstPane);

        QVERIFY(manager.setViewMode(f.window, ViewMode::WindowFullscreen));
        QTRY_COMPARE(manager.viewMode(f.window), ViewMode::WindowFullscreen);
        auto* search = namedItem(leftPage, QStringLiteral("SettingsSearch"));
        auto* results = namedItem(leftPage, QStringLiteral("SettingsResults"));
        QVERIFY(search && results);
        search->forceActiveFocus(Qt::ShortcutFocusReason);
        QTRY_VERIFY(search->hasActiveFocus());
        search->setProperty("text", QStringLiteral("sticky"));
        QTRY_VERIFY(results->isVisible());
        QTest::keyClick(view, Qt::Key_Down);
        QTRY_VERIFY(results->hasActiveFocus());

        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(search->hasActiveFocus());
        QCOMPARE(manager.viewMode(f.window), ViewMode::WindowFullscreen);
        QCOMPARE(search->property("text").toString(), QStringLiteral("sticky"));

        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_VERIFY(search->property("text").toString().isEmpty());
        QCOMPARE(manager.viewMode(f.window), ViewMode::WindowFullscreen);

        QTest::keyClick(view, Qt::Key_Escape);
        QTRY_COMPARE(manager.viewMode(f.window), ViewMode::Normal);
    }

    // Menu and Shift+F10 on a focused control open the same row menu as a
    // right click.
    void keyboardOpensRowContextMenu_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<Qt::KeyboardModifiers>("modifiers");
        QTest::newRow("Menu") << int(Qt::Key_Menu) << Qt::KeyboardModifiers(Qt::NoModifier);
        QTest::newRow("Shift+F10") << int(Qt::Key_F10) << Qt::KeyboardModifiers(Qt::ShiftModifier);
    }

    void keyboardOpensRowContextMenu()
    {
        QFETCH(int, key);
        QFETCH(Qt::KeyboardModifiers, modifiers);
        SettingsFixture f;
        auto& manager = *f.manager;
        auto* page = f.open(); QVERIFY(page);
        const auto id = QStringLiteral("window.revealDelayMs");
        auto* control = controlOf(page, id); QVERIFY(control);
        const int usual = WindowBehavior().revealDelayMs;
        QVERIFY(manager.settings().setValue(id, usual + 100));
        auto* menu = page->findChild<QObject*>(QStringLiteral("SettingMenu")); QVERIFY(menu);

        control->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(control->hasActiveFocus());
        QTest::keyClick(page->window(), Qt::Key(key), modifiers);
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(menu->property("setting").toInt(), openSetting(pageModel(page), id).value("setting").toInt());

        QQuickItem* reset = nullptr;
        QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, reset), Q_ARG(int, 0));
        QVERIFY(reset && QMetaObject::invokeMethod(reset, "triggered") && QMetaObject::invokeMethod(menu, "close"));
        QTRY_COMPARE(manager.behavior().revealDelayMs, usual);
    }

    // With reduced motion (the test default), pointing out a setting row shows
    // its highlight immediately at full opacity.
    void reducedMotionHighlightsRowImmediately()
    {
        SettingsFixture f;
        auto* page = f.open(); QVERIFY(page);
        const auto id = QStringLiteral("window.revealDelayMs");
        QVERIFY(controlOf(page, id));
        auto* row = namedItem(page, QStringLiteral("SettingRow/") + id); QVERIFY(row);
        auto* glow = row->property("glow").value<QQuickItem*>(); QVERIFY(glow);
        QCOMPARE(glow->opacity(), 0.0);
        QVERIFY(QMetaObject::invokeMethod(row, "pointOut"));
        QCOMPARE(glow->opacity(), 1.0);
    }
};

WINDOW_SYSTEM_TEST_MAIN(QuickSettingsTest, "quick-settings", Gui)
#include "quick_settings_test.moc"
