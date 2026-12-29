#include "file_browser.hpp"

#include "file_operations.hpp"
#include "local_files.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMimeDatabase>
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

quint64 sizeOf(const FileInfo& info)
{
    return info.kind == FileInfo::Kind::File ? info.size : 0;
}

QString nameOrId(const QString& name, std::optional<quint32> id)
{
    return name.isEmpty() && id ? QString::number(*id) : name;
}

// Otherwise it is a part of the name.
bool isMask(const QString& filter)
{
    static const QRegularExpression signs(u"^\\s*[<>]|[*?;|]"_s);
    return signs.match(filter).hasMatch();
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
            {PermissionsRole, "permissions"}, {OwnerRole, "owner"}, {SelectedRole, "selected"}, {ExtensionRole, "extension"}, {GroupRole, "group"},
            {TypeRole, "type"}, {LinkTargetRole, "linkTarget"}};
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
    case OwnerRole: return nameOrId(info.userName, info.user);
    case SelectedRole: return selected_.contains(info.name);
    case ExtensionRole: return extensionOf(entry).toString();
    case GroupRole: return nameOrId(info.groupName, info.group);
    case TypeRole: return typeOf(entry);
    case LinkTargetRole: return entry.linkTarget;
    }
    return {};
}

bool FileBrowser::isFolder(const FileInfo& info) const
{
    return info.kind == FileInfo::Kind::Directory || info.leadsToDirectory;
}

void FileBrowser::setPlace(std::shared_ptr<FilePlace> place, const FilePath& folder, const QByteArray& select)
{
    place_ = std::move(place);
    files_.reset();
    folder_ = {};
    way_.clear();
    position_ = -1;
    open(folder, select);
}

void FileBrowser::open(const FilePath& folder, const QByteArray& select)
{
    if (position_ < 0 || way_[position_] != folder) {
        way_.resize(position_ + 1);
        way_.append(folder);
        ++position_;
    }
    go(folder, select);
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
    open(to, from);
}

