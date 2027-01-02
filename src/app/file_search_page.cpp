#include "file_search_page.hpp"

#include "file_actions.hpp"
#include "files/file_operations.hpp"
#include "files/file_search.hpp"
#include "files/local_files.hpp"

#include <QClipboard>
#include <QCollator>
#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QHash>
#include <QLocale>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>
#include <numeric>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto placeKey = u"place"_s;
const auto folderKey = u"folder"_s;
const auto maskKey = u"mask"_s;
constexpr size_t batchLimit = 2000;
constexpr qint64 batchIntervalMs = 60;

bool hasMaskSyntax(const QString& text)
{
    static const QRegularExpression meta(u"[*?;,|/\\\\<>]"_s);
    return meta.match(text).hasMatch();
}

} // namespace

FileSearchPage::FileSearchPage(const FileServices& services, PaneId pane)
    : services_(services)
    , pane_(pane)
    , ownedTable_(services.searchTable ? nullptr : std::make_unique<SharedTableState>(QString(), u"fileSearch"_s, u"name"_s,
                                                                                      QStringList{u"name"_s, u"folder"_s, u"size"_s, u"modified"_s}))
    , tableState_(services.searchTable ? *services.searchTable : *ownedTable_)
{
    const QVariantMap state = services_.windows.paneOptions(pane).state;
    place_ = services_.place(state.value(placeKey).toString());
    if (!place_)
        place_ = services_.place(LocalPlace::localId);
    placeId_ = place_->id();
    root_ = FilePath::decoded(state.value(folderKey).toString());
    rootText_ = folderText_ = place_->text(root_);
    if (const QString savedMask = state.value(maskKey).toString(); !savedMask.isEmpty())
        mask_ = savedMask;
    connect(&tableState_, &SharedTableState::columnsChanged, this, &FileSearchPage::columnsChanged);
    connect(&tableState_, &SharedTableState::sortChanged, this, [this] {
        emit sortChanged();
        sort();
    });
}

QVariantMap FileSearchPage::stateFor(const QString& place, const FilePath& folder) { return {{placeKey, place}, {folderKey, folder.encoded()}}; }

std::optional<FileMasks> FileSearchPage::parseMask(const QString& text, QString* error)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed == u"*"_s)
        return FileMasks{};
    return hasMaskSyntax(trimmed) ? FileMasks::parse(trimmed, error)
                                  : FileMasks::parse(u'*' + trimmed + u"*; *"_s + trimmed + u"*/"_s, error);
}

int FileSearchPage::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : int(entries_.size()); }

QHash<int, QByteArray> FileSearchPage::roleNames() const
{
    return {{NameRole, "name"}, {FolderRole, "folder"}, {KindRole, "kind"}, {IsFolderRole, "isFolder"}, {LocalPathRole, "localPath"}, {SizeRole, "size"}, {ModifiedRole, "modified"}, {SelectedRole, "selected"}};
}

QVariant FileSearchPage::data(const QModelIndex& index, int role) const
{
    Q_ASSERT(index.isValid() && index.row() >= 0 && index.row() < int(entries_.size()));
    const Entry& e = entries_[size_t(index.row())];
    switch (role) {
    case Qt::DisplayRole:
    case NameRole: return QString::fromUtf8(e.name());
    case FolderRole: return e.nameAt > 0 ? place_->text(root_.child(e.folder())) : rootText_;
    case KindRole: return int(e.kind);
    case IsFolderRole: return e.isFolder();
    case LocalPathRole: return place_->isServer() ? QString() : LocalFiles::native(fullPath(e));
    case SizeRole: return e.kind == FileInfo::Kind::File ? QVariant(e.size) : QVariant();
    case ModifiedRole: return e.modified ? QVariant(*e.modified) : QVariant();
    case SelectedRole: return e.selected;
    }
    return {};
}

WindowId FileSearchPage::window() const
{
    const auto& model = services_.windows.model();
    const auto* group = model.group(model.groupForTab(model.tabForPane(pane_)));
    return group ? group->windowId : WindowId();
}

int FileSearchPage::singleSelectedRow() const
{
    if (selectedCount_ != 1)
        return -1;
    const auto it = std::ranges::find(entries_, true, &Entry::selected);
    return it == entries_.end() ? -1 : int(it - entries_.begin());
}

