#include "file_actions.hpp"

#include "files/file_masks.hpp"
#include "files/file_operations.hpp"
#include "files/local_files.hpp"
#include "files_page.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

const auto nameField = u"name"_s;
const auto destinationField = u"destination"_s;
const auto createFoldersField = u"createFolders"_s;
const auto targetField = u"target"_s;
const auto targetPlaceField = u"targetPlace"_s;
const auto maskField = u"mask"_s;
const auto limitField = u"limit"_s;
const auto whenExistsField = u"whenExists"_s;
const auto keepTimesField = u"keepTimes"_s;
const auto deleteSourceField = u"deleteSource"_s;

QSet<QByteArray> knownKeys(const FileBrowser& browser)
{
    const bool server = browser.place()->isServer();
    const LocalFiles local;
    QSet<QByteArray> keys;
    for (const QByteArray& name : browser.allNames())
        keys.insert(server ? name : local.nameKey(name));
    return keys;
}

} // namespace

QString joinedNames(int count, const QByteArray& firstName)
{
    return count == 1 ? QString::fromUtf8(firstName) : QCoreApplication::translate("Muxora", "%n items", nullptr, count);
}

void confirmDeleteFiles(WindowManager& windows, WindowId window, const QString& what, bool trash,
                        std::function<void(bool useTrash)> confirmed)
{
    DialogRequest request;
    request.name = u"DeleteFilesDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Delete files");
    request.text = trash ? QCoreApplication::translate("Muxora", "Delete %1?").arg(what)
                         : QCoreApplication::translate("Muxora", "Delete %1? This cannot be undone.").arg(what);
    request.acceptText = QCoreApplication::translate("Muxora", "Delete");
    request.destructive = !trash;
    const QString forGood = u"DeleteForGood"_s;
    if (trash) {
        request.fields = {{.id = forGood, .label = QCoreApplication::translate("Muxora", "Delete for good (otherwise move to the recycle bin)"), .kind = DialogField::Kind::Check}};
        request.destructiveWhen = [forGood](const QVariantMap& values) { return values.value(forGood).toBool(); };
    }
    request.accepted = [confirmed = std::move(confirmed), forGood, trash](const QVariantMap& values) {
        confirmed(trash && !values.value(forGood).toBool());
    };
    windows.openDialog(window, std::move(request));
}

QList<WayWhenExists> waysWhenExists()
{
    return {
        {WhenExists::Ask, u"ask"_s, QCoreApplication::translate("Muxora", "Ask")},
        {WhenExists::Replace, u"replace"_s, QCoreApplication::translate("Muxora", "Replace it")},
        {WhenExists::ReplaceOlder, u"replaceOlder"_s, QCoreApplication::translate("Muxora", "Replace it if the new one is newer")},
        {WhenExists::ReplaceOtherSize, u"replaceOtherSize"_s, QCoreApplication::translate("Muxora", "Replace it if the size differs")},
        {WhenExists::Continue, u"continue"_s, QCoreApplication::translate("Muxora", "Go on where it ends")},
        {WhenExists::KeepBoth, u"keepBoth"_s, QCoreApplication::translate("Muxora", "Keep both")},
        {WhenExists::Skip, u"skip"_s, QCoreApplication::translate("Muxora", "Skip")},
    };
}

QByteArray duplicateName(const QByteArray& name, bool isFolder, const std::function<bool(const QByteArray&)>& taken)
{
    qsizetype split = name.size();
    if (!isFolder) {
        const qsizetype dot = name.lastIndexOf('.');
        if (dot > 0 && dot + 1 < name.size()
            && !std::ranges::all_of(name.cbegin(), name.cbegin() + dot, [](char c) { return c == '.'; }))
            split = dot;
    }
    const QByteArray stem = name.first(split);
    const QByteArray ext = name.sliced(split);
    const QByteArray copyWord = QCoreApplication::translate("Muxora", "copy").toUtf8();
    const QByteArray first = stem + ' ' + copyWord + ext;
    if (!taken || !taken(first))
        return first;
    for (int number = 2;; ++number) {
        const QByteArray candidate = stem + ' ' + copyWord + ' ' + QByteArray::number(number) + ext;
        if (!taken(candidate))
            return candidate;
    }
}

