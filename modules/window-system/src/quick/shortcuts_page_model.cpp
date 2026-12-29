// SPDX-License-Identifier: MIT
#include "shortcuts_page_model.hpp"
#include "localization/display_names.hpp"
#include "qml_scene_component.hpp"
#include "settings/shortcut_priority_settings.hpp"
#include "window_manager_p.hpp"
#include <glass_ui/table_columns.hpp>
#include <window_system/settings_registry.hpp>
#include <window_system/window_manager.hpp>
#include <QClipboard>
#include <QCollator>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <algorithm>

namespace window_system::quick {
namespace {

// Before the categories of the commands.
enum { All, ChangedOnly, FirstCategory };

const QString openFileCommand = QStringLiteral("preferences.openKeybindingsFile");

QString sourceName(BindingSource source)
{
    switch (source) {
    case BindingSource::Default: return QCoreApplication::translate("WindowSystem", "Default");
    case BindingSource::Extension: return QCoreApplication::translate("WindowSystem", "Script");
    case BindingSource::User: return QCoreApplication::translate("WindowSystem", "User");
    }
    Q_UNREACHABLE_RETURN({});
}

const QStringList& shortcutSortRoles()
{
    static const QStringList roles{QStringLiteral("title"), QStringLiteral("shortcut"), QStringLiteral("when"), QStringLiteral("source")};
    return roles;
}

} // namespace

ShortcutsPageModel::ShortcutsPageModel(WindowManager& manager, OpenDialog openDialog, QObject* parent)
    : ListModel(parent), manager_(&manager), openDialog_(std::move(openDialog))
{
    loadTableState(false);
    connect(&manager, &WindowManager::commandsChanged, this, &ShortcutsPageModel::refresh);
    connect(&manager, &WindowManager::layoutChanged, this, [this] {
        if (manager_ && manager_->d->shortcutsTable != lastSavedTable_)
            loadTableState(true);
    });
    connect(&manager.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (!std::ranges::any_of(ids, isShortcutPrioritySetting)) return;
        refresh();
        emit choosesPriorityChanged();
    });
    updateCategories();
    rows_ = found();
}

void ShortcutsPageModel::loadTableState(bool notify)
{
    if (!manager_) return;
    const QJsonObject saved = manager_->d->shortcutsTable;
    lastSavedTable_ = saved;
    QVariantList parsed;
    for (const QJsonValue& item : saved.value(QStringLiteral("columns")).toArray())
        if (item.isObject()) parsed.append(item.toObject().toVariantMap());
    const QVariantList nextColumns = glass_ui::normalizeTableColumns(parsed, QStringLiteral("title"));
    const QJsonValue rawRole = saved.value(QStringLiteral("sortRole"));
    const QJsonValue rawDesc = saved.value(QStringLiteral("sortDescending"));
    const auto [nextRole, nextDesc] = glass_ui::normalizeTableSort(
        rawRole.isString() ? rawRole.toString() : QString(), rawDesc.isBool() && rawDesc.toBool(),
        shortcutSortRoles(), QStringLiteral("shortcut"));
    const bool colsChanged = std::exchange(columns_, nextColumns) != nextColumns;
    const bool sortDiff = sortRole_ != nextRole || sortDescending_ != nextDesc;
    sortRole_ = nextRole;
    sortDescending_ = nextDesc;
    if (!notify) return;
    if (colsChanged) emit columnsChanged();
    if (sortDiff) {
        emit sorted();
        restart();
    }
}

QHash<int, QByteArray> ShortcutsPageModel::roleNames() const
{
    return {{Title, "title"}, {Command, "command"}, {Arguments, "arguments"}, {Shortcut, "shortcut"}, {When, "when"},
        {Source, "source"}, {Bound, "bound"}, {Changed, "changed"}, {Clash, "clash"}, {Priority, "priority"}};
}