QList<FilePath> FileSearchPage::selectedPaths() const
{
    QList<FilePath> paths;
    paths.reserve(selectedCount_);
    for (const Entry& e : entries_)
        if (e.selected)
            paths << fullPath(e);
    return paths;
}

bool FileSearchPage::hasSelectedFile() const
{
    return std::ranges::any_of(entries_, [](const Entry& e) { return e.selected && !e.isFolder(); });
}
bool FileSearchPage::elsewhere() const { return place_->isServer() || LocalFiles::native(root_).startsWith(u"\\\\"_s); }

void FileSearchPage::save()
{
    QVariantMap state = stateFor(placeId_, root_);
    state.insert(maskKey, mask_);
    services_.windows.setPaneState(pane_, state);
}

void FileSearchPage::setPlace(const QString& id)
{
    auto next = id == placeId_ ? nullptr : services_.place(id);
    if (!next)
        return;
    stop();
    place_ = std::move(next);
    placeId_ = place_->id();
    root_ = {};
    rootText_.clear();
    folderText_.clear();
    ++folderEdits_;
    clearResults();
    save();
    emit criteriaChanged();
}

void FileSearchPage::setFolder(const QString& folder)
{
    if (std::exchange(folderText_, folder) == folder)
        return;
    ++folderEdits_;
    emit criteriaChanged();
}

void FileSearchPage::setMask(const QString& mask)
{
    if (std::exchange(mask_, mask) == mask)
        return;
    QString problem;
    maskProblem_ = parseMask(mask_, &problem) ? QString() : problem;
    save();
    emit criteriaChanged();
}

void FileSearchPage::clearResults()
{
    beginResetModel();
    entries_.clear();
    bandBase_.clear();
    bandCurrent_ = bandAnchor_ = -1;
    current_ = anchor_ = -1;
    selectedCount_ = 0;
    endResetModel();
    skippedFolders_ = 0;
    error_.clear();
    stopped_ = false;
    emit selectionChanged();
    emit stateChanged();
}

void FileSearchPage::start()
{
    QString problem;
    const std::optional<FileMasks> masks = parseMask(mask_, &problem);
    if (!masks) {
        maskProblem_ = std::move(problem);
        emit criteriaChanged();
        return;
    }
    if (!std::exchange(maskProblem_, {}).isEmpty())
        emit criteriaChanged();

    searchJob_.reset();
    clearResults();
    searchJob_ = std::make_shared<BackgroundJobs>();
    searched_ = true;
    emit stateChanged();

    searchJob_->add([self = QPointer(this), run = std::weak_ptr(searchJob_), place = place_,
                     // What was not typed may have bytes that no text can give back.
                     rawFolder = folderText_ == rootText_ ? QString() : folderText_.trimmed(), fallbackRoot = root_, edits = folderEdits_, masks = *masks](const std::stop_token& stop) {
        const auto onUi = [&](auto fn) {
            QMetaObject::invokeMethod(qApp, [self, run, fn = std::move(fn)]() mutable {
                if (self && !run.expired())
                    fn(*self);
            });
        };
        FileError error;
        const auto files = place->open(stop, &error);
        const auto startDir = files ? resolvePath(*place, *files, rawFolder, fallbackRoot, false, &error) : std::nullopt;
        if (!startDir || stop.stop_requested()) {
            if (!stop.stop_requested())
                onUi([text = error.text](FileSearchPage& p) { p.error_ = text; p.finish(false); });
            return;
        }
        onUi([dir = *startDir, text = place->text(*startDir), edits](FileSearchPage& p) {
            p.root_ = dir;
            p.rootText_ = text;
            if (p.folderEdits_ == edits)
                p.folderText_ = text;
            p.save();
            emit p.criteriaChanged();
        });

        const QDateTime now = QDateTime::currentDateTime();
        const bool wantFiles = masks.includesAny(false) || !masks.includesAny(true);
        const bool wantFolders = masks.includesAny(true) || !masks.includesAny(false);
        std::vector<Entry> batch;
        batch.reserve(256);
        QElapsedTimer timer;
        timer.start();
        const auto flush = [&] {
            if (batch.empty())
                return;
            onUi([ready = std::exchange(batch, {})](FileSearchPage& p) mutable {
                const int first = int(p.entries_.size());
                p.beginInsertRows({}, first, first + int(ready.size()) - 1);
                std::ranges::move(ready, std::back_inserter(p.entries_));
                p.endInsertRows();
                emit p.stateChanged();
            });
            timer.restart();
        };

        const auto skipped = searchFiles(*files, *startDir, [&](const QByteArray& relPath, const FileInfo& info) {
                const qsizetype slash = relPath.lastIndexOf('/');
                const QByteArray folderBytes = slash < 0 ? QByteArray() : relPath.first(slash);
                const bool isDir = info.kind == FileInfo::Kind::Directory;
                const quint64 itemSize = info.kind == FileInfo::Kind::File ? info.size : 0;
                const FileMasks::Item item{.name = QString::fromUtf8(slash < 0 ? relPath : relPath.sliced(slash + 1)),
                                           .folder = QString::fromUtf8(folderBytes), .isFolder = isDir,
                                           .size = itemSize, .modified = info.modified};
                if (isDir && masks.excludes(item, now))
                    return false;
                if ((isDir ? wantFolders : wantFiles) && masks.matches(item, now)) {
                    batch.push_back({relPath, slash + 1, itemSize, info.modified, info.kind, info.leadsToDirectory, false});
                    if (batch.size() >= batchLimit || timer.elapsed() >= batchIntervalMs)
                        flush();
                }
                return true; }, [&] { if (!batch.empty() && timer.elapsed() >= batchIntervalMs) flush(); }, stop, &error);

        if (stop.stop_requested())
            return;
        flush();
        onUi([skipped, text = error.text](FileSearchPage& p) {
            if (skipped)
                p.skippedFolders_ = *skipped;
            else
                p.error_ = text;
            p.finish(false);
        });
    });
}

