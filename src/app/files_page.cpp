#include "files_page.hpp"

#include "files/file_operations.hpp"
#include "files/local_files.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMimeData>
#include <QPointer>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const std::array placeKeys = {u"place"_s, u"otherPlace"_s};
const std::array folderKeys = {u"folder"_s, u"otherFolder"_s};
const std::array viewKeys = {u"view"_s, u"otherView"_s};
const auto followsKey = u"follows"_s;
const auto followingKey = u"following"_s;
const auto directoryKey = u"directory"_s; // Of terminals.
const auto splitRatioKey = u"splitRatio"_s;
const auto treeKey = u"tree"_s;
const auto treeWidthKey = u"treeWidth"_s;

constexpr std::array<QLatin1StringView, 5> viewModes = {
    "largeIcons"_L1, "smallIcons"_L1, "list"_L1, "details"_L1, "thumbnails"_L1,
};

struct SortRole {
    FileBrowser::Column column;
    QLatin1StringView role;
};
constexpr std::array<SortRole, 9> sortRoles = {{
    {FileBrowser::Name, "name"_L1},
    {FileBrowser::Size, "size"_L1},
    {FileBrowser::Modified, "modified"_L1},
    {FileBrowser::Permissions, "permissions"_L1},
    {FileBrowser::Owner, "owner"_L1},
    {FileBrowser::Extension, "extension"_L1},
    {FileBrowser::Group, "group"_L1},
    {FileBrowser::Type, "type"_L1},
    {FileBrowser::LinkTarget, "linkTarget"_L1},
}};

const auto nameField = u"name"_s;
const auto targetField = u"target"_s;
const auto permissionsField = u"permissions"_s;
const auto belowField = u"below"_s;
const auto entersField = u"enters"_s;

enum class Needs { Nothing, Some, One, Elsewhere, Both, Rows, Restore, FileRow, FolderInBoth, LocalFolder };

QString joinedNames(const QList<FileInfo>& infos)
{
    if (infos.size() == 1)
        return QString::fromUtf8(infos.first().name);
    return QCoreApplication::translate("Muxora", "%n items", nullptr, int(infos.size()));
}

} // namespace

FilesPage::FilesPage(const FileServices& services, PaneId pane) : services_(services), pane_(pane)
{
    const QVariantMap state = services_.windows.paneOptions(pane).state;
    follows_ = QUuid::fromString(state.value(followsKey).toString());
    following_ = state.value(followingKey).toBool();
    splitRatio_ = std::clamp(state.value(splitRatioKey, 0.5).toDouble(), 0.1, 0.9);
    treeVisible_ = state.value(treeKey, false).toBool();
    treeWidth_ = std::max(0.0, state.value(treeWidthKey, treeWidth_).toDouble());
    const QString fallback = services_.lastView && isValidView(services_.lastView()) ? services_.lastView() : u"details"_s;
    const QString leftSaved = state.value(viewKeys[0]).toString();
    views_[0] = isValidView(leftSaved) ? leftSaved : fallback;
    const QString rightSaved = state.value(viewKeys[1]).toString();
    views_[1] = isValidView(rightSaved) ? rightSaved : views_[0];
    addSide(0, state.value(placeKeys[0]).toString(), FilePath::decoded(state.value(folderKeys[0]).toString()));
    if (state.contains(placeKeys[1]))
        addSide(1, state.value(placeKeys[1]).toString(), FilePath::decoded(state.value(folderKeys[1]).toString()));
    connect(&services_.windows, &WindowManager::paneStateChanged, this, &FilesPage::follow);
    connect(&services_.windows.settings(), &SettingsRegistry::changed, this, [this](const QStringList& ids) {
        if (ids.contains("files.sizeFormat"_L1))
            emit sizeFormatChanged();
    });
}

bool FilesPage::isValidView(const QString& mode)
{
    return std::ranges::any_of(viewModes, [&](QLatin1StringView known) { return mode == known; });
}

QVariantList FilesPage::normalizeColumns(const QVariantList& columns)
{
    QVariantList result;
    QSet<QString> seen;
    QVariantMap nameEntry;
    for (const QVariant& item : columns) {
        const QVariantMap map = item.toMap();
        const QString role = map.value(u"role"_s).toString();
        if (role.isEmpty() || seen.contains(role))
            continue;
        seen.insert(role);
        QVariantMap clean{{u"role"_s, role}, {u"shown"_s, role == "name"_L1 ? true : map.value(u"shown"_s, true).toBool()}};
        if (const double width = map.value(u"width"_s).toDouble(); width > 0)
            clean.insert(u"width"_s, width);
        if (role == "name"_L1)
            nameEntry = clean;
        else
            result.append(clean);
    }
    if (!nameEntry.isEmpty())
        result.prepend(nameEntry);
    return result;
}

int FilesPage::renameSelectionEnd(const QString& name, bool isFolder)
{
    if (isFolder)
        return int(name.size());
    const qsizetype dot = name.lastIndexOf(u'.');
    if (dot <= 0 || dot + 1 >= name.size())
        return int(name.size());
    if (std::ranges::all_of(QStringView(name).first(dot), [](QChar c) { return c == u'.'; }))
        return int(name.size());
    return int(dot);
}

QVariantMap FilesPage::stateFor(const QString& place, const FilePath& folder, PaneId follows)
{
    QVariantMap state{{placeKeys[0], place}, {folderKeys[0], folder.encoded()}};
    if (!follows.isNull()) {
        state.insert(followsKey, follows.toString());
        state.insert(followingKey, true);
    }
    return state;
}

