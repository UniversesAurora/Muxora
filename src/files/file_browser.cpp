#include "file_browser.hpp"

#include "local_files.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr int idleEvery = 10'000; // Shorter than a server or router waits for a sign of life.

QCollator nameOrder()
{
    QCollator order;
    order.setNumericMode(true);
    order.setCaseSensitivity(Qt::CaseInsensitive);
    return order;
}

} // namespace

struct FileBrowser::Listing {
    std::stop_source stop;
};

FileBrowser::FileBrowser(std::shared_ptr<FilePlace> place, const FilePath& folder, QObject* parent)
    : QAbstractListModel(parent), place_(std::move(place))
{
    idle_.setInterval(idleEvery);
    connect(&idle_, &QTimer::timeout, this, [this] {
        if (files_)
            files_->idle();
    });
    idle_.start();
    open(folder);
}

FileBrowser::~FileBrowser()
{
    if (listing_)
        listing_->stop.request_stop();
}

int FileBrowser::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(shown_.size());
}

QHash<int, QByteArray> FileBrowser::roleNames() const
{
    return {{NameRole, "name"}, {KindRole, "kind"}, {IsFolderRole, "isFolder"}, {LocalPathRole, "localPath"}, {SizeRole, "size"}, {ModifiedRole, "modified"},
            {PermissionsRole, "permissions"}, {OwnerRole, "owner"}, {SelectedRole, "selected"}};
}

QVariant FileBrowser::data(const QModelIndex& index, int role) const
{
    const Entry& entry = entries_[size_t(shown_[size_t(index.row())])];
    const FileInfo& info = entry.info;
    switch (role) {
    case Qt::DisplayRole:
    case NameRole: return entry.name;
    case FileNameRole: return info.name;
    case KindRole: return int(info.kind);
    case IsFolderRole: return isFolder(info);
    case LocalPathRole: return place_->isServer() ? QVariant(QString()) : QVariant(LocalFiles::native(folder_.child(info.name)));
    case SizeRole: return info.kind == FileInfo::Kind::File ? QVariant(info.size) : QVariant();
    case ModifiedRole: return info.modified ? QVariant(*info.modified) : QVariant();
    case PermissionsRole: return info.permissions ? QVariant(*info.permissions) : QVariant();
    case OwnerRole: return !info.userName.isEmpty() ? QVariant(info.userName) : info.user ? QVariant(QString::number(*info.user)) : QVariant();
    case SelectedRole: return selected_.contains(info.name);
    }
    return {};
}

bool FileBrowser::isFolder(const FileInfo& info) const
{
    return info.kind == FileInfo::Kind::Directory || info.leadsToDirectory;
}

void FileBrowser::setPlace(std::shared_ptr<FilePlace> place, const FilePath& folder)
{
    place_ = std::move(place);
    files_.reset();
    folder_ = {};
    way_.clear();
    position_ = -1;
    open(folder);
}

void FileBrowser::open(const FilePath& folder)
{
    way_.resize(position_ + 1);
    way_.append(folder);
    ++position_;
    go(folder);
}

void FileBrowser::travel(int by)
{
    if (position_ + by < 0 || position_ + by >= way_.size())
        return;
    const QByteArray from = folder_.name();
    position_ += by;
    go(way_[position_], from); // Which is in it, after going up.
}

void FileBrowser::up(int levels)
{
    QByteArray from;
    FilePath to = folder_;
    while (levels-- > 0 && to.parent() != to) {
        from = to.name();
        to = to.parent();
    }
    if (to == folder_)
        return;
    open(to);
    selectNext_ = std::move(from);
}