void FilesPage::duplicate()
{
    const QList<FileInfo> selected = browser().selected();
    const QList<FilePath> paths = browser().selectedPaths();
    Q_ASSERT(!selected.isEmpty());

    const bool server = browser().place()->isServer();
    const LocalFiles local;
    const auto keyOf = [server, &local](const QByteArray& name) { return server ? name : local.nameKey(name); };
    QSet<QByteArray> used = knownKeys(browser());

    if (selected.size() > 1) {
        QList<FilePath> targets;
        targets.reserve(paths.size());
        for (const FileInfo& info : selected) {
            const bool isFolder = info.kind == FileInfo::Kind::Directory || info.leadsToDirectory;
            const QByteArray next = duplicateName(info.name, isFolder, [&](const QByteArray& c) { return used.contains(keyOf(c)); });
            used.insert(keyOf(next));
            targets << browser().folder().child(next);
        }
        services_.copy({.source = browser().place(), .target = browser().place(), .from = paths, .to = browser().folder(), .as = targets, .whenExists = WhenExists::KeepBoth});
        return;
    }

    const FileInfo& info = selected.first();
    const bool isFolder = info.kind == FileInfo::Kind::Directory || info.leadsToDirectory;
    const QByteArray suggested = duplicateName(info.name, isFolder, [&](const QByteArray& c) { return used.contains(keyOf(c)); });
    const QString suggestedText = QString::fromUtf8(suggested);

    DialogRequest request;
    request.name = u"DuplicateFileDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Duplicate");
    request.text = QString::fromUtf8(info.name);
    request.fields = {{nameField, QCoreApplication::translate("Muxora", "New name"), DialogField::Kind::Text, suggestedText}};
    request.acceptText = QCoreApplication::translate("Muxora", "Duplicate");
    request.minimumSize = QSize(400, 0);
    request.acceptable = [](const QVariantMap& values) { return !values.value(nameField).toString().isEmpty(); };
    request.problem = [server, originalKey = keyOf(info.name)](const QVariantMap& values) {
        const QByteArray wanted = values.value(nameField).toString().toUtf8();
        if (wanted.isEmpty())
            return QString();
        const LocalFiles disk;
        if (wanted.contains('/') || wanted == "." || wanted == ".." || (!server && disk.nameFor(wanted) != wanted))
            return QCoreApplication::translate("Muxora", "A file cannot have this name.");
        return (server ? wanted : disk.nameKey(wanted)) == originalKey
                   ? QCoreApplication::translate("Muxora", "Enter a different name.")
                   : QString();
    };
    request.accepted = [copy = services_.copy, place = browser().place(), folder = browser().folder(),
                        from = paths.first(), suggested, suggestedText](const QVariantMap& values) {
        const QString entered = values.value(nameField).toString();
        const QByteArray name = entered == suggestedText ? suggested : entered.toUtf8();
        copy({.source = place, .target = place, .from = {from}, .to = folder, .as = {folder.child(name)}, .whenExists = WhenExists::Ask});
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::moveTo()
{
    const QList<FileInfo> selected = browser().selected();
    const QList<FilePath> paths = browser().selectedPaths();
    Q_ASSERT(!selected.isEmpty());

    DialogRequest request;
    request.name = u"MoveToDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Move to");
    request.text = QCoreApplication::translate("Muxora", "Move %1 to:").arg(joinedNames(selected));
    request.fields = {
        {destinationField, QCoreApplication::translate("Muxora", "Destination folder"), DialogField::Kind::Text, browser().address()},
        {createFoldersField, QCoreApplication::translate("Muxora", "Create missing folders"), DialogField::Kind::Check, false},
    };
    request.acceptText = QCoreApplication::translate("Muxora", "Move");
    request.minimumSize = QSize(440, 0);
    request.acceptable = [](const QVariantMap& values) { return !values.value(destinationField).toString().trimmed().isEmpty(); };
    request.accepted = [side = QPointer(&browser()), copy = services_.copy, place = browser().place(),
                        folder = browser().folder(), paths](const QVariantMap& values) {
        if (!side)
            return;
        const QString raw = values.value(destinationField).toString().trimmed();
        const bool createMissing = values.value(createFoldersField).toBool();
        side->change(place, [copy, place, folder, paths, raw, createMissing](FileSystem& files, const std::stop_token& stop, FileError* error) {
            auto dest = resolvePath(*place, files, raw, folder, !createMissing, error);
            if (!dest) {
                if (error->kind == FileError::Kind::NotFound)
                    error->text = QCoreApplication::translate("Muxora", "The destination folder does not exist: %1").arg(raw);
                return false;
            }
            if (createMissing) {
                if (!makeDirectories(files, *dest, error))
                    return false;
                FileError ignored;
                if (const auto resolved = files.resolve(*dest, &ignored))
                    dest = *resolved;
            } else {
                const auto info = files.stat(*dest, true, error);
                if (!info)
                    return false;
                if (info->kind != FileInfo::Kind::Directory) {
                    *error = {FileError::Kind::Exists, QCoreApplication::translate("Muxora", "The destination is not a folder: %1").arg(place->text(*dest))};
                    return false;
                }
            }
            return FilesPage::moveEntries(files, place, paths, *dest, copy, stop, error);
        });
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::moveToOther()
{
    const auto& other = sides_[size_t(1 - active_)];
    Q_ASSERT(other);
    const QList<FileInfo> selected = browser().selected();
    const QList<FilePath> paths = browser().selectedPaths();
    Q_ASSERT(!selected.isEmpty());

    const bool samePlace = browser().placeId() == other->placeId();
    if (samePlace && browser().folder() == other->folder()) {
        tell(QCoreApplication::translate("Muxora", "Both folders are the same."));
        return;
    }

    DialogRequest request;
    request.name = u"MoveToOtherDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Move to the other folder");
    request.acceptText = QCoreApplication::translate("Muxora", "Move");
    if (samePlace) {
        request.text = QCoreApplication::translate("Muxora", "Move %1 to %2?").arg(joinedNames(selected), other->address());
    } else if (elsewhere()) {
        request.text = QCoreApplication::translate("Muxora", "Move %1 to %2?\n\nEach original file is deleted after it is copied. This cannot be undone.")
                           .arg(joinedNames(selected), other->address());
        request.destructive = true;
    } else {
        request.text = QCoreApplication::translate("Muxora", "Move %1 to %2?\n\nEach original file is moved to the recycle bin after it is copied, and empty folders are removed.")
                           .arg(joinedNames(selected), other->address());
    }
    request.accepted = [self = QPointer(this), side = active_, copy = services_.copy,
                        sourcePlace = browser().place(), targetPlace = other->place(),
                        targetFolder = other->folder(), paths, samePlace](const QVariantMap&) {
        if (!samePlace) {
            copy({.source = sourcePlace, .target = targetPlace, .from = paths, .to = targetFolder, .deleteSource = true});
            return;
        }
        if (self && self->sides_[size_t(side)])
            self->moveInPlace(*self->sides_[size_t(side)], sourcePlace, paths, targetFolder);
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::downloadAndDelete()
{
    const QList<FileInfo> selected = browser().selected();
    const QList<FilePath> paths = browser().selectedPaths();
    Q_ASSERT(!selected.isEmpty());

    const QString downloads = QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation));
    DialogRequest request;
    request.name = u"DownloadAndDeleteDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Download and delete");
    request.text = QCoreApplication::translate("Muxora", "Download %1 to %2 and delete the originals after each file is copied?\n\nThis cannot be undone.")
                       .arg(joinedNames(selected), downloads);
    request.acceptText = QCoreApplication::translate("Muxora", "Download and delete");
    request.destructive = true;
    request.accepted = [copy = services_.copy, place = services_.place, sourcePlace = browser().place(),
                        paths, downloads](const QVariantMap&) {
        copy({.source = sourcePlace, .target = place(LocalPlace::localId), .from = paths, .to = LocalFiles::path(downloads), .deleteSource = true});
    };
    services_.windows.openDialog(window(), std::move(request));
}

