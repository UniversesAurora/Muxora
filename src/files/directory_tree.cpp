#include "directory_tree.hpp"

#include "local_files.hpp"

#include <QCollator>
#include <QCoreApplication>
#include <QPointer>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

QHash<int, QByteArray> DirectoryTreeModel::roleNames() const
{
    return {{NameRole, "name"}, {DepthRole, "depth"}, {OpenRole, "open"}, {HasChildrenRole, "hasChildren"}, {SymbolRole, "symbol"}};
}

QVariant DirectoryTreeModel::data(const QModelIndex& index, int role) const
{
    const Row& row = rows_[index.row()];
    switch (role) {
    case Qt::DisplayRole:
    case NameRole: return row.name;
    case DepthRole: return row.depth;
    case OpenRole: return row.open;
    case HasChildrenRole: return row.hasChildren;
    case SymbolRole: return row.symbol;
    }
    return {};
}

bool DirectoryTreeModel::hasDrives() const
{
    return LocalFiles::hasDrives && !place_->isServer();
}

QByteArray DirectoryTreeModel::key(const FilePath& path) const
{
    return place_->isServer() ? path.bytes : LocalFiles().nameKey(path.bytes);
}

// From the top to the folder, with both.
QList<FilePath> DirectoryTreeModel::way() const
{
    const FilePath top = hasDrives() && folder_.bytes.startsWith("//") ? LocalFiles::root(folder_) : FilePath{"/"};
    QList<FilePath> way{top};
    if (!folder_.bytes.isEmpty()) {
        for (FilePath step = folder_; step != top; step = step.parent())
            way.insert(1, step);
    }
    return way;
}

void DirectoryTreeModel::setActive(bool active)
{
    active_ = active;
    if (!active_)
        return;
    rebuild();
    if (std::exchange(stale_, false) && place_)
        refresh(place_->id(), {});
}

void DirectoryTreeModel::setLocation(std::shared_ptr<FilePlace> place, const FilePath& folder, bool showsHidden)
{
    if (place != place_ || showsHidden != showsHidden_) {
        children_.clear();
        asked_.clear();
    }
    if (place != place_)
        open_.clear();
    place_ = std::move(place);
    showsHidden_ = showsHidden;
    folder_ = folder.bytes.startsWith('/') ? folder : FilePath(); // Nobody knows where another one is.
    const QList<FilePath> steps = way();
    for (const FilePath& step : steps.first(std::max<qsizetype>(1, steps.size() - 1)))
        open_.insert(key(step));
    if (active_)
        rebuild();
}

void DirectoryTreeModel::refresh(const QString& placeId, const std::optional<FilePath>& folder)
{
    if (!place_ || place_->id() != placeId)
        return;
    if (!active_) {
        stale_ = true;
        return;
    }
    // What is on view stays there until the new list has come.
    QSet<QByteArray> shown;
    for (const Row& row : std::as_const(rows_)) {
        if (row.open)
            shown.insert(key(row.path));
    }
    if (hasDrives())
        shown.insert("/");
    children_.removeIf([&](const auto& known) { return !shown.contains(known.key()); });
    for (const Row& row : std::as_const(rows_)) {
        if (shown.contains(key(row.path)) && (!folder || key(row.path) == key(*folder))) {
            asked_.remove(key(row.path));
            read(row.path);
        }
    }
}

void DirectoryTreeModel::toggle(int row)
{
    const QByteArray folder = key(rows_[row].path);
    if (!open_.remove(folder))
        open_.insert(folder);
    rebuild();
}

int DirectoryTreeModel::collapseOrParent(int row)
{
    if (rows_[row].open) {
        toggle(row);
        return row;
    }
    for (int above = row - 1; above >= 0; --above) {
        if (rows_[above].depth < rows_[row].depth)
            return above;
    }
    return row;
}

int DirectoryTreeModel::expandOrChild(int row)
{
    if (!rows_[row].open && rows_[row].hasChildren) {
        toggle(row);
        return row;
    }
    return row + 1 < rows_.size() && rows_[row + 1].depth > rows_[row].depth ? row + 1 : row;
}