void FileSearchPage::stop() { finish(true); }

void FileSearchPage::finish(bool stopped)
{
    if (!std::exchange(searchJob_, nullptr))
        return;
    stopped_ = stopped;
    if (!tableState_.sortRole().isEmpty())
        sort(); // What was found since the user chose the order came last.
    emit stateChanged();
}

void FileSearchPage::sortBy(const QString& role)
{
    if (role.isEmpty())
        return;
    const bool descending = role == tableState_.sortRole() ? !tableState_.sortDescending() : (role == u"size"_s || role == u"modified"_s);
    tableState_.setSort(role, descending);
}

void FileSearchPage::setColumns(const QVariantList& columns)
{
    tableState_.setColumns(columns);
}

void FileSearchPage::sort()
{
    const QString role = tableState_.sortRole();
    if (entries_.size() < 2 || role.isEmpty())
        return;

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    const size_t count = entries_.size();
    std::vector<QCollatorSortKey> nameKeys, folderKeys;
    nameKeys.reserve(count);
    for (const Entry& e : entries_)
        nameKeys.push_back(collator.sortKey(QString::fromUtf8(e.name())));
    const bool byFolder = role == u"folder"_s, bySize = role == u"size"_s, byModified = role == u"modified"_s;
    if (byFolder) {
        folderKeys.reserve(count);
        QHash<QByteArray, QCollatorSortKey> cache;
        for (const Entry& e : entries_) {
            const QByteArray dir = e.folder();
            auto it = cache.find(dir);
            if (it == cache.end())
                it = cache.insert(dir, collator.sortKey(QString::fromUtf8(dir)));
            folderKeys.push_back(*it);
        }
    }
    std::vector<size_t> order(count);
    std::iota(order.begin(), order.end(), 0);
    const auto by = [desc = tableState_.sortDescending()](const auto& l, const auto& r) { return desc ? r < l : l < r; };
    std::ranges::stable_sort(order, [&](size_t a, size_t b) {
        if (bySize && entries_[a].size != entries_[b].size)
            return by(entries_[a].size, entries_[b].size);
        if (byModified && entries_[a].modified != entries_[b].modified)
            return by(entries_[a].modified, entries_[b].modified);
        if (byFolder)
            if (const int cmp = folderKeys[a].compare(folderKeys[b]); cmp != 0)
                return by(cmp, 0);
        if (!bySize && !byModified && !byFolder)
            if (const int cmp = nameKeys[a].compare(nameKeys[b]); cmp != 0)
                return by(cmp, 0);
        return nameKeys[a].compare(nameKeys[b]) < 0;
    });
    const int oldCurrent = std::exchange(current_, -1), oldAnchor = std::exchange(anchor_, -1);
    const int oldBandCurrent = std::exchange(bandCurrent_, -1), oldBandAnchor = std::exchange(bandAnchor_, -1);
    std::vector<uint8_t> sortedBandBase;
    if (!bandBase_.empty())
        sortedBandBase.reserve(count);
    std::vector<Entry> sorted;
    sorted.reserve(count);
    for (size_t idx : order) {
        const int next = int(sorted.size());
        if (int(idx) == oldCurrent)
            current_ = next;
        if (int(idx) == oldAnchor)
            anchor_ = next;
        if (int(idx) == oldBandCurrent)
            bandCurrent_ = next;
        if (int(idx) == oldBandAnchor)
            bandAnchor_ = next;
        if (!bandBase_.empty())
            sortedBandBase.push_back(idx < bandBase_.size() ? bandBase_[idx] : 0);
        sorted.push_back(std::move(entries_[idx]));
    }
    bandBase_ = std::move(sortedBandBase);
    beginResetModel();
    entries_ = std::move(sorted);
    endResetModel();
    emit selectionChanged();
}

