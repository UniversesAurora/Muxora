#include "files_page.hpp"

#include "files/directory_compare.hpp"
#include "files/file_bookmarks.hpp"
#include "files/file_masks.hpp"
#include "files/local_files.hpp"

#include <QClipboard>
#include <QCollator>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QHash>
#include <QMimeData>
#include <QPointer>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto bookmarksSetting = u"files.bookmarks"_s;
const auto sizeFormatSetting = u"files.sizeFormat"_s;
const auto maskField = u"mask"_s;
const auto bookmarkNameField = u"name"_s;
const auto bookmarkScopeField = u"scope"_s;

QString pastedPath(const QString& text)
{
    QString s = text.trimmed();
    if (s.size() >= 2 && s.front() == u'"' && s.back() == u'"')
        s = s.mid(1, s.size() - 2).trimmed();
    if (s.isEmpty() || s.contains(u'\n') || s.contains(u'\r'))
        return {};
    if (s == u"~" || s.startsWith(u"~/") || s.startsWith(u"~\\")
        || s.startsWith(u'/') || s.startsWith(u"\\\\")
        || (s.size() >= 3 && s[0].isLetter() && s[1] == u':' && (s[2] == u'\\' || s[2] == u'/')))
        return s;
    return {};
}

std::optional<FilePath> mirroredFolder(const FilePath& baseFrom, const FilePath& nowFrom, const FilePath& baseOther,
                                       bool fromServer, bool otherServer)
{
    if (baseFrom.bytes.isEmpty() || nowFrom.bytes.isEmpty() || baseOther.bytes.isEmpty())
        return {};
    const auto split = [](const FilePath& path) {
        QByteArrayList parts;
        for (const QByteArray& part : path.bytes.split('/'))
            if (!part.isEmpty()) parts << part;
        return parts;
    };
    const QByteArrayList oldParts = split(baseFrom);
    const QByteArrayList newParts = split(nowFrom);
    const LocalFiles local;
    const auto same = [&](const QByteArray& a, const QByteArray& b) {
        return fromServer ? a == b : local.nameKey(a) == local.nameKey(b);
    };
    qsizetype common = 0;
    while (common < oldParts.size() && common < newParts.size() && same(oldParts[common], newParts[common]))
        ++common;
    if (LocalFiles::hasDrives && !fromServer && common == 0 && !oldParts.isEmpty() && !newParts.isEmpty())
        return {}; // Another drive.
    const qsizetype upSteps = oldParts.size() - common;
    FilePath target = baseOther;
    for (qsizetype i = 0; i < upSteps; ++i) {
        const FilePath parent = target.parent();
        if (parent == target)
            return {};
        if (LocalFiles::hasDrives && !otherServer && parent.bytes == "/" && common < newParts.size())
            return {}; // That would be a drive.
        target = parent;
    }
    for (qsizetype i = common; i < newParts.size(); ++i)
        target = target.child(otherServer ? newParts[i] : local.nameFor(newParts[i]));
    return target;
}

QString bookmarkDetail(const FileBookmark& item, const QHash<QString, QString>& placeNames,
                       const std::function<std::shared_ptr<FilePlace>(const QString&)>& lookup)
{
    const auto describe = [&](const QString& placeId, const FilePath& folder) {
        const auto place = lookup(placeId);
        const QString pathText = place ? place->text(folder) : folder.text();
        const QString name = placeNames.value(placeId, placeId);
        return name.isEmpty() ? pathText : name + u": "_s + pathText;
    };
    const QString first = describe(item.place, item.folder);
    return item.isPaired() ? first + u"  |  "_s + describe(item.otherPlace, item.otherFolder) : first;
}

struct BookmarkEntry {
    FileBookmark item;
    QString title;
};