void FilesPage::addSide(int side, const QString& id, const FilePath& folder)
{
    std::shared_ptr<FilePlace> place = services_.place(id);
    auto& browser = sides_[size_t(side)];
    browser = std::make_unique<FileBrowser>(place ? place : services_.place(LocalPlace::localId), place ? folder : FilePath());
    if (side > 0)
        browser->setShowsHidden(left()->showsHidden());
    connect(browser.get(), &FileBrowser::folderChanged, this, &FilesPage::save);
    connect(browser.get(), &FileBrowser::folderChanged, this, [this, from = browser.get()] {
        onFolderChanged(from == sides_[1].get() ? 1 : 0);
    });
    connect(browser.get(), &FileBrowser::changeFailed, this, &FilesPage::tell);
    connect(browser.get(), &FileBrowser::changed, this, [this, from = browser.get()] { emit changed(from); });
    connect(browser.get(), &FileBrowser::activated, this, [this, from = browser.get()](const FilePath& file) { services_.open(from->place(), file, false); });
}

QVariantMap FilesPage::state() const
{
    QVariantMap state = stateFor(left()->placeId(), left()->folder(), follows_);
    state.insert(viewKeys[0], views_[0]);
    if (treeVisible_) {
        state.insert(treeKey, true);
        state.insert(treeWidthKey, treeWidth_);
    }
    if (!follows_.isNull())
        state.insert(followingKey, following_);
    if (right()) {
        state.insert(placeKeys[1], right()->placeId());
        state.insert(folderKeys[1], right()->folder().encoded());
        state.insert(viewKeys[1], views_[1]);
        state.insert(splitRatioKey, splitRatio_);
    }
    return state;
}

void FilesPage::save()
{
    services_.windows.setPaneState(pane_, state());
    const QString name = QString::fromUtf8(left()->folder().name());
    services_.windows.setPaneTitle(pane_, name.isEmpty() ? left()->address() : name);
}

void FilesPage::follow(const PaneId& changed)
{
    if (!following_ || changed != follows_)
        return;
    const QString directory = services_.windows.paneOptions(follows_).state.value(directoryKey).toString();
    if (const FilePath folder = left()->place()->path(directory); !directory.isEmpty() && folder != left()->folder())
        left()->open(folder);
}

WindowId FilesPage::window() const
{
    const auto& model = services_.windows.model();
    const auto* group = model.group(model.groupForTab(model.tabForPane(pane_)));
    return group ? group->windowId : WindowId();
}

void FilesPage::tell(const QString& text) const
{
    services_.windows.setStatus(window(), text);
}

void FilesPage::setActive(int side)
{
    if (std::exchange(active_, side) != side) {
        emit activeChanged();
        syncTree();
    }
}

void FilesPage::setView(int side, const QString& mode)
{
    Q_ASSERT(side == 0 || side == 1);
    if (!isValidView(mode))
        return;
    if (services_.rememberView)
        services_.rememberView(mode);
    if (views_[size_t(side)] == mode)
        return;
    views_[size_t(side)] = mode;
    save();
    emit viewsChanged();
}

QVariantList FilesPage::columns() const
{
    return services_.columns ? services_.columns() : QVariantList();
}

void FilesPage::setColumns(const QVariantList& columns)
{
    if (services_.saveColumns)
        services_.saveColumns(normalizeColumns(columns));
}

QString FilesPage::sortRoleFor(int column) const
{
    const auto found = std::ranges::find(sortRoles, FileBrowser::Column(column), &SortRole::column);
    return found != sortRoles.end() ? QString::fromLatin1(found->role) : u"name"_s;
}

void FilesPage::sortByRole(int side, const QString& role)
{
    Q_ASSERT(side == 0 || side == 1);
    FileBrowser* target = sides_[size_t(side)].get();
    if (!target)
        return;
    const auto found = std::ranges::find_if(sortRoles, [&](const SortRole& entry) { return role == entry.role; });
    if (found != sortRoles.end())
        target->sortBy(found->column);
}

void FilesPage::setSortDescending(int side, bool descending)
{
    Q_ASSERT(side == 0 || side == 1);
    FileBrowser* target = sides_[size_t(side)].get();
    if (target && target->descending() != descending)
        target->sortBy(target->sortedBy());
}

QVariantMap FilesPage::beginRename(int side)
{
    const FileBrowser& target = *sides_[size_t(side)];
    if (target.selectedCount() != 1)
        return {};
    renaming_[size_t(side)] = target.selectedPaths().first();
    const int row = renamedRow(side);
    if (row < 0)
        return {};
    const QString name = QString::fromUtf8(renaming_[size_t(side)].name());
    return {{u"row"_s, row}, {u"name"_s, name}, {u"chosen"_s, renameSelectionEnd(name, target.isFolderAt(row))}};
}

int FilesPage::renamedRow(int side) const
{
    const FileBrowser& target = *sides_[size_t(side)];
    for (int row = 0; row < target.rowCount(); ++row) {
        if (target.data(target.index(row), FileBrowser::FileNameRole).toByteArray() == renaming_[size_t(side)].name())
            return row;
    }
    return -1;
}

QString FilesPage::renameProblem(int side, const QString& name) const
{
    const FileBrowser& target = *sides_[size_t(side)];
    const QByteArray old = renaming_[size_t(side)].name();
    if (name.isEmpty())
        return QCoreApplication::translate("Muxora", "Enter a name.");
    if (name == QString::fromUtf8(old))
        return {};
    const QByteArray wanted = name.toUtf8();
    const bool server = target.place()->isServer();
    const LocalFiles local;
    if (wanted.contains('/') || wanted == "." || wanted == ".." || (!server && local.nameFor(wanted) != wanted))
        return QCoreApplication::translate("Muxora", "A file cannot have this name.");
    const auto key = [&](const QByteArray& bytes) { return server ? bytes : local.nameKey(bytes); };
    for (int row = 0; row < target.rowCount(); ++row) {
        const QByteArray other = target.data(target.index(row), FileBrowser::FileNameRole).toByteArray();
        if (other != old && key(other) == key(wanted))
            return QCoreApplication::translate("Muxora", "A file with this name already exists.");
    }
    return {};
}