void FileSearchPage::select(int row, int how)
{
    if (row < 0)
        return selectNone();
    Q_ASSERT(row < int(entries_.size()));
    current_ = row;
    if (how == FileBrowser::Range && anchor_ >= 0) {
        const int low = std::min(anchor_, row), high = std::max(anchor_, row);
        selectedCount_ = 0;
        for (int i = 0; i < int(entries_.size()); ++i)
            selectedCount_ += (entries_[size_t(i)].selected = i >= low && i <= high);
    } else if (how == FileBrowser::Toggle) {
        anchor_ = row;
        bool& selected = entries_[size_t(row)].selected;
        selected = !selected;
        selectedCount_ += selected ? 1 : -1;
    } else {
        anchor_ = row;
        for (Entry& e : entries_)
            e.selected = false;
        entries_[size_t(row)].selected = true;
        selectedCount_ = 1;
    }
    tellSelection();
}

void FileSearchPage::selectBand(const QList<int>& ranges, int modifiers, bool start, int current)
{
    if (start) {
        bandBase_.resize(entries_.size());
        for (size_t i = 0; i < entries_.size(); ++i)
            bandBase_[i] = entries_[i].selected;
        bandCurrent_ = current_;
        bandAnchor_ = anchor_;
    }
    const bool toggle = (modifiers & Qt::ControlModifier) != 0, add = (modifiers & Qt::ShiftModifier) != 0;
    selectedCount_ = 0;
    for (size_t i = 0; i < entries_.size(); ++i)
        selectedCount_ += (entries_[i].selected = (toggle || add) && i < bandBase_.size() && bandBase_[i] != 0);
    for (qsizetype i = 0; i < ranges.size(); i += 2) {
        for (int row = ranges[i]; row <= ranges[i + 1]; ++row) {
            Q_ASSERT(row >= 0 && row < int(entries_.size()));
            const bool next = !(toggle && !add && size_t(row) < bandBase_.size() && bandBase_[size_t(row)] != 0);
            if (std::exchange(entries_[size_t(row)].selected, next) != next)
                selectedCount_ += next ? 1 : -1;
        }
    }
    if (!ranges.isEmpty()) {
        const int lead = current >= 0 ? current : ranges.last();
        Q_ASSERT(lead >= 0 && lead < int(entries_.size()));
        current_ = anchor_ = lead;
    }
    tellSelection();
}

void FileSearchPage::cancelBand()
{
    selectedCount_ = 0;
    for (size_t i = 0; i < entries_.size(); ++i)
        selectedCount_ += (entries_[i].selected = i < bandBase_.size() && bandBase_[i] != 0);
    current_ = bandCurrent_ < int(entries_.size()) ? bandCurrent_ : -1;
    anchor_ = bandAnchor_ < int(entries_.size()) ? bandAnchor_ : -1;
    tellSelection();
}

void FileSearchPage::setAllSelected(bool selected)
{
    if (!selected && selectedCount_ == 0)
        return;
    for (Entry& e : entries_)
        e.selected = selected;
    selectedCount_ = selected ? int(entries_.size()) : 0;
    tellSelection();
}

void FileSearchPage::tellSelection()
{
    if (!entries_.empty())
        emit dataChanged(index(0), index(int(entries_.size()) - 1), {SelectedRole});
    emit selectionChanged();
}