void FileBrowser::findBeside(int levels)
{
    FilePath self = folder_;
    while (levels-- > 0)
        self = self.parent();
    jobs_.add([browser = QPointer(this), place = place_, from = folder_, self, hidden = showsHidden_](const std::stop_token& stop) {
        struct Found {
            QCollatorSortKey key;
            QString name;
            FilePath path;
        };
        const QCollator order = nameOrder();
        std::vector<Found> found;
        FileError error;
        bool listed = false;
        // The connection may have been lost while nobody used it.
        for (int attempt = 0; attempt < 2 && !listed && !stop.stop_requested(); ++attempt) {
            const std::shared_ptr<FileSystem> files = place->open(stop, &error);
            if (!files)
                break;
            found.clear();
            QList<FileInfo> all;
            listed = files->list(self.parent(), [&](const QList<FileInfo>& infos) {
                all << infos;
                return !stop.stop_requested();
            }, &error);
            if (!listed && error.kind != FileError::Kind::Lost)
                break;
            for (const FileInfo& info : all) {
                const FilePath path = self.parent().child(info.name);
                if (path != self) {
                    if ((!hidden && info.name.startsWith('.')) || stop.stop_requested())
                        continue;
                    FileError none;
                    const auto target = info.kind == FileInfo::Kind::Link ? files->stat(path, true, &none) : info;
                    if (!target || target->kind != FileInfo::Kind::Directory)
                        continue;
                }
                const QString name = QString::fromUtf8(info.name);
                found.push_back({order.sortKey(name), name, path});
            }
        }
        if (stop.stop_requested())
            return;
        std::ranges::sort(found, [](const Found& a, const Found& b) { return a.key < b.key; });
        QMetaObject::invokeMethod(qApp, [browser, place, from, self, found = std::move(found), listed, error] {
            if (!browser || browser->place_ != place || browser->folder_ != from)
                return;
            if (!listed) {
                emit browser->changeFailed(place->text(self.parent()) + u": "_s + error.text);
                return;
            }
            browser->beside_.clear();
            QStringList names;
            for (const Found& folder : found) {
                names << folder.name;
                browser->beside_ << folder.path;
            }
            emit browser->besideFound(names, int(browser->beside_.indexOf(self)));
        });
    });
}

QStringList FileBrowser::names() const
{
    QStringList names;
    FilePath path = folder_;
    for (; path.parent() != path; path = path.parent())
        names.prepend(QString::fromUtf8(path.name()));
    if (!path.bytes.isEmpty())
        names.prepend(place_->text(path));
    return names;
}

void FileBrowser::go(const FilePath& folder, const QByteArray& select)
{
    folder_ = folder;
    selected_.clear();
    current_ = anchor_ = {};
    selectNext_ = select;
    if (std::exchange(filter_, {}) != filter_)
        emit viewChanged();
    list(folder, false);
    emit folderChanged();
    emit selectionChanged();
}

void FileBrowser::refresh()
{
    list(folder_, true);
}

void FileBrowser::activate(int row)
{
    const Entry& entry = entries_[size_t(shown_[size_t(row)])];
    const FilePath path = folder_.child(entry.info.name);
    if (isFolder(entry.info))
        open(path);
    else
        emit activated(path);
}

// `work` gets no files when there is no way to them.
void FileBrowser::inBackground(std::function<void(FileSystem*, const std::stop_token&, FileError)> work)
{
    jobs_.add([place = place_, work = std::move(work)](const std::stop_token& stop) {
        FileError error;
        const std::shared_ptr<FileSystem> files = place->open(stop, &error);
        work(files.get(), stop, error);
    });
}

void FileBrowser::openAddress(const QString& text)
{
    const QString address = text.trimmed();
    if (address.isEmpty())
        return;
    const bool fromHome = address == u"~" || address.startsWith(u"~/") || address.startsWith(u"~\\");
    FilePath path = place_->path(fromHome ? address.sliced(1) : address);
    ++changes_;
    emit stateChanged();
    inBackground([self = QPointer(this), path, fromHome, folder = folder_](FileSystem* files, const std::stop_token&, FileError error) mutable {
        std::optional<FileInfo> info;
        if (files) {
            if (fromHome) {
                if (const auto home = files->home(&error))
                    path.bytes = home->bytes + path.bytes;
            } else if (!path.bytes.startsWith('/')) {
                path = folder.child(path.bytes);
            }
            if (const auto resolved = files->resolve(path, &error)) {
                // As typed when that is all: a link is a place as well.
                if (path.bytes.contains("/.") || path.bytes.contains("//") || path.bytes.endsWith('/'))
                    path = *resolved;
                info = files->stat(path, true, &error);
            }
        }
        QMetaObject::invokeMethod(qApp, [self, path, info, error] {
            if (!self)
                return;
            --self->changes_;
            if (!info)
                emit self->changeFailed(self->place_->text(path) + u": "_s + error.text);
            else if (info->kind == FileInfo::Kind::Directory)
                self->open(path);
            else {
                self->open(path.parent());
                self->selectNext_ = path.name();
            }
            emit self->stateChanged();
        });
    });
}