void FilesPage::finishRename(int side, const QString& name)
{
    const FilePath from = renaming_[size_t(side)];
    if (name == QString::fromUtf8(from.name()))
        return;
    FileBrowser& target = *sides_[size_t(side)];
    const FilePath to = target.folder().child(name.toUtf8());
    const LocalFiles local;
    // Where case makes no difference the new name is there already.
    const bool onlyCase = !target.place()->isServer() && local.nameKey(from.name()) == local.nameKey(to.name());
    target.change([from, to, onlyCase](FileSystem& files, const std::stop_token&, FileError* error) {
        return files.rename(from, to, onlyCase, error);
    }, to.name());
}

void FilesPage::setPlace(int side, const QString& id, const FilePath& folder)
{
    auto place = services_.place(id);
    if (!place)
        return;
    if (side == 0 && id != left()->placeId())
        follows_ = window_system::PaneId(); // That is another computer's terminal now.
    if (sides_[size_t(side)] && id != sides_[size_t(side)]->placeId())
        stopSync();
    sides_[size_t(side)]->setPlace(std::move(place), folder);
    if (side == active_)
        syncTree();
}

QString FilesPage::sizeText(qint64 bytes) const
{
    const qint64 clamped = std::max<qint64>(0, bytes);
    const QString format = sizeFormat();
    if (format == "bytes"_L1)
        return QLocale().toString(clamped) + u" B"_s;
    if (format == "kb"_L1)
        return QLocale().toString(clamped == 0 ? qint64(0) : (clamped + 1023) / 1024) + u" KB"_s;
    return QLocale().formattedDataSize(clamped, 1, QLocale::DataSizeTraditionalFormat);
}

QString FilesPage::timeText(qint64 seconds) const
{
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(seconds), QLocale::ShortFormat);
}

QString FilesPage::permissionsText(quint32 permissions) const
{
    QString text = u"rwxrwxrwx"_s;
    for (int i = 0; i < 9; ++i) {
        if (!(permissions & (0400u >> i)))
            text[i] = u'-';
    }
    // As ls shows them: small when the file can be executed as well.
    const std::tuple<quint32, int, char16_t, char16_t> special[] = {{04000, 2, u's', u'S'}, {02000, 5, u's', u'S'}, {01000, 8, u't', u'T'}};
    for (const auto& [bit, at, small, large] : special) {
        if (permissions & bit)
            text[at] = text[at] == u'x' ? small : large;
    }
    return text;
}

// Between views.

QVariantMap FilesPage::dragged(int side) const
{
    const FileBrowser& from = *sides_[size_t(side)];
    QJsonArray paths;
    QStringList urls;
    for (const FilePath& path : from.selectedPaths()) {
        paths << path.encoded();
        if (!from.place()->isServer())
            urls << QUrl::fromLocalFile(LocalFiles::native(path)).toString(QUrl::FullyEncoded);
    }
    QVariantMap data{{dragType, QJsonDocument(QJsonObject{{u"place"_s, from.placeId()}, {u"paths"_s, paths}}).toJson(QJsonDocument::Compact)}};
    if (!urls.isEmpty())
        data.insert(u"text/uri-list"_s, urls.join(u"\r\n"_s));
    return data;
}

OfferedFiles FilesPage::offered(int side) const
{
    const FileBrowser& from = *sides_[size_t(side)];
    return {.place = from.place(), .folder = from.folder(), .files = from.selected(), .type = dragType,
            .data = dragged(side).value(dragType).toByteArray(), .failed = [self = QPointer(this)](const QString& text) {
                QMetaObject::invokeMethod(qApp, [self, text] {
                    if (self)
                        self->tell(text);
                });
            }};
}

bool FilesPage::elsewhere() const
{
    return browser().place()->isServer() || LocalFiles::native(browser().folder()).startsWith(u"\\\\"_s);
}

bool FilesPage::dragFromServer(int side) const
{
    const bool server = sides_[size_t(side)]->place()->isServer();
    if (server)
        dragFiles(offered(side));
    return server;
}

FilesPage::Files FilesPage::filesFrom(const QList<QUrl>& urls, const QByteArray& ours) const
{
    Files files;
    if (!ours.isEmpty()) {
        const QJsonDocument data = QJsonDocument::fromJson(ours);
        files.place = services_.place(data[u"place"_s].toString());
        for (const QJsonValue& path : data[u"paths"_s].toArray())
            files.paths << FilePath::decoded(path.toString());
        files.cut = data[u"cut"_s].toBool();
        return files;
    }
    files.place = services_.place(LocalPlace::localId);
    for (const QUrl& url : urls) {
        if (url.isLocalFile())
            files.paths << LocalFiles::path(url.toLocalFile());
    }
    return files;
}

void FilesPage::drop(int side, int row, const QList<QUrl>& urls, const QByteArray& ours)
{
    FileBrowser& target = *sides_[size_t(side)];
    const FilePath folder = row < 0 ? target.folder() : target.folder().child(target.data(target.index(row), FileBrowser::FileNameRole).toByteArray());
    dropIntoFolder(side, folder, urls, ours);
}

