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
#include <QScopeGuard>
#include <algorithm>
#include <memory>
#include <ranges>

namespace window_system::quick {
namespace {

QString pageId(const QString& category) { return category.section(QLatin1Char('/'), 0, 0); }

QVariantMap describe(const SettingDescription& setting, int index)
{
    QVariantList choices;
    for (const auto& choice : setting.choices)
        choices.append(QVariantMap{{"label", choice.label}, {"value", choice.value}, {"color", choice.color}});
    static const char* kinds[] = {"toggle", "choice", "integer", "real", "text", "slider", "json", "color", "action"};
    // What a JSON text may hold is explained where it is written.
    return {{"setting", index}, {"id", setting.id}, {"title", setting.title},
        {"description", setting.kind == SettingDescription::Kind::Json ? QString() : setting.description},
        {"kind", kinds[int(setting.kind)]}, {"choices", choices}, {"minimum", setting.minimum}, {"maximum", setting.maximum},
        {"step", setting.step}, {"decimals", setting.decimals}, {"suffix", setting.suffix},
        {"sliderMaximum", setting.sliderMaximum}, {"maximumLength", setting.maximumLength}, {"placeholder", setting.placeholder}, {"button", setting.button}};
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
    if (current_ < 0 || current_ >= pages_.size()) return;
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

void SettingsPageModel::setContent(QVector<SettingCategory> categories, QVector<SettingDescription> settings)
{
    const QString previousPage = current_ >= 0 && current_ < pages_.size() ? pages_.at(current_).id : QString();
    parts_ = std::move(categories);
    pages_.clear();
    std::ranges::copy_if(parts_, std::back_inserter(pages_), [](const auto& category) { return !category.id.contains(QLatin1Char('/')); });
    settings_ = std::move(settings);
    Q_ASSERT(std::ranges::all_of(settings_, [this](const auto& setting) { return std::ranges::find(parts_, setting.category, &SettingCategory::id) != parts_.end(); }));
    const auto kept = std::ranges::find(pages_, previousPage, &SettingCategory::id);
    current_ = pages_.isEmpty() ? -1 : kept != pages_.end() ? int(kept - pages_.begin()) : 0;
    visited_.clear();
    at_ = -1;
    if (current_ >= 0) {
        visited_.append(current_);
        at_ = 0;
    }
    refresh();
    buildSections();
    emit pagesChanged();
    emit currentChanged();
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

void SettingsPageModel::run(int setting)
{
    settings_.at(setting).run();
    refresh();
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
    request.accepted = [this, self = QPointer<SettingsPageModel>(this), write = description.write, text](const QVariantMap& values) {
        write(values.value(text));
        if (self) refresh();
    };
    openDialog_(std::move(request));
}

void SettingsPageModel::arrange(QQuickItem* item) const { arrangeItems(item); }
bool SettingsPageModel::isDefault(int setting) const
{
    const auto& description = settings_.at(setting);
    return description.isDefault ? description.isDefault() : values_.at(setting) == description.defaultValue;
}
void SettingsPageModel::reset(int setting)
{
    const auto& description = settings_.at(setting);
    if (description.enabled && !description.enabled()) return;
    if (!description.reset) {
        write(setting, description.defaultValue);
        return;
    }
    QMetaObject::invokeMethod(this, [this, reset = description.reset] {
        const QPointer<SettingsPageModel> self(this);
        reset();
        if (self) refresh();
    }, Qt::QueuedConnection);
}
void SettingsPageModel::copyId(int setting) const { QGuiApplication::clipboard()->setText(settings_.at(setting).id); }

void SettingsPageModel::refresh()
{
    if (refreshScope_) refreshScope_(true);
    const auto endScope = qScopeGuard([this] { if (refreshScope_) refreshScope_(false); });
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
    QObject::connect(&manager.settings(), &SettingsRegistry::actionsChanged, model, &SettingsPageModel::refresh);
    QObject::connect(&manager, &WindowManager::layoutChanged, model, &SettingsPageModel::refresh);
    if (auto* translations = TranslationManager::applicationInstance())
        QObject::connect(translations, &TranslationManager::requestedLanguageChanged, model, &SettingsPageModel::refresh);
    if (auto* appearance = InterfaceAppearanceController::applicationInstance())
        QObject::connect(appearance, &InterfaceAppearanceController::appearanceChanged, model, &SettingsPageModel::refresh);
    return view;
}

ContentSettingsPage createContentSettingsContent(WindowManager& manager, PaneId pane, ContentSettingsOptions options)
{
    const auto openDialog = [owner = QPointer<WindowManager>(&manager), pane](DialogRequest request) {
        if (!owner) return;
        const auto& model = owner->model();
        const auto* group = model.group(model.groupForTab(model.tabForPane(pane)));
        if (group) owner->openDialog(group->windowId, std::move(request));
    };
    // Snapshot the backing target once per refresh() pass so reading every
    // per-content setting does not repeatedly look up the same session/profile.
    struct Snapshot {
        bool active = false;
        QJsonObject own;
        bool exists = true;
    };
    const auto snapshot = std::make_shared<Snapshot>();
    const auto rawRead = options.read;
    const auto rawExists = options.exists;
    ContentSettingsOptions cached = std::move(options);
    cached.read = [snapshot, rawRead] {
        return snapshot->active ? snapshot->own : (rawRead ? rawRead() : QJsonObject());
    };
    if (rawExists) {
        cached.exists = [snapshot, rawExists] {
            return snapshot->active ? snapshot->exists : rawExists();
        };
    }
    auto* model = new SettingsPageModel(contentSettingCategories(&manager, cached.includes),
                                        describeContentSettings(&manager, cached), openDialog);
    model->setRefreshScope([snapshot, rawRead, rawExists](bool active) {
        snapshot->active = active;
        if (active) {
            snapshot->own = rawRead ? rawRead() : QJsonObject();
            snapshot->exists = !rawExists || rawExists();
        } else {
            snapshot->own = {};
        }
    });
    auto* view = qobject_cast<QQuickItem*>(sceneComponent(SceneComponent::SettingsPage)
        .createWithInitialProperties({{"page", QVariant::fromValue(model)}}));
    Q_ASSERT(view);
    QQmlEngine::setObjectOwnership(view, QQmlEngine::CppOwnership);
    model->setParent(view);
    view->setObjectName(QStringLiteral("ContentSettingsPage"));
    const auto sync = [model = QPointer<SettingsPageModel>(model), owner = QPointer<WindowManager>(&manager), cached](bool forceRebuild) {
        if (!model || !owner) return;
        const auto nextCategories = contentSettingCategories(owner, cached.includes);
        if (nextCategories != model->categories())
            model->setContent(nextCategories, describeContentSettings(owner, cached));
        else if (forceRebuild)
            model->setSettings(describeContentSettings(owner, cached));
        else
            model->refresh();
    };
    QObject::connect(&manager.settings(), &SettingsRegistry::definitionsChanged, model, [sync] { sync(true); });
    QObject::connect(&manager.settings(), &SettingsRegistry::changed, model, &SettingsPageModel::refresh);
    QObject::connect(&manager.settings(), &SettingsRegistry::actionsChanged, model, &SettingsPageModel::refresh);
    return {view, [sync] { sync(false); }};
}

} // namespace window_system::quick