void FilesPage::editLink()
{
    const QList<FilePath> paths = browser().selectedPaths();
    Q_ASSERT(paths.size() == 1);
    const FilePath linkPath = paths.first();
    jobs_.add([self = QPointer(this), side = QPointer(&browser()), place = browser().place(), linkPath](const std::stop_token& stop) {
        FileError error;
        const auto files = place->open(stop, &error);
        const auto current = files ? files->linkTarget(linkPath, &error) : std::nullopt;
        if (stop.stop_requested())
            return;
        QMetaObject::invokeMethod(qApp, [self, side, place, linkPath, current, errorText = error.text] {
            if (!self || !side)
                return;
            if (!current) {
                self->tell(errorText);
                return;
            }
            DialogRequest request;
            request.name = u"EditLinkDialog"_s;
            request.title = QCoreApplication::translate("Muxora", "Change link target");
            request.text = QString::fromUtf8(linkPath.name());
            request.fields = {{targetField, QCoreApplication::translate("Muxora", "Leads to"), DialogField::Kind::Text, place->text(*current)}};
            request.minimumSize = QSize(420, 0);
            request.acceptable = [](const QVariantMap& values) { return !values.value(targetField).toString().isEmpty(); };
            request.accepted = [side, place, linkPath](const QVariantMap& values) {
                if (!side)
                    return;
                const FilePath target = place->path(values.value(targetField).toString());
                side->change(place, [linkPath, target](FileSystem& files, const std::stop_token&, FileError* error) {
                    return replaceLink(files, linkPath, target, error);
                },
                             linkPath.name());
            };
            self->services_.windows.openDialog(self->window(), std::move(request));
        });
    });
}