QVariant ShortcutsPageModel::data(const QModelIndex& index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid)) return {};
    const auto& row = rows_.at(index.row());
    switch (role) {
    case Title: return row.title;
    case Command: return row.command;
    case Arguments: return row.arguments;
    case Shortcut: return row.shortcut;
    case When: return row.when;
    case Source: return row.binding < 0 ? QString() : sourceName(row.source);
    case Bound: return row.binding >= 0;
    case Changed: return row.changed;
    case Clash: return row.clash;
    case Priority: return row.priority;
    default: return {};
    }
}

QVariantList ShortcutsPageModel::categories() const
{
    QVariantList result{QVariantMap{{"title", QCoreApplication::translate("WindowSystem", "All Commands")}},
        QVariantMap{{"title", QCoreApplication::translate("WindowSystem", "Changed")}}};
    for (const auto& identity : categories_)
        result.append(QVariantMap{{"title", commandCategoryDisplayName(identity.isEmpty() ? QStringLiteral("other") : identity)}});
    return result;
}

void ShortcutsPageModel::updateCategories()
{
    QStringList categories;
    if (manager_) for (const auto& command : manager_->commands().commands())
        if (!categories.contains(command.category)) categories.append(command.category);
    if (categories == categories_) return;
    const auto shown = categories_.value(category_ - FirstCategory);
    categories_ = std::move(categories);
    if (category_ >= FirstCategory) {
        category_ = categories_.contains(shown) ? FirstCategory + int(categories_.indexOf(shown)) : int(All);
        emit categoryChanged();
    }
    emit categoriesChanged();
}

bool ShortcutsPageModel::hasFile() const { return manager_ && manager_->commands().find(openFileCommand); }

bool ShortcutsPageModel::choosesPriority() const { return manager_ && choosesShortcutPriority(manager_->settings()); }

QKeySequence ShortcutsPageModel::keys(const ShortcutRow& row) const
{
    return manager_->commands().bindings(row.command).value(row.binding).sequence;
}

QVector<ShortcutRow> ShortcutsPageModel::found() const
{
    if (!manager_) return {};
    auto rows = shortcutRows(manager_->commands(), query_);
    if (category_ == ChangedOnly) erase_if(rows, [](const ShortcutRow& row) { return !row.changed; });
    else if (category_ >= FirstCategory)
        erase_if(rows, [&](const ShortcutRow& row) { return row.category != categories_.at(category_ - FirstCategory); });

    for (auto& row : rows) row.priority = !keys(row).isEmpty() && hasPriority(manager_->settings(), keys(row));

    const auto key = [this](const ShortcutRow& row) {
        if (sortRole_ == QStringLiteral("shortcut")) return row.shortcut;
        if (sortRole_ == QStringLiteral("when")) return row.when;
        if (sortRole_ == QStringLiteral("source")) return row.binding < 0 ? QString() : sourceName(row.source);
        return row.title;
    };
    QCollator order;
    order.setCaseSensitivity(Qt::CaseInsensitive);
    order.setNumericMode(true);
    std::ranges::stable_sort(rows, [&](const ShortcutRow& left, const ShortcutRow& right) {
        const auto a = key(left), b = key(right);
        if (a.isEmpty() != b.isEmpty()) return b.isEmpty(); // Last either way.
        if (const int difference = order.compare(a, b)) return sortDescending_ ? difference > 0 : difference < 0;
        return order.compare(left.title, right.title) < 0;
    });
    return rows;
}

void ShortcutsPageModel::restart()
{
    beginResetModel();
    rows_ = found();
    endResetModel();
    emit updated();
}

int ShortcutsPageModel::current() const
{
    int current = -1;
    for (int row = 0; row < rows_.size(); ++row) {
        if (rows_.at(row).command != command_) continue;
        if (rows_.at(row).binding == binding_) return row;
        current = row; // Another of the command, when that one is gone.
    }
    return current;
}

void ShortcutsPageModel::setCurrent(int row)
{
    command_ = row < 0 ? QString() : rows_.at(row).command;
    binding_ = row < 0 ? -1 : rows_.at(row).binding;
}