void FilesPage::dropIntoFolder(int side, const FilePath& folder, const QList<QUrl>& urls, const QByteArray& ours)
{
    FileBrowser& target = *sides_[size_t(side)];
    Files files = filesFrom(urls, ours);
    if (!files.place || files.paths.isEmpty() || files.paths.contains(folder)
        || (files.place->id() == target.placeId()
            && (files.paths.first().parent() == folder
                || std::ranges::any_of(files.paths, [&](const FilePath& p) { return folder.bytes.startsWith(p.bytes + '/'); }))))
        return; // Let go where it was, or inside itself.
    // As Explorer does it. The drag itself only says what other programs may do.
    const bool copies = QGuiApplication::queryKeyboardModifiers() & Qt::ControlModifier;
    files.cut = !copies && files.place->id() == target.placeId() && !ours.isEmpty();
    if (!files.cut) {
        put(files, target, folder);
        return;
    }
    DialogRequest request;
    request.name = u"MoveFilesDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Move files");
    request.text = QCoreApplication::translate("Muxora", "Move %n items to %1?", nullptr, int(files.paths.size())).arg(target.place()->text(folder));
    request.acceptText = QCoreApplication::translate("Muxora", "Move");
    request.accepted = [self = QPointer(this), side, files, folder](const QVariantMap&) {
        if (self && self->sides_[size_t(side)])
            self->put(files, *self->sides_[size_t(side)], folder);
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::put(const Files& files, FileBrowser& target, const FilePath& folder)
{
    if (!files.cut || files.place->id() != target.placeId()) {
        copy(files, target.place(), folder);
        if (files.cut)
            tell(QCoreApplication::translate("Muxora", "Copied to another computer. The originals stay where they are."));
        return;
    }
    target.change([paths = files.paths, folder](FileSystem& system, const std::stop_token& stop, FileError* error) {
        return std::ranges::all_of(paths, [&](const FilePath& path) {
            return !stop.stop_requested() && system.rename(path, folder.child(path.name()), false, error);
        });
    });
}

void FilesPage::copy(const Files& files, const std::shared_ptr<FilePlace>& target, const FilePath& folder)
{
    const bool beside = files.place->id() == target->id() && files.paths.first().parent() == folder;
    services_.copy({.source = files.place, .target = target, .from = files.paths, .to = folder,
                    .whenExists = beside ? WhenExists::KeepBoth : WhenExists::Ask});
}

void FilesPage::uploadFiles(const QList<QUrl>& files)
{
    if (const Files chosen = filesFrom(files, {}); !chosen.paths.isEmpty())
        copy(chosen, browser().place(), browser().folder());
}

void FilesPage::downloadTo(const QUrl& folder)
{
    copy({browser().place(), browser().selectedPaths()}, services_.place(LocalPlace::localId), LocalFiles::path(folder.toLocalFile()));
}

void FilesPage::download()
{
    downloadTo(QUrl::fromLocalFile(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)));
}

void FilesPage::copyToOther()
{
    if (const auto& other = sides_[size_t(1 - active_)])
        copy({browser().place(), browser().selectedPaths()}, other->place(), other->folder());
}

void FilesPage::toClipboard(bool cut) const
{
    if (browser().place()->isServer() && !cut) {
        filesToClipboard(offered(active_));
        return;
    }
    auto* data = new QMimeData;
    const QVariantMap dragging = dragged(active_);
    QJsonObject ours = QJsonDocument::fromJson(dragging.value(dragType).toByteArray()).object();
    ours[u"cut"_s] = cut;
    data->setData(dragType, QJsonDocument(ours).toJson(QJsonDocument::Compact));
    if (!cut) // Others would only copy them.
        data->setData(u"text/uri-list"_s, dragging.value(u"text/uri-list"_s).toByteArray());
    QGuiApplication::clipboard()->setMimeData(data);
}

void FilesPage::paste()
{
    pasteMime(QGuiApplication::clipboard()->mimeData());
}

void FilesPage::refreshWhere(const QString& place, const std::optional<FilePath>& folder, const FileBrowser* except)
{
    for (const auto& side : sides_) {
        if (side && side.get() != except && side->placeId() == place && (!folder || side->folder() == *folder))
            side->refresh();
    }
    tree_.refresh(place, folder);
}

// Commands.

void FilesPage::open()
{
    if (browser().current() >= 0)
        browser().activate(browser().current());
}

void FilesPage::edit()
{
    for (const FileInfo& info : browser().selected()) {
        if (info.kind == FileInfo::Kind::File || (info.kind == FileInfo::Kind::Link && !info.leadsToDirectory))
            services_.open(browser().place(), browser().folder().child(info.name), true);
    }
}