void FileBrowser::list(const FilePath& folder, bool keepsOld)
{
    if (listing_)
        listing_->stop.request_stop();
    const auto listing = listing_ = std::make_shared<Listing>();
    problem_.clear();
    if (!keepsOld)
        take({}, true);
    emit stateChanged();

    jobs_.add([self = QPointer(this), place = place_, folder, listing, keepsOld](const std::stop_token& ends) {
        const std::stop_callback both(ends, [&] { listing->stop.request_stop(); });
        const std::stop_token stop = listing->stop.get_token();
        const auto tell = [&](auto what) {
            QMetaObject::invokeMethod(qApp, [self, listing, what = std::move(what)]() mutable {
                if (self && self->listing_ == listing)
                    what(*self);
            });
        };
        const QCollator order = nameOrder();
        std::vector<Entry> part;
        bool replaces = true; // The first part does.
        const auto show = [&] {
            tell([part = std::exchange(part, {}), replaces](FileBrowser& browser) mutable { browser.take(std::move(part), replaces); });
            replaces = false;
        };
        FileError error;
        std::shared_ptr<FileSystem> files;
        FilePath where = folder;
        QList<QByteArray> links;
        bool listed = false;
        // The connection may have been lost while nobody used it.
        for (int attempt = 0; attempt < 2 && !listed && !stop.stop_requested(); ++attempt) {
            files = place->open(stop, &error);
            if (!files)
                break;
            if (where.bytes.isEmpty()) {
                if (const auto home = files->home(&error))
                    where = *home;
            }
            QElapsedTimer waited;
            qint64 next = 0;
            waited.start();
            listed = files->list(where, [&](const QList<FileInfo>& infos) {
                for (const FileInfo& info : infos) {
                    const QString name = QString::fromUtf8(info.name);
                    part.push_back({info, name, order.sortKey(name)});
                    if (info.kind == FileInfo::Kind::Link)
                        links << info.name;
                }
                // Less often as there are more: they are all sorted each time.
                if (!keepsOld && waited.elapsed() >= next) {
                    show();
                    next = 2 * waited.elapsed() + 100;
                }
                return !stop.stop_requested();
            }, &error);
            if (!listed && (error.kind != FileError::Kind::Lost || !replaces))
                break;
        }
        if (stop.stop_requested())
            return;
        if (!listed) {
            tell([text = error.text](FileBrowser& browser) {
                browser.listing_.reset();
                browser.problem_ = text;
                browser.take({}, true);
                emit browser.stateChanged();
            });
            return;
        }
        show();
        tell([files, where](FileBrowser& browser) {
            browser.files_ = files;
            browser.found(where);
        });
        // Each takes as long as the list itself, so this comes afterwards.
        QSet<QByteArray> folders;
        for (const QByteArray& link : links) {
            if (stop.stop_requested())
                return;
            if (const auto info = files->stat(where.child(link), true, &error); info && info->kind == FileInfo::Kind::Directory)
                folders << link;
        }
        tell([folders](FileBrowser& browser) {
            browser.listing_.reset();
            if (!folders.isEmpty()) {
                for (Entry& entry : browser.entries_)
                    entry.info.leadsToDirectory = folders.contains(entry.info.name);
                browser.rearrange();
            }
            emit browser.stateChanged();
        });
    });
}

void FileBrowser::take(std::vector<Entry> entries, bool replaces)
{
    beginResetModel();
    if (replaces)
        entries_ = std::move(entries);
    else
        std::ranges::move(entries, std::back_inserter(entries_));
    arrange();
    endResetModel();
}

// The list is there, of what was meant by `folder`.
void FileBrowser::found(const FilePath& folder)
{
    if (folder_ != folder) {
        folder_ = way_[position_] = folder;
        emit folderChanged();
    }
    keepShownSelected();
    if (const int row = rowOf(std::exchange(selectNext_, {})); row >= 0)
        select(row, Only);
    else
        tellSelection();
}

void FileBrowser::arrange()
{
    const auto less = [this](const Entry& a, const Entry& b) {
        if (isFolder(a.info) != isFolder(b.info))
            return isFolder(a.info);
        const auto by = [&](const auto& left, const auto& right) { return descending_ ? right < left : left < right; };
        switch (column_) {
        case Size: if (a.info.size != b.info.size) return by(a.info.size, b.info.size); break;
        case Modified: if (a.info.modified != b.info.modified) return by(a.info.modified, b.info.modified); break;
        case Permissions: if (a.info.permissions != b.info.permissions) return by(a.info.permissions, b.info.permissions); break;
        case Owner: if (a.info.userName != b.info.userName) return by(a.info.userName, b.info.userName); break;
        case Name: return by(a.key, b.key);
        }
        return a.key < b.key;
    };
    std::ranges::stable_sort(entries_, less);
    shown_.clear();
    for (size_t i = 0; i < entries_.size(); ++i) {
        if ((showsHidden_ || !entries_[i].info.name.startsWith('.')) && entries_[i].name.contains(filter_, Qt::CaseInsensitive))
            shown_.push_back(int(i));
    }
}