void FileBrowser::findBeside(int levels)
{
    FilePath self = folder_;
    while (levels-- > 0)
        self = self.parent();
    const quint64 request = ++besideRequest_;
    jobs_.add([browser = QPointer(this), place = place_, from = folder_, self, hidden = showsHidden_, request](const std::stop_token& stop) {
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
                    if ((!hidden && info.hidden) || stop.stop_requested())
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
        QMetaObject::invokeMethod(qApp, [browser, place, from, self, request, found = std::move(found), listed, error] {
            if (!browser || browser->besideRequest_ != request || browser->place_ != place || browser->folder_ != from)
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
    ++wayChanges_;
    ++besideRequest_;
    folder_ = folder;
    selected_.clear();
    savedSelection_.clear();
    current_ = anchor_ = {};
    selectNext_ = select;
    if (!filter_.isEmpty()) {
        filter_.clear();
        masks_.reset();
        filterProblem_.clear();
        emit viewChanged();
    }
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
void FileBrowser::inBackground(const std::shared_ptr<FilePlace>& place, std::function<void(FileSystem*, const std::stop_token&, FileError)> work)
{
    jobs_.add([place, work = std::move(work)](const std::stop_token& stop) {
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
    ++changes_;
    emit stateChanged();
    inBackground(place_, [self = QPointer(this), place = place_, address, folder = folder_, way = ++wayChanges_](FileSystem* files, const std::stop_token&,
                                                                                                                 FileError error) {
        std::optional<FilePath> path;
        std::optional<FileInfo> info;
        if (files) {
            path = resolvePath(*place, *files, address, folder, true, &error);
            if (path)
                info = files->stat(*path, true, &error);
        }
        QMetaObject::invokeMethod(qApp, [self, place, address, path, info, error, way] {
            if (!self)
                return;
            --self->changes_;
            if (self->wayChanges_ != way)
                ; // The user has gone somewhere else meanwhile.
            else if (!info)
                emit self->changeFailed((path ? place->text(*path) : address) + u": "_s + error.text);
            else if (info->kind == FileInfo::Kind::Directory)
                self->open(*path);
            else
                self->open(path->parent(), path->name());
            emit self->stateChanged();
        });
    });
}

void FileBrowser::list(const FilePath& folder, bool keepsOld)
{
    if (listing_)
        listing_->stop.request_stop();
    const auto listing = listing_ = std::make_shared<Listing>();
    linkTargetsLoaded_ = false;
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
            part.clear();
            links.clear();
            replaces = true;
            if (where.bytes.isEmpty()) {
                if (const auto home = files->home(&error)) {
                    where = *home;
                    // Before any file, as each is taken to be in that folder.
                    tell([where](FileBrowser& browser) {
                        browser.folder_ = browser.way_[browser.position_] = where;
                        emit browser.folderChanged();
                    });
                }
            }
            QElapsedTimer waited;
            qint64 next = 0;
            waited.start();
            listed = files->list(where, [&](const QList<FileInfo>& infos) {
                for (const FileInfo& info : infos) {
                    const QString name = QString::fromUtf8(info.name);
                    part.push_back({info, name, order.sortKey(name), {}});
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
            if (!listed && error.kind != FileError::Kind::Lost)
                break;
        }
        if (stop.stop_requested())
            return;
        if (!listed) {
            tell([text = error.text](FileBrowser& browser) {
                browser.listing_.reset();
                browser.problem_ = text;
                browser.take({}, true);
                browser.keepShownSelected();
                browser.tellSelection();
                emit browser.stateChanged();
            });
            return;
        }
        show();
        tell([files](FileBrowser& browser) {
            browser.files_ = files;
            browser.found();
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
            browser.fetchLinkTargets();
        });
    });
}

void FileBrowser::take(std::vector<Entry> entries, bool replaces)
{
    // Where the current one goes when it is gone: what came after it, or before.
    QByteArrayList near;
    if (const int row = current(); replaces && row >= 0) {
        for (int i = row; i < rowCount(); ++i)
            near << nameAt(i);
        for (int i = row - 1; i >= 0; --i)
            near << nameAt(i);
    }
    beginResetModel();
    if (replaces)
        entries_ = std::move(entries);
    else
        std::ranges::move(entries, std::back_inserter(entries_));
    arrange();
    if (!near.isEmpty() && current() < 0) {
        const auto left = std::ranges::find_if(near, [this](const QByteArray& name) { return rowOf(name) >= 0; });
        current_ = anchor_ = left == near.end() ? QByteArray() : *left;
    }
    endResetModel();
    emit viewChanged();
}

// The list is there.
void FileBrowser::found()
{
    keepShownSelected();
    const QByteArray wanted = std::exchange(selectNext_, {});
    int row = wanted.isEmpty() ? -1 : rowOf(wanted);
    if (row < 0 && !wanted.isEmpty() && !showsHidden_
        && std::ranges::any_of(entries_, [&](const Entry& entry) { return entry.info.name == wanted && entry.info.hidden; })) {
        setShowsHidden(true);
        row = rowOf(wanted);
    }
    if (row >= 0)
        select(row, Only);
    else
        tellSelection();
}

void FileBrowser::sortEntries()
{
    const QCollator collator = nameOrder();
    const auto less = [&, this](const Entry& a, const Entry& b) {
        if (isFolder(a.info) != isFolder(b.info))
            return isFolder(a.info);
        const auto by = [&](const auto& left, const auto& right) { return descending_ ? right < left : left < right; };
        switch (column_) {
        case Size: if (a.info.size != b.info.size) return by(a.info.size, b.info.size); break;
        case Modified: if (a.info.modified != b.info.modified) return by(a.info.modified, b.info.modified); break;
        case Permissions: if (a.info.permissions != b.info.permissions) return by(a.info.permissions, b.info.permissions); break;
        case Owner:
        case Group: {
            const auto text = [this](const FileInfo& info) { return column_ == Owner ? nameOrId(info.userName, info.user) : nameOrId(info.groupName, info.group); };
            if (const QString one = text(a.info), other = text(b.info); one != other)
                return by(collator.compare(one, other), 0);
            break;
        }
        case Extension:
            if (const int order = extensionOf(a).compare(extensionOf(b), Qt::CaseInsensitive))
                return by(order, 0);
            break;
        case Type:
            if (const QString one = typeOf(a), other = typeOf(b); one != other)
                return by(collator.compare(one, other), 0);
            break;
        case LinkTarget:
            if (a.linkTarget != b.linkTarget)
                return by(collator.compare(a.linkTarget, b.linkTarget), 0);
            break;
        case Name: return by(a.key, b.key);
        }
        return a.key < b.key;
    };
    std::ranges::stable_sort(entries_, less);
}

void FileBrowser::filterEntries()
{
    shown_.clear();
    rows_.clear();
    shownSize_ = 0;
    hiddenCount_ = 0;
    const QDateTime now = QDateTime::currentDateTime();
    for (size_t i = 0; i < entries_.size(); ++i) {
        const FileInfo& info = entries_[i].info;
        const QString& name = entries_[i].name;
        if (!showsHidden_ && info.hidden) {
            ++hiddenCount_;
            continue;
        }
        // One that cannot be understood is still being typed.
        if (masks_ ? !masks_->matches({.name = name, .isFolder = isFolder(info), .size = sizeOf(info), .modified = info.modified}, now)
                   : filterProblem_.isEmpty() && !name.contains(filter_, Qt::CaseInsensitive))
            continue;
        rows_.insert(info.name, int(shown_.size()));
        shown_.push_back(int(i));
        shownSize_ += sizeOf(info);
    }
}

void FileBrowser::rearrange(bool resort)
{
    beginResetModel();
    if (resort)
        sortEntries();
    filterEntries();
    endResetModel();
    keepShownSelected();
    emit viewChanged();
    tellSelection(); // Also where the current one is now.
}

// Nothing may happen to files that the user does not see.
void FileBrowser::keepShownSelected()
{
    bandBase_.removeIf([this](const QByteArray& name) { return rowOf(name) < 0; });
    QSet<QByteArray> kept = selected_;
    kept.removeIf([this](const QByteArray& name) { return rowOf(name) < 0; });
    if (kept.size() < selected_.size())
        savedSelection_ = std::exchange(selected_, kept);
}

void FileBrowser::setFilter(const QString& filter)
{
    if (filter_ == filter)
        return;
    filter_ = filter;
    masks_.reset();
    filterProblem_.clear();
    if (isMask(filter_))
        masks_ = FileMasks::parse(filter_, &filterProblem_);
    rearrange(false);
}

void FileBrowser::setShowsHidden(bool shows)
{
    if (showsHidden_ == shows)
        return;
    showsHidden_ = shows;
    rearrange(false);
}

void FileBrowser::setWantsLinkTargets(bool wants)
{
    if (wantsLinkTargets_ == wants)
        return;
    wantsLinkTargets_ = wants;
    emit viewChanged();
    fetchLinkTargets();
}

void FileBrowser::sortBy(int column)
{
    descending_ = column == column_ ? !descending_ : column == Size || column == Modified;
    column_ = Column(column);
    rearrange();
    fetchLinkTargets();
}

void FileBrowser::setSort(Column column, bool descending)
{
    if (column_ == column && descending_ == descending)
        return;
    column_ = column;
    descending_ = descending;
    rearrange();
    fetchLinkTargets();
}

int FileBrowser::rowOf(const QByteArray& name) const
{
    return rows_.value(name, -1);
}

const QByteArray& FileBrowser::nameAt(int row) const
{
    return entries_[size_t(shown_[size_t(row)])].info.name;
}

QStringView FileBrowser::extensionOf(const Entry& entry) const
{
    const qsizetype dot = entry.name.lastIndexOf(u'.');
    return dot > 0 && !isFolder(entry.info) ? QStringView(entry.name).sliced(dot + 1) : QStringView();
}

QString FileBrowser::typeOf(const Entry& entry) const
{
    switch (entry.info.kind) {
    case FileInfo::Kind::Directory:
        return QCoreApplication::translate("Muxora", "Folder");
    case FileInfo::Kind::Link:
        return QCoreApplication::translate("Muxora", "Symbolic link");
    case FileInfo::Kind::Other:
        return QCoreApplication::translate("Muxora", "File");
    case FileInfo::Kind::File:
        break;
    }
    const QStringView ext = extensionOf(entry);
    const QString key = ext.isEmpty() ? entry.name.toLower() : u"."_s + ext.toString().toLower();
    if (const auto cached = typeCache_.constFind(key); cached != typeCache_.cend())
        return *cached;
    const QMimeType mime = QMimeDatabase().mimeTypeForFile(entry.name, QMimeDatabase::MatchExtension);
    QString text;
    if (!mime.isDefault() && !mime.comment().isEmpty())
        text = mime.comment();
    else if (!ext.isEmpty())
        text = QCoreApplication::translate("Muxora", "%1 file").arg(ext.toString().toUpper());
    else
        text = QCoreApplication::translate("Muxora", "File");
    if (typeCache_.size() < 512)
        typeCache_.insert(key, text);
    return text;
}

// Takes a question to the server for each, so only when somebody looks at them.
void FileBrowser::fetchLinkTargets()
{
    if (listing_ || linkTargetsLoaded_ || !(wantsLinkTargets_ || column_ == LinkTarget))
        return;
    QList<QByteArray> links;
    for (const Entry& entry : entries_) {
        if (entry.info.kind == FileInfo::Kind::Link)
            links << entry.info.name;
    }
    linkTargetsLoaded_ = true;
    if (links.isEmpty())
        return;
    jobs_.add([self = QPointer(this), place = place_, folder = folder_, links](const std::stop_token& stop) {
        FileError error;
        const std::shared_ptr<FileSystem> files = place->open(stop, &error);
        QHash<QByteArray, QString> targets;
        for (const QByteArray& link : links) {
            if (!files || stop.stop_requested())
                break;
            if (const auto target = files->linkTarget(folder.child(link), &error))
                targets.insert(link, place->text(*target));
        }
        if (stop.stop_requested() || targets.isEmpty())
            return;
        QMetaObject::invokeMethod(qApp, [self, place, folder, targets = std::move(targets)] {
            if (!self || self->place_ != place || self->folder_ != folder || self->listing_)
                return;
            for (Entry& entry : self->entries_) {
                if (const auto it = targets.constFind(entry.info.name); it != targets.cend())
                    entry.linkTarget = *it;
            }
            self->rearrange();
        });
    });
}

int FileBrowser::current() const
{
    return rowOf(current_);
}

const FileInfo* FileBrowser::singleSelected() const
{
    if (selected_.size() != 1)
        return nullptr;
    const int row = rows_.value(*selected_.cbegin(), -1);
    return row >= 0 ? &entries_[size_t(shown_[size_t(row)])].info : nullptr;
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
    const int from = how == Range ? rowOf(anchor_) : -1;
    current_ = nameAt(row);
    QSet<QByteArray> names;
    if (from >= 0) {
        for (int i = std::min(from, row); i <= std::max(from, row); ++i)
            names << nameAt(i);
    } else {
        anchor_ = current_;
        if (how == Toggle)
            names = selected_;
        if (!names.remove(current_))
            names << current_;
    }
    setSelected(std::move(names));
}

void FileBrowser::selectBand(const QList<int>& ranges, int modifiers, bool start, int current)
{
    if (start) {
        bandBase_ = selected_;
        bandCurrent_ = current_;
        bandAnchor_ = anchor_;
    }
    const bool toggle = (modifiers & Qt::ControlModifier) != 0;
    const bool add = (modifiers & Qt::ShiftModifier) != 0;
    selected_ = (toggle || add) ? bandBase_ : QSet<QByteArray>{};
    for (qsizetype i = 0; i < ranges.size(); i += 2) {
        for (int row = ranges[i]; row <= ranges[i + 1]; ++row) {
            const QByteArray name = nameAt(row);
            if (toggle && !add && bandBase_.contains(name))
                selected_.remove(name);
            else
                selected_.insert(name);
        }
    }
    if (!ranges.isEmpty())
        current_ = anchor_ = nameAt(current >= 0 ? current : ranges.last());
    tellSelection();
}

void FileBrowser::cancelBand()
{
    selected_ = bandBase_;
    current_ = bandCurrent_;
    anchor_ = bandAnchor_;
    tellSelection();
}

void FileBrowser::selectAll()
{
    selectWhere([](const Entry&) { return true; }, true);
}

void FileBrowser::selectNone()
{
    setSelected({});
}

void FileBrowser::selectNames(const QSet<QByteArray>& names)
{
    QSet<QByteArray> shown;
    for (const QByteArray& name : names) {
        if (rowOf(name) >= 0)
            shown.insert(name);
    }
    setSelected(std::move(shown));
}

QString FileBrowser::selectMatching(const QString& mask, bool select)
{
    QString error;
    if (const auto masks = FileMasks::parse(mask, &error)) {
        const QDateTime now = QDateTime::currentDateTime();
        selectWhere([&](const Entry& entry) {
            const bool folder = isFolder(entry.info);
            return masks->namesAny(folder) && masks->matches({.name = entry.name, .isFolder = folder, .size = sizeOf(entry.info), .modified = entry.info.modified}, now);
        }, select);
    }
    return error;
}

void FileBrowser::selectSameExtension(bool select)
{
    const int row = current();
    if (row < 0 || isFolderAt(row))
        return;
    const QStringView extension = extensionOf(entries_[size_t(shown_[size_t(row)])]);
    selectWhere([&](const Entry& entry) { return !isFolder(entry.info) && extensionOf(entry).compare(extension, Qt::CaseInsensitive) == 0; }, select);
}

void FileBrowser::invertSelection()
{
    QSet<QByteArray> names;
    for (int row = 0; row < rowCount(); ++row) {
        if (!selected_.contains(nameAt(row)))
            names << nameAt(row);
    }
    setSelected(std::move(names));
}

void FileBrowser::restoreSelection()
{
    QSet<QByteArray> names = savedSelection_;
    names.removeIf([this](const QByteArray& name) { return rowOf(name) < 0; });
    setSelected(std::move(names));
}

void FileBrowser::toggleCurrentAndAdvance()
{
    const int row = std::max(0, current());
    if (row >= rowCount())
        return;
    select(row, Toggle);
    current_ = anchor_ = nameAt(std::min(row + 1, rowCount() - 1));
    emit selectionChanged();
}

quint64 FileBrowser::selectedSize() const
{
    quint64 size = 0;
    for (const QByteArray& name : selected_)
        size += sizeOf(entries_[size_t(shown_[size_t(rowOf(name))])].info);
    return size;
}

void FileBrowser::selectWhere(const std::function<bool(const Entry&)>& meant, bool select)
{
    QSet<QByteArray> names = selected_;
    for (const int entry : shown_) {
        const Entry& one = entries_[size_t(entry)];
        if (!meant(one))
            continue;
        if (select)
            names << one.info.name;
        else
            names.remove(one.info.name);
    }
    setSelected(std::move(names));
}

void FileBrowser::setSelected(QSet<QByteArray> names)
{
    if (names.size() < selected_.size())
        savedSelection_ = selected_;
    selected_ = std::move(names);
    tellSelection();
}

void FileBrowser::tellSelection()
{
    if (!shown_.empty())
        emit dataChanged(index(0), index(rowCount() - 1), {SelectedRole});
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

QByteArrayList FileBrowser::allNames() const
{
    QByteArrayList names;
    names.reserve(qsizetype(entries_.size()));
    for (const Entry& entry : entries_)
        names << entry.info.name;
    return names;
}

void FileBrowser::change(const std::shared_ptr<FilePlace>& place, Change change, const QByteArray& select)
{
    if (!selected_.isEmpty())
        savedSelection_ = selected_; // Of which some may be gone afterwards.
    ++changes_;
    emit stateChanged();
    inBackground(place, [self = QPointer(this), id = place->id(), change = std::move(change), select, folder = folder_](FileSystem* files, const std::stop_token& stop,
                                                                                                                       FileError error) {
        const bool done = files && change(*files, stop, &error);
        QMetaObject::invokeMethod(qApp, [self, id, done, error, select, folder] {
            if (!self)
                return;
            --self->changes_;
            if (self->placeId() == id && self->folder_ == folder) {
                if (done)
                    self->selectNext_ = select;
                self->refresh(); // Something may have been done before it failed.
            }
            if (!done && !error.text.isEmpty())
                emit self->changeFailed(error.text);
            emit self->stateChanged();
            emit self->changed(id);
        });
    });
}

} // namespace muxora