void FilesPage::askForName(const QString& title, const QString& name, std::function<bool(FileSystem&, const FilePath&, FileError*)> make)
{
    DialogRequest request;
    request.name = u"FileNameDialog"_s;
    request.title = title;
    request.fields = {{nameField, {}, DialogField::Kind::Text, name}};
    request.minimumSize = QSize(380, 0);
    const auto entered = [](const QVariantMap& values) { return values.value(nameField).toString(); };
    request.acceptable = [entered](const QVariantMap& values) { return !entered(values).isEmpty(); };
    request.problem = [entered, server = browser().place()->isServer()](const QVariantMap& values) {
        const QByteArray wanted = entered(values).toUtf8();
        return wanted.contains('/') || wanted == "." || wanted == ".." || (!server && LocalFiles().nameFor(wanted) != wanted)
            ? QCoreApplication::translate("Muxora", "A file cannot have this name.") : QString();
    };
    request.accepted = [side = QPointer(&browser()), folder = browser().folder(), entered, make = std::move(make)](const QVariantMap& values) {
        const QByteArray name = entered(values).toUtf8();
        if (side)
            side->change([make, path = folder.child(name)](FileSystem& files, const std::stop_token&, FileError* error) { return make(files, path, error); }, name);
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::makeFolder()
{
    askForName(QCoreApplication::translate("Muxora", "New folder"), {}, [](FileSystem& files, const FilePath& path, FileError* error) {
        return files.makeDirectory(path, error);
    });
}

void FilesPage::makeFile()
{
    askForName(QCoreApplication::translate("Muxora", "New file"), {}, [](FileSystem& files, const FilePath& path, FileError* error) {
        const auto file = files.write(path, FileSystem::Open::New, 0, error);
        return file && file->finish(error);
    });
}

void FilesPage::makeLink()
{
    DialogRequest request;
    request.name = u"LinkDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "New link");
    const QList<FilePath> selected = browser().selectedPaths();
    request.fields = {{targetField, QCoreApplication::translate("Muxora", "Leads to"), DialogField::Kind::Text,
                       selected.isEmpty() ? QString() : browser().place()->text(selected.first())},
                      {nameField, QCoreApplication::translate("Muxora", "Name"), DialogField::Kind::Text, QString()}};
    request.minimumSize = QSize(420, 0);
    request.acceptable = [](const QVariantMap& values) {
        const QString name = values.value(nameField).toString();
        return !name.isEmpty() && !name.contains(u'/') && !values.value(targetField).toString().isEmpty();
    };
    request.accepted = [side = QPointer(&browser()), folder = browser().folder()](const QVariantMap& values) {
        if (!side)
            return;
        const QByteArray name = values.value(nameField).toString().toUtf8();
        const FilePath target = side->place()->path(values.value(targetField).toString());
        side->change([link = folder.child(name), target](FileSystem& files, const std::stop_token&, FileError* error) { return files.makeLink(link, target, error); }, name);
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::rename()
{
    emit renameWanted();
}

void FilesPage::askToRemove(bool trash)
{
    const QString what = joinedNames(browser().selected());
    DialogRequest request;
    request.name = u"DeleteFilesDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Delete files");
    request.text = trash ? QCoreApplication::translate("Muxora", "Move %1 to the recycle bin?").arg(what)
                         : QCoreApplication::translate("Muxora", "Delete %1? This cannot be undone.").arg(what);
    request.acceptText = QCoreApplication::translate("Muxora", "Delete");
    request.destructive = !trash;
    const QString forGood = u"DeleteForGood"_s;
    if (trash)
        request.fields = {{.id = forGood, .label = QCoreApplication::translate("Muxora", "Delete for good, not to the recycle bin"), .kind = DialogField::Kind::Check}};
    request.accepted = [side = QPointer(&browser()), paths = browser().selectedPaths(), forGood, asked = trash](const QVariantMap& values) {
        if (!side)
            return;
        const bool trash = asked && !values.value(forGood).toBool();
        side->change([paths, trash](FileSystem& files, const std::stop_token& stop, FileError* error) {
            return std::ranges::all_of(paths, [&](const FilePath& path) {
                return trash ? !stop.stop_requested() && files.trash(path, error) : removeTree(files, path, stop, error);
            });
        });
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::changeProperties()
{
    const QList<FileInfo> selected = browser().selected();
    const FileInfo& first = selected.first();
    DialogRequest request;
    request.name = u"FilePropertiesDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Properties of %1").arg(joinedNames(selected));
    QStringList lines{browser().address()};
    if (selected.size() == 1) {
        if (first.kind == FileInfo::Kind::File)
            lines << QCoreApplication::translate("Muxora", "Size: %1").arg(QCoreApplication::translate("Muxora", "%1 bytes").arg(QLocale().toString(first.size)));
        if (first.modified)
            lines << QCoreApplication::translate("Muxora", "Modified: %1").arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(*first.modified), QLocale::LongFormat));
        if (first.user)
            lines << QCoreApplication::translate("Muxora", "Owner: %1").arg(first.userName.isEmpty() ? QString::number(*first.user) : first.userName);
        if (first.group)
            lines << QCoreApplication::translate("Muxora", "Group: %1").arg(first.groupName.isEmpty() ? QString::number(*first.group) : first.groupName);
    }
    request.text = lines.join(u'\n');
    if (!first.permissions) {
        request.cancellable = false;
        services_.windows.openDialog(window(), std::move(request));
        return;
    }
    request.fields = {{permissionsField, QCoreApplication::translate("Muxora", "Permissions, as for chmod"), DialogField::Kind::Text,
                       QString::number(*first.permissions & 07777, 8)}};
    if (std::ranges::any_of(selected, [](const FileInfo& info) { return info.kind == FileInfo::Kind::Directory; })) {
        request.fields << DialogField{belowField, QCoreApplication::translate("Muxora", "Also for everything in the folders"), DialogField::Kind::Check, false}
                       << DialogField{entersField, QCoreApplication::translate("Muxora", "Whoever may read a folder may also enter it"), DialogField::Kind::Check, true};
    }
    const auto entered = [](const QVariantMap& values) {
        bool number = false;
        const uint bits = values.value(permissionsField).toString().toUInt(&number, 8);
        return number && bits <= 07777 ? std::optional(bits) : std::nullopt;
    };
    request.acceptable = [entered](const QVariantMap& values) { return entered(values).has_value(); };
    request.accepted = [side = QPointer(&browser()), paths = browser().selectedPaths(), entered](const QVariantMap& values) {
        const quint32 bits = *entered(values);
        const PermissionChange change{.set = bits, .clear = ~bits & 07777, .below = values.value(belowField).toBool(), .entersFolders = values.value(entersField).toBool()};
        if (!side)
            return;
        side->change([paths, change](FileSystem& files, const std::stop_token& stop, FileError* error) {
            return std::ranges::all_of(paths, [&](const FilePath& path) { return changePermissions(files, path, change, stop, error); });
        });
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::copyPath()
{
    QStringList paths;
    for (const FilePath& path : browser().selectedPaths())
        paths << browser().place()->text(path);
    QGuiApplication::clipboard()->setText(paths.isEmpty() ? browser().address() : paths.join(u'\n'));
}

void FilesPage::showHidden()
{
    const bool shows = !browser().showsHidden();
    for (const auto& side : sides_) {
        if (side)
            side->setShowsHidden(shows);
    }
    syncTree();
}

void FilesPage::toggleOther()
{
    if (right()) {
        stopSync();
        if (active_ == 1) {
            std::swap(sides_[0], sides_[1]); // The one the user works with stays.
            std::swap(views_[0], views_[1]);
            follows_ = window_system::PaneId(); // That was the other one.
        }
        setActive(0);
        const auto gone = std::exchange(sides_[1], nullptr);
        emit sidesChanged();
        emit viewsChanged();
        syncTree();
    } else {
        // What was looked at before is on the left, as in other programs.
        views_[1] = views_[0];
        addSide(1, left()->placeId(), left()->folder());
        emit sidesChanged();
        emit viewsChanged();
    }
    save();
}

void FilesPage::toggleFollowing()
{
    following_ = !following_;
    save();
    follow(follows_);
    tell(following_ ? QCoreApplication::translate("Muxora", "The files follow the directory of the terminal")
                    : QCoreApplication::translate("Muxora", "The files stay where they are when the terminal changes its directory"));
}

void FilesPage::openTerminal()
{
    services_.openTerminal(browser().place(), browser().folder());
}

void FilesPage::viewLargeIcons() { setView(active_, u"largeIcons"_s); }
void FilesPage::viewSmallIcons() { setView(active_, u"smallIcons"_s); }
void FilesPage::viewList() { setView(active_, u"list"_s); }
void FilesPage::viewDetails() { setView(active_, u"details"_s); }
void FilesPage::viewThumbnails() { setView(active_, u"thumbnails"_s); }

void FilesPage::nextView()
{
    const QString& current = views_[size_t(active_)];
    const auto found = std::ranges::find_if(viewModes, [&](QLatin1StringView mode) { return current == mode; });
    const size_t next = found == viewModes.end() ? 0 : size_t(found - viewModes.begin() + 1) % viewModes.size();
    setView(active_, QString::fromLatin1(viewModes[next]));
}

struct FilesPage::Action {
    const char* id;
    const char* title;
    Needs needs;
    Method run;
    QList<QKeySequence> keys = {};
    const char* alternate = nullptr; // See Command::alternate. That one is not in the menu itself.
    bool inContextMenu = true;
    const char* submenu = nullptr;
};

void FilesPage::addCommands(WindowManager& windows, const std::function<FilesPage*(const CommandContext&)>& at)
{
    const char* const selectMenu = QT_TRANSLATE_NOOP("Muxora", "Select");
    const char* const twoPanesMenu = QT_TRANSLATE_NOOP("Muxora", "Two panes");
    const Action actions[] = {
        {"open", QT_TRANSLATE_NOOP("Muxora", "Open the file or folder"), Needs::One, &FilesPage::open},
        {"edit", QT_TRANSLATE_NOOP("Muxora", "Edit the file"), Needs::Some, &FilesPage::edit, {u"F4"_s}},
        {"download", QT_TRANSLATE_NOOP("Muxora", "Download"), Needs::Elsewhere, &FilesPage::download},
        {"downloadTo", QT_TRANSLATE_NOOP("Muxora", "Download to…"), Needs::Elsewhere, &FilesPage::chooseDownload},
        {"upload", QT_TRANSLATE_NOOP("Muxora", "Copy files to here…"), Needs::Nothing, &FilesPage::upload},
        {"copyToOther", QT_TRANSLATE_NOOP("Muxora", "Copy to the other folder"), Needs::Some, &FilesPage::copyToOther},
        {"copy", QT_TRANSLATE_NOOP("Muxora", "Copy files"), Needs::Some, &FilesPage::copyFiles, {u"Ctrl+C"_s, u"Ctrl+Ins"_s}},
        {"cut", QT_TRANSLATE_NOOP("Muxora", "Cut files"), Needs::Some, &FilesPage::cutFiles, {u"Ctrl+X"_s}},
        {"paste", QT_TRANSLATE_NOOP("Muxora", "Paste files"), Needs::Nothing, &FilesPage::paste, {u"Ctrl+V"_s, u"Shift+Ins"_s}},
        {"copyPath", QT_TRANSLATE_NOOP("Muxora", "Copy the path"), Needs::Nothing, &FilesPage::copyPath, {u"Ctrl+Shift+C"_s}},
        {"rename", QT_TRANSLATE_NOOP("Muxora", "Rename the file"), Needs::One, &FilesPage::rename, {u"F2"_s}},
        {"delete", QT_TRANSLATE_NOOP("Muxora", "Delete files…"), Needs::Some, &FilesPage::remove, {u"Del"_s}, "deleteForGood"},
        {"deleteForGood", QT_TRANSLATE_NOOP("Muxora", "Delete files for good…"), Needs::Some, &FilesPage::removeForGood, {u"Shift+Del"_s}},
        {"properties", QT_TRANSLATE_NOOP("Muxora", "Properties and permissions…"), Needs::Some, &FilesPage::changeProperties, {u"Alt+Return"_s}},
        {"newFolder", QT_TRANSLATE_NOOP("Muxora", "New folder in this one…"), Needs::Nothing, &FilesPage::makeFolder, {u"Ctrl+Shift+N"_s}},
        {"newFile", QT_TRANSLATE_NOOP("Muxora", "New file…"), Needs::Nothing, &FilesPage::makeFile},
        {"newLink", QT_TRANSLATE_NOOP("Muxora", "New link…"), Needs::Nothing, &FilesPage::makeLink},
        {"selectAll", QT_TRANSLATE_NOOP("Muxora", "Select all files"), Needs::Nothing, &FilesPage::selectAll, {u"Ctrl+A"_s}},
        {"back", QT_TRANSLATE_NOOP("Muxora", "Go to the folder before"), Needs::Nothing, &FilesPage::goBack, {u"Alt+Left"_s}},
        {"forward", QT_TRANSLATE_NOOP("Muxora", "Go forward again"), Needs::Nothing, &FilesPage::goForward, {u"Alt+Right"_s}},
        {"up", QT_TRANSLATE_NOOP("Muxora", "Go to the folder above"), Needs::Nothing, &FilesPage::goUp, {u"Alt+Up"_s, u"Backspace"_s}},
        {"goTo", QT_TRANSLATE_NOOP("Muxora", "Go to a folder by its path"), Needs::Nothing, &FilesPage::goTo, {u"Ctrl+L"_s}},
        {"refresh", QT_TRANSLATE_NOOP("Muxora", "Read the folder again"), Needs::Nothing, &FilesPage::refresh, {u"F5"_s, u"Ctrl+R"_s}},
        {"showHidden", QT_TRANSLATE_NOOP("Muxora", "Show or hide hidden files"), Needs::Nothing, &FilesPage::showHidden, {u"Ctrl+H"_s}},
        {"toggleOther", QT_TRANSLATE_NOOP("Muxora", "Show one or two folders"), Needs::Nothing, &FilesPage::toggleOther},
        {"compare", QT_TRANSLATE_NOOP("Muxora", "Compare the two folders"), Needs::Both, &FilesPage::compare},
        {"openTerminal", QT_TRANSLATE_NOOP("Muxora", "Open a terminal in this folder"), Needs::Nothing, &FilesPage::openTerminal},
        {"follow", QT_TRANSLATE_NOOP("Muxora", "Follow the terminal or stay in the folder"), Needs::Nothing, &FilesPage::toggleFollowing},
        {"bookmark", QT_TRANSLATE_NOOP("Muxora", "Add or remove the bookmark of this folder"), Needs::Nothing, &FilesPage::addBookmark, {u"Ctrl+D"_s}},
        {"bookmarks", QT_TRANSLATE_NOOP("Muxora", "Go to a bookmark…"), Needs::Nothing, &FilesPage::goToBookmark},
        {"viewLargeIcons", QT_TRANSLATE_NOOP("Muxora", "Show as large icons"), Needs::Nothing, &FilesPage::viewLargeIcons, {}, nullptr, false},
        {"viewSmallIcons", QT_TRANSLATE_NOOP("Muxora", "Show as small icons"), Needs::Nothing, &FilesPage::viewSmallIcons, {}, nullptr, false},
        {"viewList", QT_TRANSLATE_NOOP("Muxora", "Show as list"), Needs::Nothing, &FilesPage::viewList, {}, nullptr, false},
        {"viewDetails", QT_TRANSLATE_NOOP("Muxora", "Show as details"), Needs::Nothing, &FilesPage::viewDetails, {}, nullptr, false},
        {"viewThumbnails", QT_TRANSLATE_NOOP("Muxora", "Show as thumbnails"), Needs::Nothing, &FilesPage::viewThumbnails, {}, nullptr, false},
        {"nextView", QT_TRANSLATE_NOOP("Muxora", "Switch to the next view"), Needs::Nothing, &FilesPage::nextView, {}, nullptr, false},
        {"selectMatching", QT_TRANSLATE_NOOP("Muxora", "Select matching…"), Needs::Nothing, &FilesPage::selectMatching,
         {QKeySequence(QKeyCombination(Qt::KeypadModifier, Qt::Key_Plus))}, nullptr, true, selectMenu},
        {"unselectMatching", QT_TRANSLATE_NOOP("Muxora", "Unselect matching…"), Needs::Nothing, &FilesPage::unselectMatching,
         {QKeySequence(QKeyCombination(Qt::KeypadModifier, Qt::Key_Minus))}, nullptr, true, selectMenu},
        {"invertSelection", QT_TRANSLATE_NOOP("Muxora", "Invert selection"), Needs::Nothing, &FilesPage::invertSelection,
         {QKeySequence(QKeyCombination(Qt::KeypadModifier, Qt::Key_Asterisk))}, nullptr, true, selectMenu},
        {"restoreSelection", QT_TRANSLATE_NOOP("Muxora", "Restore selection"), Needs::Restore, &FilesPage::restoreSelection,
         {u"Ctrl+Shift+S"_s}, nullptr, true, selectMenu},
        {"selectSameExtension", QT_TRANSLATE_NOOP("Muxora", "Select same extension"), Needs::FileRow, &FilesPage::selectSameExtension,
         {QKeySequence(QKeyCombination(Qt::AltModifier | Qt::KeypadModifier, Qt::Key_Plus))}, nullptr, true, selectMenu},
        {"unselectSameExtension", QT_TRANSLATE_NOOP("Muxora", "Unselect same extension"), Needs::FileRow, &FilesPage::unselectSameExtension,
         {QKeySequence(QKeyCombination(Qt::AltModifier | Qt::KeypadModifier, Qt::Key_Minus))}, nullptr, true, selectMenu},
        {"toggleCurrentAndAdvance", QT_TRANSLATE_NOOP("Muxora", "Toggle selection and move down"), Needs::Rows, &FilesPage::toggleCurrentAndAdvance,
         {QKeySequence(Qt::Key_Insert)}, nullptr, true, selectMenu},
        {"selectNone", QT_TRANSLATE_NOOP("Muxora", "Clear selection"), Needs::Some, &FilesPage::selectNone,
         {u"Ctrl+Shift+L"_s}, nullptr, true, selectMenu},
        {"swapSides", QT_TRANSLATE_NOOP("Muxora", "Swap the two folders"), Needs::Both, &FilesPage::swapSides,
         {}, nullptr, true, twoPanesMenu},
        {"openOtherFolder", QT_TRANSLATE_NOOP("Muxora", "Open the other folder here"), Needs::Both, &FilesPage::openOtherFolder,
         {u"Ctrl+."_s}, nullptr, true, twoPanesMenu},
        {"openInOther", QT_TRANSLATE_NOOP("Muxora", "Open folder in the other pane"), Needs::FolderInBoth, &FilesPage::openInOther,
         {}, nullptr, true, twoPanesMenu},
        {"syncBrowsing", QT_TRANSLATE_NOOP("Muxora", "Synchronized browsing"), Needs::Both, &FilesPage::toggleSyncBrowsing,
         {}, nullptr, true, twoPanesMenu},
        {"selectDifferent", QT_TRANSLATE_NOOP("Muxora", "Select different files"), Needs::Both, &FilesPage::selectDifferent,
         {u"Shift+F2"_s}, nullptr, true, twoPanesMenu},
        {"goHome", QT_TRANSLATE_NOOP("Muxora", "Go to the home folder"), Needs::Nothing, &FilesPage::goHome, {u"Alt+Home"_s}},
        {"goRoot", QT_TRANSLATE_NOOP("Muxora", "Go to the root folder"), Needs::Nothing, &FilesPage::goRoot, {u"Ctrl+\\"_s}},
        {"openInExplorer", QT_TRANSLATE_NOOP("Muxora", "Open in File Explorer"), Needs::LocalFolder, &FilesPage::openInExplorer, {u"Ctrl+Alt+E"_s}},
        {"toggleTree", QT_TRANSLATE_NOOP("Muxora", "Show or hide the folder tree"), Needs::Nothing, &FilesPage::toggleTree},
    };
    int order = 0;
    for (const Action& action : actions) {
        const bool listed = action.inContextMenu
            && std::ranges::none_of(actions, [&](const Action& other) { return qstrcmp(other.alternate, action.id) == 0; });
        const auto canRun = [needs = action.needs, run = action.run](const FilesPage& page) {
            if (run == &FilesPage::copyToOther && !page.right())
                return false;
            if (run == &FilesPage::toggleFollowing)
                return !page.follows_.isNull();
            const FileBrowser& active = page.browser();
            const int selected = active.selectedCount();
            switch (needs) {
            case Needs::Nothing: return true;
            case Needs::Some: return selected > 0;
            case Needs::One: return selected == 1;
            case Needs::Elsewhere: return selected > 0 && page.elsewhere();
            case Needs::Both: return page.right() != nullptr;
            case Needs::Rows: return active.rowCount() > 0;
            case Needs::Restore: return active.canRestoreSelection();
            case Needs::FileRow: return active.current() >= 0 && !active.isFolderAt(active.current());
            case Needs::FolderInBoth:
                return page.right() && selected == 1
                    && (active.selected().first().kind == FileInfo::Kind::Directory || active.selected().first().leadsToDirectory);
            case Needs::LocalFolder:
                return !active.place()->isServer() && !active.folder().bytes.isEmpty()
                    && !(LocalFiles::hasDrives && active.folder().bytes == "/");
            }
            return false;
        };
        QVector<CommandBinding> bindings;
        for (const QKeySequence& key : action.keys)
            bindings << CommandBinding{key, {}, u"filesFocus"_s};
        QStringList path;
        if (action.submenu)
            path << QCoreApplication::translate("Muxora", action.submenu);
        const QString id = u"files."_s + QLatin1StringView(action.id);
        const bool twoPanes = action.submenu == twoPanesMenu;
        windows.commands().add({.id = id, .title = QCoreApplication::translate("Muxora", action.title), .category = contentType,
                                .enabled = [at, canRun](const CommandContext& context) {
                                    const FilesPage* page = at(context);
                                    return page && canRun(*page);
                                },
                                .execute = [at, run = action.run](const CommandContext& context) {
                                    (at(context)->*run)();
                                    return true;
                                },
                                .contextMenus = listed ? QVector<ContextMenuPlacement>{{ContextMenuTarget::Pane, path, contentType, order++}} : QVector<ContextMenuPlacement>{},
                                .alternate = action.alternate ? u"files."_s + QLatin1StringView(action.alternate) : QString(),
                                .visible = [at, needs = action.needs, twoPanes](const CommandContext& context) {
                                    const FilesPage* page = at(context);
                                    if (!page)
                                        return false;
                                    if (needs == Needs::Elsewhere)
                                        return page->elsewhere();
                                    if (needs == Needs::LocalFolder)
                                        return !page->browser().place()->isServer();
                                    return !twoPanes || page->right() != nullptr;
                                }});
        if (!bindings.isEmpty())
            windows.commands().setBindings(id, bindings);
    }
}

} // namespace muxora