void FileBrowser::rearrange()
{
    beginResetModel();
    arrange();
    endResetModel();
    keepShownSelected();
    emit viewChanged();
    tellSelection(); // Also where the current one is now.
}

// Nothing may happen to files that the user does not see.
void FileBrowser::keepShownSelected()
{
    QSet<QByteArray> kept;
    for (const int entry : shown_) {
        if (const QByteArray& name = entries_[size_t(entry)].info.name; selected_.contains(name))
            kept << name;
    }
    selected_ = std::move(kept);
}

void FileBrowser::setFilter(const QString& filter)
{
    if (filter_ == filter)
        return;
    filter_ = filter;
    rearrange();
}

void FileBrowser::setShowsHidden(bool shows)
{
    if (showsHidden_ == shows)
        return;
    showsHidden_ = shows;
    rearrange();
}

void FileBrowser::sortBy(int column)
{
    descending_ = column == column_ && !descending_;
    column_ = Column(column);
    rearrange();
}

int FileBrowser::rowOf(const QByteArray& name) const
{
    if (name.isEmpty())
        return -1;
    const auto row = std::ranges::find_if(shown_, [&](int entry) { return entries_[size_t(entry)].info.name == name; });
    return row == shown_.end() ? -1 : int(row - shown_.begin());
}

int FileBrowser::current() const
{
    return rowOf(current_);
}

QList<FileInfo> FileBrowser::selected() const
{
    QList<FileInfo> infos;
    for (const int entry : shown_) {
        if (selected_.contains(entries_[size_t(entry)].info.name))
            infos << entries_[size_t(entry)].info;
    }
    return infos;
}

QList<FilePath> FileBrowser::selectedPaths() const
{
    QList<FilePath> paths;
    for (const FileInfo& info : selected())
        paths << folder_.child(info.name);
    return paths;
}

void FileBrowser::select(int row, int how)
{
    const auto nameAt = [this](int at) { return entries_[size_t(shown_[size_t(at)])].info.name; };
    const int from = how == Range ? rowOf(anchor_) : -1;
    current_ = nameAt(row);
    if (from >= 0) {
        selected_.clear();
        for (int i = std::min(from, row); i <= std::max(from, row); ++i)
            selected_ << nameAt(i);
    } else {
        anchor_ = current_;
        if (how == Toggle && selected_.contains(current_)) {
            selected_.remove(current_);
        } else {
            if (how != Toggle)
                selected_.clear();
            selected_ << current_;
        }
    }
    tellSelection();
}

void FileBrowser::selectAll()
{
    for (const int entry : shown_)
        selected_ << entries_[size_t(entry)].info.name;
    tellSelection();
}

void FileBrowser::selectNone()
{
    selected_.clear();
    tellSelection();
}

void FileBrowser::tellSelection()
{
    if (!shown_.empty())
        emit dataChanged(index(0), index(int(shown_.size()) - 1), {SelectedRole});
    emit selectionChanged();
}

void FileBrowser::find(const QString& start)
{
    const int rows = int(shown_.size());
    // A longer one may still be the current one.
    const int from = std::max(0, current() + (start.size() > 1 ? 0 : 1));
    for (int i = 0; i < rows; ++i) {
        const int row = (from + i) % rows;
        if (entries_[size_t(shown_[size_t(row)])].name.startsWith(start, Qt::CaseInsensitive)) {
            select(row, Only);
            return;
        }
    }
}

void FileBrowser::change(Change change, const QByteArray& select)
{
    ++changes_;
    emit stateChanged();
    inBackground([self = QPointer(this), change = std::move(change), select, folder = folder_](FileSystem* files, const std::stop_token& stop,
                                                                                              FileError error) {
        const bool done = files && change(*files, stop, &error);
        QMetaObject::invokeMethod(qApp, [self, done, error, select, folder] {
            if (!self)
                return;
            --self->changes_;
            if (self->folder_ == folder) {
                if (done)
                    self->selectNext_ = select;
                self->refresh(); // Something may have been done before it failed.
            }
            if (!done && !error.text.isEmpty())
                emit self->changeFailed(error.text);
            emit self->stateChanged();
            emit self->changed();
        });
    });
}

} // namespace muxora
