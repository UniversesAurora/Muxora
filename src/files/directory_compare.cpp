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

    [[nodiscard]] std::optional<Action> difference(CompareOptions options) const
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

} // namespace

std::optional<QList<CompareStep>> compareDirectories(
    FileSystem& left, FileSystem& right, FilePath from, FilePath to, CompareOptions options,
    const std::stop_token& stop, const std::function<void(const FilePath&)>& progress, FileError* error)
{
    struct Folder {
        FilePath left;
        FilePath right;
        QByteArray prefix;
    };
    std::optional<FileMasks> masks;
    if (const QString pattern = FileMasks::asExclude(options.exclude); !pattern.isEmpty()) {
        QString maskError;
        masks = FileMasks::parse(pattern, &maskError);
        if (!masks) {
            *error = {FileError::Kind::Other, maskError};
            return {};
        }
    }
    const QDateTime now = masks ? QDateTime::currentDateTime() : QDateTime();
    const QByteArray base = options.relative.endsWith('/') ? options.relative.chopped(1) : options.relative;
    QList<Folder> folders{{from, to, {}}};
    QList<CompareStep> steps;
    while (!folders.isEmpty()) {
        const Folder folder = folders.takeLast();
        const QByteArray sub = folder.prefix.endsWith('/') ? folder.prefix.chopped(1) : folder.prefix;
        const QString relativeFolder = masks
            ? QString::fromUtf8(base.isEmpty() ? sub : sub.isEmpty() ? base : base + '/' + sub)
            : QString();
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
                if (masks) {
                    const QString name = QString::fromUtf8(entry.name);
                    const bool isDir = entry.kind == Kind::Directory;
                    const quint64 itemSize = entry.kind == Kind::File ? entry.size : 0;
                    if (!masks->matches({.name = name, .folder = relativeFolder, .isFolder = isDir, .size = itemSize, .modified = entry.modified}, now))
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
                steps.append(CompareStep{*action, path, onLeft, onRight, a, b});
            }
        }
    }
    std::ranges::sort(steps, {}, &CompareStep::path);
    if (stop.stop_requested())
        return {};
    return steps;
}

} // namespace muxora