void FilesPage::transferWith()
{
    const QList<FileInfo> selected = browser().selected();
    const QList<FilePath> paths = browser().selectedPaths();
    Q_ASSERT(!selected.isEmpty());

    const FileBrowser* other = sides_[size_t(1 - active_)].get();
    const bool remote = elsewhere();
    const SettingsRegistry& settings = services_.windows.settings();
    const QString defaultPlace = other ? other->placeId() : remote ? LocalPlace::localId
                                                                   : browser().placeId();
    const QString defaultFolder = other    ? other->address()
                                  : remote ? QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation))
                                           : browser().address();

    QVector<QPair<QString, QVariant>> placeChoices;
    for (const QVariant& item : services_.places()) {
        const QVariantMap map = item.toMap();
        placeChoices.append({map.value(u"text"_s).toString(), map.value(u"value"_s)});
    }

    const QString savedExists = settings.value(u"files.whenExists"_s).toString();
    WhenExists defaultExists = WhenExists::Ask;
    QVector<QPair<QString, QVariant>> existsList;
    for (const WayWhenExists& way : waysWhenExists()) {
        existsList.append({way.title, int(way.what)});
        if (savedExists == way.id)
            defaultExists = way.what;
    }

    DialogRequest request;
    request.name = u"TransferWithDialog"_s;
    request.title = QCoreApplication::translate("Muxora", "Transfer with options");
    request.text = joinedNames(selected);
    request.acceptText = QCoreApplication::translate("Muxora", "Transfer");
    request.minimumSize = QSize(480, 0);
    request.fields = {
        {.id = targetPlaceField, .label = QCoreApplication::translate("Muxora", "Destination computer"), .kind = DialogField::Kind::Choice, .value = defaultPlace, .choices = placeChoices},
        {.id = destinationField, .label = QCoreApplication::translate("Muxora", "Destination folder"), .kind = DialogField::Kind::Text, .value = defaultFolder},
        {.id = maskField, .label = QCoreApplication::translate("Muxora", "File mask"), .kind = DialogField::Kind::Text, .value = FileMasks::asExclude(settings.value(u"files.exclude"_s).toString())},
        {.id = limitField, .label = QCoreApplication::translate("Muxora", "Speed limit"), .kind = DialogField::Kind::Integer, .value = 0, .minimum = 0, .maximum = 10'000'000, .suffix = u" KB/s"_s, .emptyText = QCoreApplication::translate("Muxora", "No limit")},
        {.id = whenExistsField, .label = QCoreApplication::translate("Muxora", "When a file is there already"), .kind = DialogField::Kind::Choice, .value = int(defaultExists), .choices = existsList},
        {.id = keepTimesField, .label = QCoreApplication::translate("Muxora", "Copies keep the time of the last change"), .kind = DialogField::Kind::Check, .value = settings.value(u"files.keepTimes"_s).toBool()},
        {.id = deleteSourceField, .label = QCoreApplication::translate("Muxora", "Delete the originals after copying"), .kind = DialogField::Kind::Check, .value = false},
    };
    request.problem = [place = services_.place](const QVariantMap& values) {
        const auto target = place(values.value(targetPlaceField).toString());
        if (!target || !target->path(values.value(destinationField).toString().trimmed()).bytes.startsWith('/'))
            return QCoreApplication::translate("Muxora", "Enter the full path of a folder.");
        const QString mask = values.value(maskField).toString().trimmed();
        if (!mask.isEmpty()) {
            QString error;
            if (!FileMasks::parse(mask, &error))
                return error;
        }
        return QString();
    };
    request.note = [remote](const QVariantMap& values) {
        if (!values.value(deleteSourceField).toBool())
            return QString();
        return remote
                   ? QCoreApplication::translate("Muxora", "Each original file is deleted permanently after it is copied.")
                   : QCoreApplication::translate("Muxora", "Each original file is moved to the recycle bin after it is copied; empty folders are removed.");
    };
    request.accepted = [transfer = services_.transfer, place = services_.place, sourcePlace = browser().place(), paths](const QVariantMap& values) {
        if (const auto target = place(values.value(targetPlaceField).toString())) {
            transfer({.source = sourcePlace,
                      .target = target,
                      .from = paths,
                      .to = target->path(values.value(destinationField).toString().trimmed()),
                      .whenExists = WhenExists(values.value(whenExistsField).toInt()),
                      .keepTimes = values.value(keepTimesField).toBool(),
                      .deleteSource = values.value(deleteSourceField).toBool(),
                      .mask = values.value(maskField).toString().trimmed(),
                      .bytesPerSecond = qint64(values.value(limitField).toInt()) * 1024});
        }
    };
    services_.windows.openDialog(window(), std::move(request));
}

