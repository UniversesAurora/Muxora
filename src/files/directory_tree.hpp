#pragma once

#include "common/background_jobs.hpp"
#include "file_place.hpp"

#include <QAbstractListModel>
#include <QHash>
#include <QList>
#include <QSet>
#include <optional>

namespace muxora {

// The folders of a place as the rows of a list. One is only read once it is
// open and somebody looks at the tree.
class DirectoryTreeModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int current READ current NOTIFY currentChanged)

public:
    enum Role { NameRole = Qt::UserRole, DepthRole, OpenRole, HasChildrenRole, SymbolRole };

    using QAbstractListModel::QAbstractListModel;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : int(rows_.size()); }
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] bool active() const { return active_; }
    void setActive(bool active);
    // Opens the way to that folder.
    void setLocation(std::shared_ptr<FilePlace> place, const FilePath& folder, bool showsHidden);
    // Without a folder, everything there.
    void refresh(const QString& placeId, const std::optional<FilePath>& folder);

    [[nodiscard]] int current() const { return current_; } // The row of that folder.
    [[nodiscard]] FilePath pathAt(int row) const { return rows_.value(row).path; }
    Q_INVOKABLE void toggle(int row);
    // As the arrow keys do it. Returns the row to go to.
    Q_INVOKABLE int collapseOrParent(int row);
    Q_INVOKABLE int expandOrChild(int row);

signals:
    void currentChanged();

private:
    struct Row {
        FilePath path;
        QString name;
        QString symbol;
        int depth = 0;
        bool open = false;
        bool hasChildren = true; // As long as nobody knows.
        bool operator==(const Row&) const = default;
    };

    [[nodiscard]] bool hasDrives() const;
    [[nodiscard]] QByteArray key(const FilePath& path) const;
    [[nodiscard]] QList<FilePath> way() const;
    void read(const FilePath& folder);
    void rebuild();
    void add(QList<Row>& rows, Row row, QList<FilePath> way);
    void addChildren(QList<Row>& rows, const FilePath& folder, int depth, const QString& symbol, const QList<FilePath>& way);

    std::shared_ptr<FilePlace> place_;
    FilePath folder_;
    bool showsHidden_ = false;
    bool active_ = false;
    QHash<QByteArray, QList<FilePath>> children_; // Of those that were read, by key(), like the others.
    QSet<QByteArray> open_;
    QSet<QByteArray> asked_; // Being read.
    bool stale_ = false; // Something has changed while nobody looked.
    QList<Row> rows_;
    int current_ = -1;
    BackgroundJobs jobs_;
};

} // namespace muxora