void FileSearchPage::activate(int row)
{
    Q_ASSERT(row >= 0 && row < int(entries_.size()));
    const Entry& e = entries_[size_t(row)];
    if (e.isFolder())
        services_.reveal(placeId_, fullPath(e));
    else
        services_.open(place_, fullPath(e), false);
}

void FileSearchPage::open()
{
    if (const int row = singleSelectedRow(); row >= 0) activate(row);
}
void FileSearchPage::locate()
{
    if (const int row = singleSelectedRow(); row >= 0) services_.reveal(placeId_, fullPath(entries_[size_t(row)]));
}
void FileSearchPage::edit()
{
    for (const Entry& e : entries_)
        if (e.selected && !e.isFolder()) services_.open(place_, fullPath(e), true);
}

void FileSearchPage::downloadTo(const QUrl& folder)
{
    if (const QList<FilePath> paths = folder.isLocalFile() ? selectedPaths() : QList<FilePath>{}; !paths.isEmpty())
        services_.copy({.source = place_, .target = services_.place(LocalPlace::localId), .from = paths, .to = LocalFiles::path(folder.toLocalFile())});
}

void FileSearchPage::download() { downloadTo(QUrl::fromLocalFile(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation))); }

void FileSearchPage::copyPath()
{
    QStringList lines;
    for (const FilePath& path : selectedPaths())
        lines << place_->text(path);
    if (!lines.isEmpty())
        QGuiApplication::clipboard()->setText(lines.join(u'\n'));
}

void FileSearchPage::askToRemove(bool trash)
{
    const QList<FilePath> paths = selectedPaths();
    if (paths.isEmpty())
        return;
    confirmDeleteFiles(services_.windows, window(), joinedNames(int(paths.size()), paths.first().name()), trash,
                       [self = QPointer(this), place = place_, paths](bool useTrash) {
                           if (!self)
                               return;
                           self->deleteJobs_.add([self, place, paths, useTrash](const std::stop_token& stop) {
                               FileError error;
                               const auto files = place->open(stop, &error);
                               QSet<FilePath> removed;
                               QString firstError = files ? QString() : error.text;
                               for (const FilePath& path : files ? paths : QList<FilePath>{}) {
                                   if (stop.stop_requested())
                                       break;
                                   FileError oneError;
                                   if (const bool ok = useTrash ? files->trash(path, &oneError) : removeTree(*files, path, stop, &oneError);
                                       ok || oneError.kind == FileError::Kind::NotFound)
                                       removed.insert(path);
                                   else if (firstError.isEmpty())
                                       firstError = oneError.text;
                               }
                               QMetaObject::invokeMethod(qApp, [self, place, removed, firstError] {
                                   if (!self)
                                       return;
                                   if (!removed.isEmpty()) {
                                       if (self->placeId_ == place->id())
                                           self->removeDeleted(removed);
                                       self->services_.refreshPlace(place->id());
                                   }
                                   if (!firstError.isEmpty())
                                       self->services_.windows.setStatus(self->window(), firstError);
                               });
                           });
                       });
}

void FileSearchPage::removeDeleted(const QSet<FilePath>& removed)
{
    const auto wasRemoved = [&](const FilePath& path) {
        for (FilePath current = path;; current = current.parent()) {
            if (removed.contains(current))
                return true;
            if (current == root_ || current.parent() == current)
                return false;
        }
    };
    beginResetModel();
    std::erase_if(entries_, [&](const Entry& e) { return wasRemoved(fullPath(e)); });
    bandBase_.clear();
    bandCurrent_ = bandAnchor_ = -1;
    selectedCount_ = 0;
    for (const Entry& e : entries_)
        selectedCount_ += e.selected;
    current_ = std::min(current_, int(entries_.size()) - 1);
    anchor_ = std::min(anchor_, int(entries_.size()) - 1);
    endResetModel();
    emit selectionChanged();
    emit stateChanged();
}

QString FileSearchPage::sizeText(qint64 bytes) const { return FilesPage::sizeText(bytes, services_.windows); }
QString FileSearchPage::timeText(qint64 seconds) const { return QLocale().toString(QDateTime::fromSecsSinceEpoch(seconds), QLocale::ShortFormat); }

} // namespace muxora