QString editorsProblem(const QJsonValue& value)
{
    for (const QJsonValue& item : value.toArray()) {
        if (!item.isObject())
            return QCoreApplication::translate("Muxora", "Each entry must be an object with \"mask\" and \"command\".");
        const QJsonObject entry = item.toObject();
        const QString mask = entry.value(u"mask"_s).toString().trimmed();
        const QString command = entry.value(u"command"_s).toString().trimmed();
        if (mask.isEmpty() || command.isEmpty())
            return QCoreApplication::translate("Muxora", "Each entry needs a non-empty \"mask\" and \"command\".");
        QString maskError;
        if (!FileMasks::parse(mask, &maskError))
            return maskError;
        if (QProcess::splitCommand(command).isEmpty())
            return QCoreApplication::translate("Muxora", "The command cannot be empty.");
    }
    return {};
}

QString editorCommandFor(const QString& fileName, const QJsonArray& editors, const QString& fallback)
{
    for (const QJsonValue& item : editors) {
        const QJsonObject entry = item.toObject();
        const QString mask = entry.value(u"mask"_s).toString().trimmed();
        const QString command = entry.value(u"command"_s).toString().trimmed();
        if (mask.isEmpty() || command.isEmpty())
            continue;
        QString ignored;
        if (const auto parsed = FileMasks::parse(mask, &ignored);
            parsed && parsed->namesAny(false) && parsed->matches({.name = fileName, .isFolder = false}))
            return command;
    }
    return fallback;
}