QList<BookmarkEntry> bookmarkEntries(const FileServices& services)
{
    QList<BookmarkEntry> entries;
    for (const FileBookmark& item : FileBookmark::fromJson(services.windows.settings().value(bookmarksSetting).toArray())) {
        const auto place = services.place(item.place);
        if (!place || (item.isPaired() && !services.place(item.otherPlace)))
            continue;
        entries.append({item, item.name.isEmpty() ? place->text(item.folder) : item.name});
    }
    QCollator order;
    order.setNumericMode(true);
    order.setCaseSensitivity(Qt::CaseInsensitive);
    std::ranges::stable_sort(entries, [&](const BookmarkEntry& a, const BookmarkEntry& b) { return order.compare(a.title, b.title) < 0; });
    return entries;
}

} // namespace

QString FilesPage::sizeFormat() const
{
    const QString value = services_.windows.settings().value(sizeFormatSetting).toString();
    return value == u"bytes" || value == u"kb" ? value : u"auto"_s;
}

QString FilesPage::sizeText(qint64 bytes, WindowManager& windows)
{
    const qint64 clamped = std::max<qint64>(0, bytes);
    const QString format = windows.settings().value(sizeFormatSetting).toString();
    if (format == "bytes"_L1)
        return QLocale().toString(clamped) + u" B"_s;
    if (format == "kb"_L1)
        return QLocale().toString(clamped == 0 ? qint64(0) : (clamped + 1023) / 1024) + u" KB"_s;
    return QLocale().formattedDataSize(clamped, 1, QLocale::DataSizeTraditionalFormat);
}

void FilesPage::show(int side, const QString& place, const FilePath& folder)
{
    if (sides_[size_t(side)]->placeId() == place)
        sides_[size_t(side)]->open(folder);
    else
        setPlace(side, place, folder);
}

void FilesPage::stopSync()
{
    if (!synced_)
        return;
    synced_.reset();
    emit syncBrowsingChanged();
}

void FilesPage::setTreeShown(bool shown)
{
    if (tree_.active() == shown)
        return;
    if (shown)
        syncTree();
    tree_.setActive(shown);
}

void FilesPage::toggleTree()
{
    treeVisible_ = !treeVisible_;
    save();
    emit treeChanged();
}

void FilesPage::syncTree()
{
    if (!sides_[size_t(active_)])
        return;
    const FileBrowser& active = browser();
    tree_.setLocation(active.place(), active.folder(), active.showsHidden());
}

void FilesPage::openFromTree(int row)
{
    const FilePath folder = tree_.pathAt(row);
    if (!folder.bytes.isEmpty() && folder != browser().folder())
        browser().open(folder);
}

void FilesPage::dropOnTree(int row, const QList<QUrl>& urls, const QByteArray& ours)
{
    const FilePath folder = tree_.pathAt(row);
    if (!folder.bytes.isEmpty())
        dropIntoFolder(active_, folder, urls, ours);
}

void FilesPage::pasteMime(const QMimeData* data)
{
    if (!data)
        return;
    const Files files = filesFrom(data->urls(), data->data(dragType));
    if (files.place && !files.paths.isEmpty()) {
        put(files, browser(), browser().place(), browser().folder());
        if (files.cut)
            QGuiApplication::clipboard()->clear();
        return;
    }
    if (data->hasText()) {
        if (const QString path = pastedPath(data->text()); !path.isEmpty())
            browser().openAddress(path);
    }
}

bool FilesPage::applyMask(FileBrowser& side, const QString& raw, bool select)
{
    const QString mask = raw.trimmed();
    if (mask.isEmpty() || !side.selectMatching(mask, select).isEmpty())
        return false;
    if (services_.rememberMask)
        services_.rememberMask(mask);
    return true;
}

bool FilesPage::matchCommand(const CommandContext& context, bool select)
{
    if (context.args.contains(maskField)) {
        return applyMask(browser(), context.args.value(maskField).toString(), select);
    }
    askMask(select);
    return true;
}