void ShortcutsPageModel::refresh()
{
    updateCategories();
    // A command that lost its last binding, or got its first, keeps its row.
    update(rows_, found(), [](const ShortcutRow& left, const ShortcutRow& right) {
        return left.command == right.command && std::max(0, left.binding) == std::max(0, right.binding);
    });
}

void ShortcutsPageModel::setCategory(int category)
{
    if (category == category_) return;
    category_ = category;
    emit categoryChanged();
    restart();
}

void ShortcutsPageModel::search(const QString& query)
{
    query_ = query;
    restart();
}

void ShortcutsPageModel::sort(const QString& role, bool descending)
{
    if (!shortcutSortRoles().contains(role)) return;
    if (sortRole_ == role && sortDescending_ == descending) return;
    sortRole_ = role;
    sortDescending_ = descending;
    saveTableState();
    emit sorted();
    restart();
}

void ShortcutsPageModel::setColumns(const QVariantList& columns)
{
    const QVariantList normalized = glass_ui::normalizeTableColumns(columns, QStringLiteral("title"));
    if (columns_ == normalized) return;
    columns_ = normalized;
    saveTableState();
    emit columnsChanged();
}

void ShortcutsPageModel::saveTableState()
{
    if (!manager_) return;
    QJsonArray cols;
    for (const QVariant& item : std::as_const(columns_))
        cols.append(QJsonObject::fromVariantMap(item.toMap()));
    lastSavedTable_ = manager_->d->shortcutsTable = QJsonObject{
        {QStringLiteral("columns"), cols},
        {QStringLiteral("sortRole"), sortRole_},
        {QStringLiteral("sortDescending"), sortDescending_},
    };
    emit manager_->layoutChanged();
}

void ShortcutsPageModel::edit(int row) { openEditor(rows_.at(row).command, rows_.at(row).binding); }
void ShortcutsPageModel::add(int row) { openEditor(rows_.at(row).command, -1); }

void ShortcutsPageModel::openEditor(const QString& id, int binding)
{
    const auto* command = manager_ ? manager_->commands().find(id) : nullptr;
    if (!command) return;
    const bool sequence = id == QStringLiteral("runCommands");
    ShortcutDraft draft{.command = id, .binding = binding, .original = manager_->commands().bindings(id).value(binding)};
    const auto drafted = [draft](const QVariantMap& values) {
        auto result = draft;
        result.sequence = QKeySequence::fromString(values.value(QStringLiteral("ShortcutKeys")).toString(), QKeySequence::PortableText);
        result.when = values.value(QStringLiteral("ShortcutWhen")).toString();
        result.arguments = values.value(QStringLiteral("ShortcutArguments")).toString();
        return result;
    };
    const auto check = [owner = manager_, drafted](const QVariantMap& values) {
        return owner ? checkShortcut(owner->commands(), drafted(values)) : ShortcutCheck{};
    };

    DialogRequest request;
    request.name = QStringLiteral("ShortcutDialog");
    request.title = binding < 0 ? QCoreApplication::translate("WindowSystem", "Add Shortcut") : QCoreApplication::translate("WindowSystem", "Edit Shortcut");
    request.text = command->title.isEmpty() ? id : command->title;
    if (sequence) request.text += QStringLiteral("\n") + QCoreApplication::translate("WindowSystem",
        "Runs the commands listed in args.commands one after the other. Each is an ID, or an object with \"command\" and \"args\".");
    request.fields = {
        {QStringLiteral("ShortcutKeys"), QCoreApplication::translate("WindowSystem", "Shortcut"), DialogField::Kind::Keys,
            draft.original.sequence.toString(QKeySequence::PortableText)},
        {QStringLiteral("ShortcutWhen"), QCoreApplication::translate("WindowSystem", "When"), DialogField::Kind::Text, draft.original.when},
        {QStringLiteral("ShortcutArguments"), QCoreApplication::translate("WindowSystem", "Arguments (JSON)"),
            sequence ? DialogField::Kind::Lines : DialogField::Kind::Text,
            sequence && binding < 0 ? QStringLiteral("{\n    \"commands\": [\n    ]\n}") : shortcutArgumentText(draft.original.args, !sequence)},
    };
    request.acceptable = [check](const QVariantMap& values) { return check(values).binding.has_value(); };
    request.problem = [check](const QVariantMap& values) { return check(values).problem; };
    request.note = [check](const QVariantMap& values) { return check(values).note; };
    request.accepted = [self = QPointer(this), check, draft](const QVariantMap& values) {
        const auto result = check(values);
        if (!self || !self->manager_ || !result.binding) return;
        auto bindings = self->manager_->commands().bindings(draft.command);
        const int at = draft.binding < 0 ? int(bindings.size()) : draft.binding;
        if (draft.binding < 0) bindings.append(*result.binding);
        else bindings[at] = *result.binding;
        self->manager_->commands().setBindings(draft.command, std::move(bindings));
        if (!self) return;
        for (int row = 0; row < self->rows_.size(); ++row)
            if (self->rows_.at(row).command == draft.command && self->rows_.at(row).binding == at) return emit self->stored(row);
    };
    openDialog_(std::move(request));
}