void DirectoryTreeModel::read(const FilePath& folder)
{
    const QByteArray id = key(folder);
    if (asked_.contains(id))
        return;
    asked_.insert(id);
    jobs_.add([self = QPointer(this), place = place_, folder, id, showsHidden = showsHidden_](const std::stop_token& stop) {
        QList<std::pair<QCollatorSortKey, FilePath>> found;
        QCollator order;
        order.setNumericMode(true);
        order.setCaseSensitivity(Qt::CaseInsensitive);
        FileError error;
        bool listed = false;
        for (int attempt = 0; attempt < 2 && !listed && !stop.stop_requested(); ++attempt) {
            found.clear();
            const auto files = place->open(stop, &error);
            if (!files)
                break;
            listed = files->list(folder, [&](const QList<FileInfo>& infos) {
                for (const FileInfo& info : infos) {
                    if ((info.kind == FileInfo::Kind::Directory || info.leadsToDirectory) && (showsHidden || !info.hidden))
                        found.append({order.sortKey(QString::fromUtf8(info.name)), folder.child(info.name)});
                }
                return !stop.stop_requested();
            }, &error);
            if (!listed && error.kind != FileError::Kind::Lost)
                break;
        }
        if (stop.stop_requested())
            return;
        std::ranges::sort(found, [](const auto& a, const auto& b) { return a.first < b.first; });
        QList<FilePath> folders; // None when it cannot be read.
        if (listed)
            std::ranges::transform(found, std::back_inserter(folders), [](const auto& one) { return one.second; });
        QMetaObject::invokeMethod(qApp, [self, place, id, showsHidden, folders] {
            if (!self || self->place_ != place || self->showsHidden_ != showsHidden)
                return;
            self->asked_.remove(id);
            self->children_.insert(id, folders);
            if (self->active_)
                self->rebuild();
        });
    });
}

void DirectoryTreeModel::add(QList<Row>& rows, Row row, QList<FilePath> way)
{
    // Only those below one that is on the way are, too.
    const bool onWay = !way.isEmpty() && key(way.first()) == key(row.path);
    if (onWay)
        way.removeFirst();
    else
        way.clear();
    if (onWay && way.isEmpty() && !folder_.bytes.isEmpty())
        current_ = int(rows.size());
    row.open = open_.contains(key(row.path));
    const auto children = children_.constFind(key(row.path));
    row.hasChildren = children == children_.cend() || !children->isEmpty() || !way.isEmpty();
    rows.append(row);
    if (row.open)
        addChildren(rows, row.path, row.depth + 1, u"folder"_s, way);
}

void DirectoryTreeModel::addChildren(QList<Row>& rows, const FilePath& folder, int depth, const QString& symbol, const QList<FilePath>& way)
{
    const auto known = children_.constFind(key(folder));
    if (known == children_.cend())
        read(folder);
    QList<FilePath> folders = known == children_.cend() ? QList<FilePath>() : *known;
    // The one the user is in shows as well when it is hidden or its parent cannot be read.
    if (!way.isEmpty() && std::ranges::none_of(folders, [&](const FilePath& one) { return key(one) == key(way.first()); }))
        folders.append(way.first());
    for (const FilePath& one : std::as_const(folders))
        add(rows, {.path = one, .name = QString::fromUtf8(one.name()), .symbol = symbol, .depth = depth}, way);
}

void DirectoryTreeModel::rebuild()
{
    if (!place_)
        return;
    const int before = std::exchange(current_, -1);
    QList<Row> next;
    QList<FilePath> steps = way();
    const FilePath top = steps.first();
    if (hasDrives() && top.bytes == "/") {
        steps.removeFirst();
        addChildren(next, top, 0, u"drive"_s, steps);
    } else {
        add(next, {.path = top, .name = place_->text(top), .symbol = hasDrives() ? u"drive"_s : place_->isServer() ? u"server"_s : u"computer"_s}, steps);
    }

    // Only what is different, so that the list keeps its place.
    const auto [oldFrom, newFrom] = std::ranges::mismatch(rows_, next);
    const qsizetype from = oldFrom - rows_.begin();
    qsizetype oldEnd = rows_.size();
    qsizetype newEnd = next.size();
    while (oldEnd > from && newEnd > from && rows_[oldEnd - 1] == next[newEnd - 1]) {
        --oldEnd;
        --newEnd;
    }
    const qsizetype both = std::min(oldEnd, newEnd);
    if (oldEnd > both) {
        beginRemoveRows({}, int(both), int(oldEnd) - 1);
        rows_.remove(both, oldEnd - both);
        endRemoveRows();
    } else if (newEnd > both) {
        beginInsertRows({}, int(both), int(newEnd) - 1);
        rows_ = rows_.first(both) + next.sliced(both, newEnd - both) + rows_.sliced(both);
        endInsertRows();
    }
    if (both > from) {
        std::copy(next.cbegin() + from, next.cbegin() + both, rows_.begin() + from);
        emit dataChanged(index(int(from)), index(int(both) - 1));
    }
    if (current_ != before)
        emit currentChanged();
}

} // namespace muxora
