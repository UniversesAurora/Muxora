// SPDX-License-Identifier: MIT
#pragma once

#include "settings/shortcut_list.hpp"
#include <window_system/dialog_request.hpp>
#include <glass_ui/list_model.hpp>

#include <QJsonObject>
#include <QPointer>
#include <QVariantList>
#include <qqmlintegration.h>

class QQuickItem;

namespace window_system { class WindowManager; }

namespace window_system::quick {

// The lines of the shortcuts page: what a search finds in one category, in
// the order chosen, kept up with the registry. Editing opens dialogs.
class ShortcutsPageModel final : public glass_ui::ListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the Quick workspace")
    // {title}: all commands, those changed, and one for each category.
    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged)
    Q_PROPERTY(int category READ category WRITE setCategory NOTIFY categoryChanged)
    Q_PROPERTY(QString sortRole READ sortRole NOTIFY sorted)
    Q_PROPERTY(bool sortDescending READ sortDescending NOTIFY sorted)
    Q_PROPERTY(QVariantList columns READ columns NOTIFY columnsChanged)
    // The selected row, -1 for none. It stays the same binding whatever is shown.
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY updated)
    // Whether the user chooses which shortcuts go before other programs.
    Q_PROPERTY(bool choosesPriority READ choosesPriority NOTIFY choosesPriorityChanged)
    // Whether the host lets the user open the file of the shortcuts.
    Q_PROPERTY(bool hasFile READ hasFile NOTIFY categoriesChanged)
public:
    using OpenDialog = std::function<void(DialogRequest)>;
    ShortcutsPageModel(WindowManager& manager, OpenDialog openDialog, QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(rows_.size()); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QVariantList categories() const;
    int category() const { return category_; }
    void setCategory(int category);
    QString sortRole() const { return sortRole_; }
    bool sortDescending() const { return sortDescending_; }
    QVariantList columns() const { return columns_; }
    Q_INVOKABLE void setColumns(const QVariantList& columns);
    int current() const;
    void setCurrent(int row);
    bool choosesPriority() const;
    bool hasFile() const;

    Q_INVOKABLE void search(const QString& query);
    Q_INVOKABLE void sort(const QString& role, bool descending);
    // Each for one row.
    Q_INVOKABLE void edit(int row);
    Q_INVOKABLE void add(int row);
    Q_INVOKABLE void remove(int row);
    Q_INVOKABLE void reset(int row);
    Q_INVOKABLE void togglePriority(int row);
    Q_INVOKABLE void copyRule(int row) const;
    Q_INVOKABLE void copyCommand(int row) const;
    // A search for all with the keys of this row.
    Q_INVOKABLE QString sameKeys(int row) const;

    Q_INVOKABLE void openFile();
    Q_INVOKABLE void showDefaults();

signals:
    void categoriesChanged();
    void categoryChanged();
    void choosesPriorityChanged();
    void sorted();
    void columnsChanged();
    // A binding was stored; its row.
    void stored(int row);

private:
    enum Role { Title = Qt::UserRole, Command, Arguments, Shortcut, When, Source, Bound, Changed, Clash, Priority };
    void loadTableState(bool notify);
    void saveTableState();
    QVector<ShortcutRow> found() const;
    QKeySequence keys(const ShortcutRow& row) const;
    void restart();
    void refresh();
    void updateCategories();
    void openEditor(const QString& command, int binding);
    QPointer<WindowManager> manager_;
    OpenDialog openDialog_;
    QVector<ShortcutRow> rows_;
    QStringList categories_; // Their identities.
    int category_ = 0;
    QString command_; // The selected one,
    int binding_ = -1; // and which of its bindings.
    QString query_;
    QString sortRole_ = QStringLiteral("shortcut"); // Those with one come first.
    bool sortDescending_ = false;
    QVariantList columns_;
    QJsonObject lastSavedTable_;
};

[[nodiscard]] QQuickItem* createShortcutsContent(WindowManager& manager, ShortcutsPageModel::OpenDialog openDialog);

} // namespace window_system::quick