bool FilesPage::selectMatchingCommand(const CommandContext& context) { return matchCommand(context, true); }
bool FilesPage::unselectMatchingCommand(const CommandContext& context) { return matchCommand(context, false); }

void FilesPage::askMask(bool select)
{
    const QStringList recent = services_.recentMasks ? services_.recentMasks() : QStringList();
    DialogRequest request;
    request.name = u"SelectMaskDialog"_s;
    request.title = select ? QCoreApplication::translate("Muxora", "Select matching")
                           : QCoreApplication::translate("Muxora", "Unselect matching");
    request.acceptText = select ? QCoreApplication::translate("Muxora", "Select")
                                : QCoreApplication::translate("Muxora", "Unselect");
    DialogField field{maskField, QCoreApplication::translate("Muxora", "Mask"), DialogField::Kind::Text,
                      recent.isEmpty() ? u"*"_s : recent.first()};
    for (const QString& mask : recent)
        field.choices.append({mask, mask});
    request.fields = {field};
    request.minimumSize = QSize(400, 0);
    request.acceptable = [](const QVariantMap& values) { return !values.value(maskField).toString().trimmed().isEmpty(); };
    request.problem = [](const QVariantMap& values) {
        const QString mask = values.value(maskField).toString().trimmed();
        QString error;
        return !mask.isEmpty() && !FileMasks::parse(mask, &error) ? error : QString();
    };
    request.accepted = [self = QPointer(this), side = QPointer(&browser()), select](const QVariantMap& values) {
        if (self && side)
            self->applyMask(*side, values.value(maskField).toString(), select);
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::swapSides()
{
    std::swap(sides_[0], sides_[1]);
    std::swap(views_[0], views_[1]);
    std::swap(renaming_[0], renaming_[1]);
    if (synced_)
        std::swap((*synced_)[0], (*synced_)[1]);
    follows_ = window_system::PaneId();
    save();
    emit sidesChanged();
    emit viewsChanged();
    syncTree();
}

void FilesPage::openOtherFolder()
{
    stopSync();
    const FileBrowser& other = *sides_[size_t(1 - active_)];
    show(active_, other.placeId(), other.folder());
}

void FilesPage::openInOther()
{
    stopSync();
    show(1 - active_, browser().placeId(), browser().selectedPaths().first());
}

void FilesPage::toggleSyncBrowsing()
{
    if (synced_)
        synced_.reset();
    else
        synced_ = std::array{left()->folder(), right()->folder()};
    emit syncBrowsingChanged();
    tell(synced_ ? QCoreApplication::translate("Muxora", "Synchronized browsing turned on")
                 : QCoreApplication::translate("Muxora", "Synchronized browsing turned off"));
}

void FilesPage::onFolderChanged(int side)
{
    if (side == active_)
        syncTree();
    if (!synced_ || !right())
        return;
    FileBrowser& source = *sides_[size_t(side)];
    FileBrowser& other = *sides_[size_t(1 - side)];
    const auto target = mirroredFolder((*synced_)[size_t(side)], source.folder(), (*synced_)[size_t(1 - side)],
                                       source.place()->isServer(), other.place()->isServer());
    if (!target) {
        stopSync();
        tell(QCoreApplication::translate("Muxora", "Synchronized browsing stopped: no matching folder in the other pane."));
        return;
    }
    if (*target != other.folder())
        other.open(*target);
}

void FilesPage::selectDifferent()
{
    const auto leftPlace = left()->place();
    const auto rightPlace = right()->place();
    const FilePath leftFolder = left()->folder();
    const FilePath rightFolder = right()->folder();
    if (leftFolder.bytes.isEmpty() || rightFolder.bytes.isEmpty())
        return;
    compareJobs_.add([self = QPointer(this), leftPlace, rightPlace, leftFolder, rightFolder](const std::stop_token& stop) {
        FileError error;
        const std::shared_ptr<FileSystem> leftFiles = leftPlace->open(stop, &error);
        const std::shared_ptr<FileSystem> rightFiles = leftFiles
            ? (leftPlace == rightPlace ? leftFiles : rightPlace->open(stop, &error))
            : nullptr;
        std::optional<QList<CompareStep>> steps;
        if (leftFiles && rightFiles && !stop.stop_requested()) {
            const CompareOptions options{.direction = CompareOptions::Direction::Both, .by = CompareOptions::By::Either,
                                         .removeExtra = false, .below = false};
            steps = compareDirectories(*leftFiles, *rightFiles, leftFolder, rightFolder, options, stop, {}, &error);
        }
        if (stop.stop_requested())
            return;
        QMetaObject::invokeMethod(qApp, [self, leftPlace, rightPlace, leftFolder, rightFolder, steps = std::move(steps), error] {
            if (!self || !self->left() || !self->right()
                || self->left()->place() != leftPlace || self->left()->folder() != leftFolder
                || self->right()->place() != rightPlace || self->right()->folder() != rightFolder)
                return;
            if (!steps) {
                if (!error.text.isEmpty())
                    self->tell(error.text);
                return;
            }
            QSet<QByteArray> onLeft, onRight;
            for (const CompareStep& step : *steps) {
                if (step.action != CompareStep::Action::CopyLeft && step.left)
                    onLeft.insert(step.left->name);
                if (step.action != CompareStep::Action::CopyRight && step.right)
                    onRight.insert(step.right->name);
            }
            self->left()->selectNames(onLeft);
            self->right()->selectNames(onRight);
            if (self->left()->selectedCount() == 0 && self->right()->selectedCount() == 0)
                self->tell(QCoreApplication::translate("Muxora", "The two folders have the same files"));
        });
    });
}

void FilesPage::goHome()
{
    browser().openAddress(u"~"_s);
}

void FilesPage::goRoot()
{
    // From the top of a drive on to all of them.
    const FilePath folder = browser().folder();
    const FilePath top = browser().place()->isServer() ? FilePath{"/"} : LocalFiles::root(folder);
    browser().open(top != folder || folder.bytes.startsWith("//") ? top : FilePath{"/"});
}

void FilesPage::openInExplorer()
{
    const QString path = LocalFiles::native(browser().folder());
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        tell(QCoreApplication::translate("Muxora", "The folder could not be opened: %1").arg(path));
}

void FilesPage::addBookmark()
{
    SettingsRegistry& settings = services_.windows.settings();
    QList<FileBookmark> list = FileBookmark::fromJson(settings.value(bookmarksSetting).toArray());
    auto existing = list.end();
    if (right()) {
        existing = std::ranges::find_if(list, [this](const FileBookmark& item) {
            return item.isPaired() && item.place == left()->placeId() && item.folder == left()->folder()
                && item.otherPlace == right()->placeId() && item.otherFolder == right()->folder();
        });
    }
    if (existing == list.end()) {
        existing = std::ranges::find_if(list, [this](const FileBookmark& item) {
            return !item.isPaired() && item.place == browser().placeId() && item.folder == browser().folder();
        });
    }
    if (existing != list.end()) {
        list.erase(existing);
        settings.setValue(bookmarksSetting, FileBookmark::toJson(list));
        tell(QCoreApplication::translate("Muxora", "Bookmark removed"));
        return;
    }
    DialogRequest request;
    request.name = u"AddBookmarkDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Add bookmark");
    request.text = QCoreApplication::translate("Muxora", "Use / in the name to put bookmarks in a group, such as Work/Logs.");
    request.acceptText = QCoreApplication::translate("Muxora", "Add");
    const QString folderName = QString::fromUtf8(browser().folder().name());
    request.fields = {{bookmarkNameField, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text,
                       folderName.isEmpty() ? browser().address() : folderName}};
    if (right()) {
        request.fields.append({.id = bookmarkScopeField, .label = QCoreApplication::translate("Muxora", "Save"),
                               .kind = DialogField::Kind::Choice, .value = u"one"_s,
                               .choices = {{QCoreApplication::translate("Muxora", "This folder"), u"one"_s},
                                           {QCoreApplication::translate("Muxora", "Both folders"), u"both"_s}}});
    }
    request.minimumSize = QSize(400, 0);
    request.acceptable = [](const QVariantMap& values) { return !values.value(bookmarkNameField).toString().trimmed().isEmpty(); };
    request.accepted = [self = QPointer(this)](const QVariantMap& values) {
        if (!self)
            return;
        FileBookmark item;
        item.name = values.value(bookmarkNameField).toString().trimmed();
        if (self->right() && values.value(bookmarkScopeField).toString() == u"both") {
            item.place = self->left()->placeId();
            item.folder = self->left()->folder();
            item.otherPlace = self->right()->placeId();
            item.otherFolder = self->right()->folder();
        } else {
            item.place = self->browser().placeId();
            item.folder = self->browser().folder();
        }
        SettingsRegistry& reg = self->services_.windows.settings();
        QList<FileBookmark> all = FileBookmark::fromJson(reg.value(bookmarksSetting).toArray());
        const auto same = std::ranges::find_if(all, [&](const FileBookmark& b) { return b.name.compare(item.name, Qt::CaseInsensitive) == 0; });
        if (same != all.end())
            *same = std::move(item);
        else
            all.append(std::move(item));
        reg.setValue(bookmarksSetting, FileBookmark::toJson(all));
        self->tell(QCoreApplication::translate("Muxora", "Bookmark added"));
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::openBookmark(const FileBookmark& chosen)
{
    if (chosen.isPaired()) {
        stopSync();
        if (!right()) {
            views_[1] = views_[0];
            addSide(1, chosen.otherPlace, chosen.otherFolder);
            emit sidesChanged();
            emit viewsChanged();
        } else {
            show(1, chosen.otherPlace, chosen.otherFolder);
        }
        show(0, chosen.place, chosen.folder);
        save();
    } else {
        show(active_, chosen.place, chosen.folder);
    }
}

bool FilesPage::openBookmark(const QString& name)
{
    if (name.isEmpty())
        return false;
    const QList<BookmarkEntry> entries = bookmarkEntries(services_);
    const auto found = std::ranges::find_if(entries, [&](const BookmarkEntry& entry) { return entry.title == name; });
    if (found == entries.end())
        return false;
    openBookmark(found->item);
    return true;
}

bool FilesPage::openBookmarkCommand(const CommandContext& context)
{
    if (context.args.contains(u"bookmark"_s)) {
        return openBookmark(context.args.value(u"bookmark"_s).toString());
    }
    goToBookmark();
    return true;
}

void FilesPage::goToBookmark()
{
    PickRequest request;
    request.name = u"BookmarkPicker"_s;
    request.title = QCoreApplication::translate("Muxora", "Bookmarks");
    request.placeholder = QCoreApplication::translate("Muxora", "Filter");
    QHash<QString, QString> placeNames;
    for (const QVariant& place : services_.places())
        placeNames.insert(place.toMap()[u"value"_s].toString(), place.toMap()[u"text"_s].toString());
    QList<BookmarkEntry> entries = bookmarkEntries(services_);
    for (int i = 0; i < entries.size(); ++i) {
        const BookmarkEntry& entry = entries[i];
        request.items.append({QString::number(i), entry.title,
                              bookmarkDetail(entry.item, placeNames, services_.place),
                              entry.item.isPaired() ? u"splitRight"_s : u"folder"_s});
    }
    request.picked = [self = QPointer(this), entries = std::move(entries)](const QString& id) {
        const int index = id.toInt();
        if (self && index >= 0 && index < entries.size())
            self->openBookmark(entries[index].item);
    };
    services_.workspace.pick(window(), std::move(request));
}

} // namespace muxora
