#include "file_operations.hpp"

#include "file_copy.hpp"
#include "file_search.hpp"

#include <QCoreApplication>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

// All at once: `work` may change the directory.
std::optional<QList<FileInfo>> contents(FileSystem& files, const FilePath& directory, const std::stop_token& stop, FileError* error)
{
    QList<FileInfo> all;
    const auto take = [&](const QList<FileInfo>& part) {
        all += part;
        return !stop.stop_requested();
    };
    if (!files.list(directory, take, error) || stop.stop_requested())
        return {};
    return all;
}

bool removeThis(FileSystem& files, const FilePath& path, bool directory, const std::stop_token& stop, FileError* error)
{
    if (directory) {
        const auto below = contents(files, path, stop, error);
        if (!below)
            return false;
        for (const FileInfo& info : *below) {
            if (stop.stop_requested() || !removeThis(files, path.child(info.name), info.kind == FileInfo::Kind::Directory, stop, error))
                return false;
        }
    }
    return files.remove(path, directory, error) || error->kind == FileError::Kind::NotFound;
}

// `error` is the first one.
void changeThis(FileSystem& files, const FilePath& path, const FileInfo& info, const PermissionChange& change,
                const std::stop_token& stop, std::optional<FileError>& error)
{
    if (info.kind == FileInfo::Kind::Link)
        return; // It has none of its own.
    const bool directory = info.kind == FileInfo::Kind::Directory;
    FileError problem;
    const auto goesOn = [&](bool done) {
        if (!done && !error)
            error = problem;
        return !stop.stop_requested() && (done || problem.kind != FileError::Kind::Lost);
    };
    // First, as another owner takes away the bits for running as the owner.
    if ((!change.user.isEmpty() || !change.group.isEmpty()) && !goesOn(files.setOwner(path, change.user, change.group, &problem)))
        return;
    quint32 wanted = (info.permissions.value_or(0) & ~change.clear) | change.set;
    if (directory && change.entersFolders)
        wanted |= (wanted & 0444) >> 2;
    if ((change.set || change.clear || change.entersFolders) && !goesOn(files.setPermissions(path, wanted, &problem)))
        return;
    if (!directory || !change.below)
        return;
    const auto below = contents(files, path, stop, &problem);
    if (!goesOn(below.has_value()) || !below)
        return;
    for (const FileInfo& child : *below) {
        changeThis(files, path.child(child.name), child, change, stop, error);
        if (stop.stop_requested() || (error && error->kind == FileError::Kind::Lost))
            return;
    }
}

} // namespace

bool forEach(const QList<FilePath>& paths, const std::stop_token& stop, FileError* error,
             const std::function<bool(const FilePath& path, FileError* error)>& work)
{
    Q_ASSERT(error);
    bool all = true;
    for (const FilePath& path : paths) {
        if (stop.stop_requested())
            return false;
        FileError problem;
        if (work(path, &problem))
            continue;
        if (std::exchange(all, false))
            *error = problem;
        if (problem.kind == FileError::Kind::Lost)
            break;
    }
    return all;
}

bool removeTree(FileSystem& files, const FilePath& path, const std::stop_token& stop, FileError* error)
{
    Q_ASSERT(error);
    const std::optional<FileInfo> info = files.stat(path, false, error);
    return info ? removeThis(files, path, info->kind == FileInfo::Kind::Directory, stop, error) : error->kind == FileError::Kind::NotFound;
}

std::optional<TreeSize> sizeOfTree(FileSystem& files, const FilePath& path, const std::stop_token& stop,
                                   const std::function<void(const TreeSize&)>& progress, FileError* error)
{
    TreeSize size;
    const auto add = [&](const FileInfo& info) {
        if (info.kind == FileInfo::Kind::File)
            size.bytes += info.size;
        ++(info.kind == FileInfo::Kind::Directory ? size.folders : size.files);
    };
    const auto info = files.stat(path, false, error);
    if (!info)
        return {};
    add(*info);
    if (info->kind != FileInfo::Kind::Directory)
        return size;
    const auto skipped = searchFiles(files, path, [&](const QByteArray&, const FileInfo& found) { add(found); return true; }, [&] { progress(size); }, stop, error);
    if (!skipped)
        return {};
    size.skipped = *skipped;
    return size;
}

QString formatOctalPermissions(quint32 bits)
{
    return QString::number(bits & 07777, 8).rightJustified((bits & 07000) ? 4 : 3, u'0');
}

std::optional<quint32> parseOctalPermissions(const QString& text)
{
    bool ok = false;
    const uint bits = text.trimmed().toUInt(&ok, 8);
    return ok && bits <= 07777 ? std::optional<quint32>(bits) : std::nullopt;
}

