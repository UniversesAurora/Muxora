#include "directory_compare.hpp"

#include "file_masks.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <algorithm>
#include <map>
#include <set>

namespace muxora {
namespace {

using Action = CompareStep::Action;
using Direction = CompareOptions::Direction;
using By = CompareOptions::By;
using Kind = FileInfo::Kind;

struct Pair {
    std::optional<FileInfo> left;
    std::optional<FileInfo> right;

    [[nodiscard]] std::optional<Action> difference(const CompareOptions& options) const
    {
        const bool toRight = options.direction != Direction::ToLeft;
        const bool toLeft = options.direction != Direction::ToRight;
        if (!left) {
            if (toLeft)
                return Action::CopyLeft;
            if (options.removeExtra)
                return Action::RemoveRight;
        } else if (!right) {
            if (toRight)
                return Action::CopyRight;
            if (options.removeExtra)
                return Action::RemoveLeft;
        } else if (left->kind != right->kind) {
            return Action::Conflict;
        } else {
            if (options.by != By::Size && left->modified && right->modified) {
                if (*left->modified >= *right->modified + sameTime)
                    return toRight ? std::optional(Action::CopyRight) : std::nullopt;
                if (*right->modified >= *left->modified + sameTime)
                    return toLeft ? std::optional(Action::CopyLeft) : std::nullopt;
            }
            if (options.by != By::Time && left->size != right->size) {
                if (options.direction == Direction::Both)
                    return Action::Conflict;
                return toRight ? Action::CopyRight : Action::CopyLeft;
            }
        }
        return {};
    }
};

struct Removable {
    FilePath path;
    QByteArray sub; // Relative to the folder passed to collectRemovals.
    FileInfo info;
};

std::optional<std::optional<FileMasks>> parseExclude(const QString& exclude, FileError* error)
{
    const QString pattern = FileMasks::asExclude(exclude);
    if (pattern.isEmpty())
        return std::optional<FileMasks>{};
    QString maskError;
    const auto masks = FileMasks::parse(pattern, &maskError);
    if (!masks) {
        *error = {FileError::Kind::Other, maskError};
        return std::nullopt;
    }
    return masks;
}

bool isExcluded(const FileMasks& masks, const FileInfo& entry, const QString& folder, const QDateTime& now)
{
    return !masks.matches({.name = QString::fromUtf8(entry.name), .folder = folder,
                           .isFolder = entry.kind == Kind::Directory,
                           .size = entry.kind == Kind::File ? entry.size : 0,
                           .modified = entry.modified}, now);
}

// Removes a folder without touching anything matched by `masks`: tells whether
// the whole folder can go, otherwise `out` holds the allowed items below it.
std::optional<bool> collectRemovals(FileSystem& files, const FilePath& path, const QByteArray& relative, const QByteArray& sub,
                                    const FileMasks& masks, const QDateTime& now, const std::stop_token& stop,
                                    const std::function<void(const FilePath&)>& progress, QList<Removable>& out, FileError* error)
{
    QList<FileInfo> entries;
    if (progress)
        progress(path);
    if (!files.list(path, [&](QList<FileInfo> batch) {
            entries.append(std::move(batch));
            return !stop.stop_requested();
        }, error) || stop.stop_requested())
        return {};
    const QString folder = QString::fromUtf8(relative);
    const qsizetype before = out.size();
    bool all = true;
    for (const FileInfo& entry : entries) {
        if (isExcluded(masks, entry, folder, now)) {
            all = false;
            continue;
        }
        const FilePath childPath = path.child(entry.name);
        const QByteArray childRelative = relative.isEmpty() ? entry.name : relative + '/' + entry.name;
        const QByteArray childSub = sub.isEmpty() ? entry.name : sub + '/' + entry.name;
        if (entry.kind == Kind::Directory) {
            const std::optional<bool> whole = collectRemovals(files, childPath, childRelative, childSub, masks, now, stop, progress, out, error);
            if (!whole)
                return {};
            if (*whole)
                out.append({childPath, childSub, entry});
            all &= *whole;
        } else {
            out.append({childPath, childSub, entry});
        }
    }
    if (all)
        out.resize(before);
    return all;
}

} // namespace

std::optional<QList<FilePath>> folderRemovals(
    FileSystem& files, const FilePath& folder, const QByteArray& relative, const QString& exclude,
    const std::stop_token& stop, FileError* error)
{
    Q_ASSERT(error);
    const auto parsed = parseExclude(exclude, error);
    if (!parsed)
        return {};
    if (!*parsed)
        return QList<FilePath>{folder};
    const QDateTime now = QDateTime::currentDateTime();
    const QByteArray cleanRel = relative.endsWith('/') ? relative.chopped(1) : relative;
    const qsizetype slash = cleanRel.lastIndexOf('/');
    const QString parentFolder = slash < 0 ? QString() : QString::fromUtf8(cleanRel.first(slash));
    if (isExcluded(**parsed, FileInfo{.name = folder.name(), .kind = Kind::Directory}, parentFolder, now))
        return QList<FilePath>{};
    QList<Removable> items;
    const auto whole = collectRemovals(files, folder, cleanRel, {}, **parsed, now, stop, {}, items, error);
    if (!whole)
        return {};
    if (*whole)
        return QList<FilePath>{folder};
    QList<FilePath> paths;
    paths.reserve(items.size());
    for (const Removable& item : items)
        paths << item.path;
    return paths;
}

std::optional<QList<CompareStep>> compareDirectories(
    FileSystem& left, FileSystem& right, FilePath from, FilePath to, const CompareOptions& options,
    const std::stop_token& stop, const std::function<void(const FilePath&)>& progress, FileError* error)
{
    struct Folder {
        FilePath left;
        FilePath right;
        QByteArray prefix;
    };
    const auto parsed = parseExclude(options.exclude, error);
    if (!parsed)
        return {};
    const std::optional<FileMasks>& masks = *parsed;
    const QDateTime now = masks ? QDateTime::currentDateTime() : QDateTime();
    const auto excluded = [&](const FileInfo& entry, const QString& folder) {
        return masks && isExcluded(*masks, entry, folder, now);
    };
    const QByteArray base = options.relative.endsWith('/') ? options.relative.chopped(1) : options.relative;
    const auto joinRelative = [&](const QByteArray& sub) {
        return base.isEmpty() ? sub : sub.isEmpty() ? base : base + '/' + sub;
    };
    const auto belowBase = [&](const QByteArray& sub) {
        return !masks ? QString() : QString::fromUtf8(joinRelative(sub));
    };
    QList<Folder> folders{{from, to, {}}};
    QList<CompareStep> steps;
    while (!folders.isEmpty()) {
        const Folder folder = folders.takeLast();
        const QByteArray sub = folder.prefix.endsWith('/') ? folder.prefix.chopped(1) : folder.prefix;
        const QString relativeFolder = belowBase(sub);
        std::map<QByteArray, Pair> pairs;
        std::set<QByteArray> skipped; // What is there cannot be compared, but is not missing either.
        const auto read = [&](FileSystem& files, FileSystem& other, const FilePath& path, auto side) {
            if (stop.stop_requested())
                return false;
            if (progress)
                progress(path);
            QList<FileInfo> entries;
            if (stop.stop_requested() || !files.list(path, [&](QList<FileInfo> batch) {
                    entries.append(std::move(batch));
                    return !stop.stop_requested();
                }, error))
                return false;
            // A server may hold the connection for the duration of list().
            for (FileInfo& entry : entries) {
                if (stop.stop_requested())
                    return false;
                const QByteArray key = left.nameKey(right.nameKey(other.nameFor(entry.name)));
                if (entry.kind == Kind::Link) {
                    auto target = files.stat(path.child(entry.name), true, error);
                    if (!target && error->kind != FileError::Kind::NotFound)
                        return false;
                    if (!target || target->kind != Kind::File) {
                        skipped.insert(key);
                        continue;
                    }
                    target->name = entry.name;
                    entry = std::move(*target);
                }
                if (entry.kind == Kind::Other || (entry.kind == Kind::File && entry.name.endsWith(".filepart"))) {
                    skipped.insert(key);
                    continue;
                }
                if (excluded(entry, relativeFolder)) {
                    skipped.insert(key); // The mask may go by the size, which can differ on the other side.
                    continue;
                }
                auto& slot = pairs[key].*side;
                if (slot) {
                    *error = {FileError::Kind::Exists, QCoreApplication::translate("Muxora", "Two names would become the same: %1 and %2.")
                        .arg(QString::fromUtf8(slot->name), QString::fromUtf8(entry.name))};
                    return false;
                }
                slot = std::move(entry);
            }
            return true;
        };
        if (!read(left, right, folder.left, &Pair::left) || !read(right, left, folder.right, &Pair::right))
            return {};

        for (const auto& [name, pair] : pairs) {
            if (stop.stop_requested())
                return {};
            if (skipped.contains(name))
                continue;
            const auto& a = pair.left;
            const auto& b = pair.right;
            const QByteArray path = folder.prefix + (a ? a->name : b->name);
            const FilePath onLeft = folder.left.child(a ? a->name : left.nameFor(b->name));
            const FilePath onRight = folder.right.child(b ? b->name : right.nameFor(a->name));
            if (a && b && a->kind == Kind::Directory && b->kind == Kind::Directory) {
                if (options.below)
                    folders.append(Folder{onLeft, onRight, path + '/'});
            } else if (const auto action = pair.difference(options)) {
                const CompareStep step{*action, path, onLeft, onRight, a, b};
                const bool removes = *action == Action::RemoveLeft || *action == Action::RemoveRight;
                if (!masks || !removes || (a ? a : b)->kind != Kind::Directory) {
                    steps.append(step);
                } else {
                    const bool removeOnLeft = *action == Action::RemoveLeft;
                    QList<Removable> items;
                    const auto whole = collectRemovals(removeOnLeft ? left : right, removeOnLeft ? onLeft : onRight,
                                                       joinRelative(path), {}, *masks, now, stop, progress, items, error);
                    if (!whole)
                        return {};
                    if (*whole) {
                        steps.append(step);
                    } else {
                        for (const Removable& item : items) {
                            CompareStep inner{*action, path + '/' + item.sub, onLeft.child(item.sub), onRight.child(item.sub), {}, {}};
                            (removeOnLeft ? inner.left : inner.right) = item.info;
                            steps.append(std::move(inner));
                        }
                    }
                }
            }
        }
    }
    std::ranges::sort(steps, {}, &CompareStep::path);
    if (stop.stop_requested())
        return {};
    return steps;
}

} // namespace muxora
