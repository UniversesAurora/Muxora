// SPDX-License-Identifier: MIT
#include "settings_page_model.hpp"
#include "qml_scene_component.hpp"
#include "shortcuts_page_model.hpp"
#include <window_system/interface_appearance.hpp>
#include <window_system/localization.hpp>
#include <window_system/window_manager.hpp>
#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <algorithm>
#include <ranges>

namespace window_system::quick {
namespace {

QString pageId(const QString& category) { return category.section(QLatin1Char('/'), 0, 0); }

QVariantMap describe(const SettingDescription& setting, int index)
{
    QVariantList choices;
    for (const auto& choice : setting.choices)
        choices.append(QVariantMap{{"label", choice.label}, {"value", choice.value}, {"color", choice.color}});
    static const char* kinds[] = {"toggle", "choice", "integer", "real", "text", "slider", "json", "color"};
    // What a JSON text may hold is explained where it is written.
    return {{"setting", index}, {"id", setting.id}, {"title", setting.title},
        {"description", setting.kind == SettingDescription::Kind::Json ? QString() : setting.description},
        {"kind", kinds[int(setting.kind)]}, {"choices", choices}, {"minimum", setting.minimum}, {"maximum", setting.maximum},
        {"step", setting.step}, {"decimals", setting.decimals}, {"suffix", setting.suffix},
        {"sliderMaximum", setting.sliderMaximum}, {"maximumLength", setting.maximumLength}, {"placeholder", setting.placeholder}};
}

} // namespace

SettingsPageModel::SettingsPageModel(QVector<SettingCategory> categories, QVector<SettingDescription> settings,
                                     OpenDialog openDialog, QObject* parent)
    : QObject(parent), parts_(std::move(categories)), settings_(std::move(settings)), openDialog_(std::move(openDialog))
{
    std::ranges::copy_if(parts_, std::back_inserter(pages_), [](const auto& category) { return !category.id.contains(QLatin1Char('/')); });
    Q_ASSERT(std::ranges::all_of(settings_, [this](const auto& setting) { return std::ranges::find(parts_, setting.category, &SettingCategory::id) != parts_.end(); }));
    refresh();
    if (!pages_.isEmpty()) open(0);
}

QVariantList SettingsPageModel::pages() const
{
    QVariantList result;
    for (const auto& page : pages_)
        result.append(QVariantMap{{"id", page.id}, {"title", page.title}, {"symbol", page.symbol}, {"color", page.color}});
    return result;
}

int SettingsPageModel::pageOf(const SettingDescription& setting) const
{
    return int(std::ranges::find(pages_, pageId(setting.category), &SettingCategory::id) - pages_.begin());
}

void SettingsPageModel::buildSections()
{
    sections_.clear();
    for (const auto& part : std::as_const(parts_)) {
        if (pageId(part.id) != pages_.at(current_).id) continue;
        QVariantList settings;
        for (int index = 0; index < settings_.size(); ++index)
            if (settings_.at(index).category == part.id) settings.append(describe(settings_.at(index), index));
        if (settings.isEmpty()) continue;
        // The page has its title above already.
        const bool section = part.id != pages_.at(current_).id;
        sections_.append(QVariantMap{{"title", section ? part.title : QString()}, {"description", part.description}, {"settings", settings}});
    }
}

void SettingsPageModel::setSettings(QVector<SettingDescription> settings)
{
    settings_ = std::move(settings);
    refresh();
    buildSections();
    emit sectionsChanged();
    search(query_);
}

void SettingsPageModel::show(int page)
{
    if (page == current_) return;
    current_ = page;
    buildSections();
    emit sectionsChanged();
}

void SettingsPageModel::open(int page)
{
    Q_ASSERT(page >= 0 && page < pages_.size());
    if (page == current_) return;
    visited_.resize(++at_);
    visited_.append(page);
    show(page);
    emit currentChanged();
}

void SettingsPageModel::reveal(int setting)
{
    open(pageOf(settings_.at(setting)));
    emit revealed(setting);
}

void SettingsPageModel::goBack()
{
    if (!canGoBack()) return;
    show(visited_.at(--at_));
    emit currentChanged();
}

void SettingsPageModel::goForward()
{
    if (!canGoForward()) return;
    show(visited_.at(++at_));
    emit currentChanged();
}

void SettingsPageModel::search(const QString& query)
{
    query_ = query;
    const auto words = query.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    results_.clear();
    for (int index = 0; !words.isEmpty() && index < settings_.size(); ++index) {
        const auto& setting = settings_.at(index);
        QStringList place{pages_.at(pageOf(setting)).title};
        if (const auto part = std::ranges::find(parts_, setting.category, &SettingCategory::id); part->id != pageId(part->id)) place << part->title;
        const QString text = place.join(QLatin1Char(' ')) + QLatin1Char(' ') + setting.title + QLatin1Char(' ') + setting.id + QLatin1Char(' ') + setting.description;
        if (std::ranges::all_of(words, [&](const QString& word) { return text.contains(word, Qt::CaseInsensitive); }))
            results_.append(QVariantMap{{"setting", index}, {"title", setting.title}, {"place", place.join(QStringLiteral(" › "))}});
    }
    emit resultsChanged();
}

void SettingsPageModel::write(int setting, const QVariant& value)
{
    const auto& description = settings_.at(setting);
    if (description.enabled && !description.enabled()) return;
    if (value == values_.value(setting)) return;
    // The host may close the page, or take the whole workspace away, in the
    // notice of the change. QML cannot delete a control inside its own signal
    // handler, so the write waits until the handler has returned.
    QMetaObject::invokeMethod(this, [this, write = description.write, value] {
        const QPointer<SettingsPageModel> self(this);
        write(value);
        // The write may change other settings; their controls follow.
        if (self) refresh();
    }, Qt::QueuedConnection);
}

void SettingsPageModel::edit(int setting)
{
    const auto& description = settings_.at(setting);
    const auto text = QStringLiteral("text");
    const QVariant original = description.read();
    DialogRequest request;
    request.name = QStringLiteral("SettingDialog");
    request.title = description.title;
    request.text = description.description;
    request.fields = {{.id = text, .kind = DialogField::Kind::Lines, .value = original}};
    request.acceptText = QCoreApplication::translate("WindowSystem", "Save");
    request.minimumSize = {560, 460};
    request.problem = [problem = description.problem, read = description.read, original, text](const QVariantMap& values) {
        if (read() != original) return QCoreApplication::translate("WindowSystem", "This setting was changed elsewhere meanwhile.");
        return problem(values.value(text).toString());
    };
    request.accepted = [write = description.write, text](const QVariantMap& values) { write(values.value(text)); };
    openDialog_(std::move(request));
}

void SettingsPageModel::arrange(QQuickItem* item) const { arrangeItems(item); }
bool SettingsPageModel::isDefault(int setting) const { return values_.at(setting) == settings_.at(setting).defaultValue; }
void SettingsPageModel::reset(int setting) { write(setting, settings_.at(setting).defaultValue); }
void SettingsPageModel::copyId(int setting) const { QGuiApplication::clipboard()->setText(settings_.at(setting).id); }

void SettingsPageModel::refresh()
{
    QVariantList values, editable;
    for (const auto& setting : std::as_const(settings_)) {
        values.append(setting.read());
        editable.append(!setting.enabled || setting.enabled());
    }
    if (values == values_ && editable == editable_) return;
    values_ = std::move(values);
    editable_ = std::move(editable);
    emit valuesChanged();
}

QQuickItem* createSettingsContent(WindowManager& manager, const TabOptions& options, PaneId pane)
{
    const bool shortcuts = options.contentType == QStringLiteral("window_system.shortcuts");
    if (!shortcuts && options.contentType != QStringLiteral("window_system.settings")) return nullptr;
    const auto currentWindow = [owner = QPointer<WindowManager>(&manager), pane]() -> WindowId {
        if (!owner) return {};
        const auto& model = owner->model();
        const auto* group = model.group(model.groupForTab(model.tabForPane(pane)));
        return group ? group->windowId : WindowId{};
    };
    const auto openDialog = [owner = QPointer<WindowManager>(&manager), currentWindow](DialogRequest request) {
        if (owner) owner->openDialog(currentWindow(), std::move(request));
    };
    if (shortcuts) return createShortcutsContent(manager, openDialog);
    auto* model = new SettingsPageModel(settingCategories(&manager), describeSettings(&manager, currentWindow), openDialog);
    auto* view = qobject_cast<QQuickItem*>(sceneComponent(SceneComponent::SettingsPage)
        .createWithInitialProperties({{"page", QVariant::fromValue(model)}}));
    Q_ASSERT(view);
    QQmlEngine::setObjectOwnership(view, QQmlEngine::CppOwnership);
    model->setParent(view);
    view->setObjectName(QStringLiteral("SettingsPage"));
    // Settings changed elsewhere, from a menu, a script, a file or another page.
    QObject::connect(&manager.settings(), &SettingsRegistry::definitionsChanged, model,
        [model, owner = QPointer<WindowManager>(&manager), currentWindow] {
            if (owner) model->setSettings(describeSettings(owner, currentWindow));
        });
    QObject::connect(&manager.settings(), &SettingsRegistry::changed, model, &SettingsPageModel::refresh);
    QObject::connect(&manager, &WindowManager::layoutChanged, model, &SettingsPageModel::refresh);
    if (auto* translations = TranslationManager::applicationInstance())
        QObject::connect(translations, &TranslationManager::requestedLanguageChanged, model, &SettingsPageModel::refresh);
    if (auto* appearance = InterfaceAppearanceController::applicationInstance())
        QObject::connect(appearance, &InterfaceAppearanceController::appearanceChanged, model, &SettingsPageModel::refresh);
    return view;
}

} // namespace window_system::quick