void ShortcutsPageModel::remove(int row)
{
    const auto line = rows_.at(row);
    if (manager_ && line.binding >= 0) manager_->commands().removeBinding(line.command, line.binding);
}

void ShortcutsPageModel::reset(int row)
{
    if (!manager_) return;
    const auto command = rows_.at(row).command;
    manager_->commands().setBindings(command, manager_->commands().defaultBindings(command));
}

void ShortcutsPageModel::togglePriority(int row)
{
    const auto line = rows_.at(row);
    if (manager_ && line.binding >= 0) setShortcutPriority(manager_->settings(), keys(line), !line.priority);
}

void ShortcutsPageModel::copyRule(int row) const
{
    const auto& line = rows_.at(row);
    if (manager_ && line.binding >= 0)
        QGuiApplication::clipboard()->setText(shortcutRuleText(line.command, manager_->commands().bindings(line.command).value(line.binding)));
}

void ShortcutsPageModel::copyCommand(int row) const { QGuiApplication::clipboard()->setText(rows_.at(row).command); }
QString ShortcutsPageModel::sameKeys(int row) const { return QLatin1Char('"') + rows_.at(row).shortcut + QLatin1Char('"'); }
void ShortcutsPageModel::openFile() { if (manager_) manager_->execute(openFileCommand); }

void ShortcutsPageModel::showDefaults()
{
    if (!manager_) return;
    QStringList rules;
    for (const auto& command : manager_->commands().commands())
        for (const auto& binding : manager_->commands().defaultBindings(command.id)) rules.append(QStringLiteral("    ") + shortcutRuleText(command.id, binding));
    DialogRequest request;
    request.name = QStringLiteral("DefaultShortcuts");
    request.title = QCoreApplication::translate("WindowSystem", "Default Shortcuts");
    DialogField text{QStringLiteral("DefaultShortcutRules"), {}, DialogField::Kind::Lines,
        QStringLiteral("[\n") + rules.join(QStringLiteral(",\n")) + QStringLiteral("\n]")};
    text.readOnly = true;
    request.fields = {text};
    request.cancellable = false;
    request.minimumSize = QSize(720, 480);
    openDialog_(std::move(request));
}

QQuickItem* createShortcutsContent(WindowManager& manager, ShortcutsPageModel::OpenDialog openDialog)
{
    auto* model = new ShortcutsPageModel(manager, std::move(openDialog));
    auto* view = qobject_cast<QQuickItem*>(sceneComponent(SceneComponent::ShortcutsPage)
        .createWithInitialProperties({{"page", QVariant::fromValue(model)}}));
    Q_ASSERT(view);
    QQmlEngine::setObjectOwnership(view, QQmlEngine::CppOwnership);
    model->setParent(view);
    view->setObjectName(QStringLiteral("ShortcutsPage"));
    return view;
}

} // namespace window_system::quick