bool changePermissions(FileSystem& files, const FilePath& path, const PermissionChange& change, const std::stop_token& stop, FileError* error)
{
    const auto info = files.stat(path, false, error);
    if (!info)
        return false;
    std::optional<FileError> problem;
    changeThis(files, path, *info, change, stop, problem);
    if (problem)
        *error = *problem;
    return !problem && !stop.stop_requested();
}

namespace {

// What the text says, whether it is there or not.
std::optional<FilePath> typedPath(const FilePlace& place, FileSystem& files, const QString& text,
                                  const FilePath& current, FileError* error)
{
    const QString address = text.trimmed();
    const bool fromHome = address == u"~" || address.startsWith(u"~/") || address.startsWith(u"~\\");
    const FilePath path = address.isEmpty() ? FilePath{} : place.path(fromHome ? address.sliced(1) : address);
    if (!fromHome && path.bytes.startsWith('/'))
        return path;
    auto base = fromHome || current.bytes.isEmpty() ? files.home(error) : std::optional(current);
    if (!base || path.bytes.isEmpty())
        return base;
    return fromHome ? FilePath{base->bytes + path.bytes} : base->child(path.bytes);
}

} // namespace

std::optional<FilePath> resolvePath(const FilePlace& place, FileSystem& files, const QString& text,
                                    const FilePath& current, bool mustExist, FileError* error)
{
    Q_ASSERT(error);
    const auto path = typedPath(place, files, text, current, error);
    if (!path)
        return {};
    FileError resolveError;
    if (const auto resolved = files.resolve(*path, &resolveError)) {
        // Keep a typed link name unless the path needs canonicalizing.
        const bool canonicalize = path->bytes.contains("/.") || path->bytes.contains("//") || path->bytes.endsWith('/');
        return !mustExist || canonicalize ? resolved : path;
    }
    if (mustExist || resolveError.kind == FileError::Kind::Lost) {
        *error = std::move(resolveError);
        return {};
    }
    return path;
}

std::optional<FilePath> resolveEntry(const FilePlace& place, FileSystem& files, const QString& text,
                                     const FilePath& current, FileError* error)
{
    // Elsewhere no text means the current folder. Here it would be deleted.
    if (text.trimmed().isEmpty()) {
        *error = {FileError::Kind::NotFound, QCoreApplication::translate("Muxora", "No file or folder was given.")};
        return {};
    }
    auto path = typedPath(place, files, text, current, error);
    if (!path)
        return {};
    while (path->bytes.size() > 1 && path->bytes.endsWith('/'))
        path->bytes.chop(1);
    const QByteArray name = path->name();
    if (name.isEmpty() || name == "." || name == "..")
        return files.resolve(*path, error);
    const auto folder = files.resolve(path->parent(), error);
    return folder ? std::optional(folder->child(name)) : std::nullopt;
}

bool makeDirectories(FileSystem& files, const FilePath& path, FileError* error)
{
    Q_ASSERT(error);
    if (path.bytes.isEmpty()) {
        *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "The destination path is empty.")};
        return false;
    }
    QByteArrayList missing;
    FilePath current = path;
    for (;;) {
        const std::optional<FileInfo> info = files.stat(current, true, error);
        if (info) {
            if (info->kind == FileInfo::Kind::Directory)
                break;
            *error = {FileError::Kind::Exists, QCoreApplication::translate("Muxora", "A file with this name already exists.")};
            return false;
        }
        if (error->kind != FileError::Kind::NotFound)
            return false;
        if (current.parent() == current)
            return false;
        missing.append(current.name());
        current = current.parent();
    }
    for (qsizetype i = missing.size() - 1; i >= 0; --i) {
        current = current.child(missing[i]);
        if (!files.makeDirectory(current, error)) {
            if (error->kind == FileError::Kind::Exists) {
                const std::optional<FileInfo> there = files.stat(current, true, error);
                if (there && there->kind == FileInfo::Kind::Directory)
                    continue;
            }
            return false;
        }
    }
    return true;
}

bool replaceLink(FileSystem& files, const FilePath& link, const FilePath& target, FileError* error)
{
    Q_ASSERT(error);
    const std::optional<FilePath> temp = freeName(files, link.parent().child(link.name() + ".linktmp"), error);
    if (!temp || !files.makeLink(*temp, target, error))
        return false;
    if (replaceExisting(files, *temp, link, error))
        return true;
    FileError ignored;
    files.remove(*temp, false, &ignored);
    return false;
}

} // namespace muxora