EditorLaunch editorLaunchFor(const QString& command, const QString& defaultProgram, const QString& file, int line)
{
    QStringList arguments = QProcess::splitCommand(command);
    if (arguments.isEmpty()) {
        if (defaultProgram.isEmpty())
            return {};
        arguments = {defaultProgram};
    }
    const QString program = arguments.takeFirst();
    const QString nativeFile = QDir::toNativeSeparators(file);
    const QString lineText = QString::number(line > 0 ? line : 1);

    bool hasFilePlaceholder = false;
    bool hasLinePlaceholder = false;
    for (QString& arg : arguments) {
        if (arg.contains(u"{file}"_s)) {
            arg.replace(u"{file}"_s, nativeFile);
            hasFilePlaceholder = true;
        }
        if (arg.contains(u"{line}"_s)) {
            arg.replace(u"{line}"_s, lineText);
            hasLinePlaceholder = true;
        }
    }
    if (hasFilePlaceholder || hasLinePlaceholder) {
        if (!hasFilePlaceholder)
            arguments << nativeFile;
        return {program, arguments};
    }
    if (line <= 0) {
        arguments << nativeFile;
        return {program, arguments};
    }

    QString name = QFileInfo(program).fileName().toLower();
    for (const QLatin1StringView ext : {".exe"_L1, ".cmd"_L1, ".bat"_L1}) {
        if (name.endsWith(ext)) {
            name.chop(ext.size());
            break;
        }
    }
    if (name == "code"_L1 || name == "code-insiders"_L1 || name == "codium"_L1 || name == "cursor"_L1
        || name == "windsurf"_L1 || name == "agy"_L1 || name == "antigravity"_L1) {
        arguments << u"--goto"_s << u"%1:%2"_s.arg(nativeFile, lineText);
    } else if (name == "notepad++"_L1) {
        arguments << u"-n%1"_s.arg(lineText) << nativeFile;
    } else if (name == "subl"_L1 || name == "sublime_text"_L1 || name == "zed"_L1 || name == "hx"_L1 || name == "helix"_L1) {
        arguments << u"%1:%2"_s.arg(nativeFile, lineText);
    } else if (name == "vim"_L1 || name == "nvim"_L1 || name == "gvim"_L1 || name == "vi"_L1
               || name == "nano"_L1 || name == "emacs"_L1 || name == "emacsclient"_L1 || name == "emacsclientw"_L1) {
        arguments << u"+%1"_s.arg(lineText) << nativeFile;
    } else if (name == "kate"_L1 || name == "kwrite"_L1) {
        arguments << u"-l"_s << lineText << nativeFile;
    } else if (name == "idea"_L1 || name == "idea64"_L1 || name == "clion"_L1 || name == "clion64"_L1
               || name == "pycharm"_L1 || name == "pycharm64"_L1 || name == "webstorm"_L1 || name == "webstorm64"_L1
               || name == "goland"_L1 || name == "goland64"_L1 || name == "rider"_L1 || name == "rider64"_L1
               || name == "phpstorm"_L1 || name == "phpstorm64"_L1 || name == "rubymine"_L1 || name == "rubymine64"_L1) {
        arguments << u"--line"_s << lineText << nativeFile;
    } else {
        arguments << nativeFile;
    }
    return {program, arguments};
}

} // namespace muxora
