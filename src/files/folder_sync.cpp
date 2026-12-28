#include "folder_sync.hpp"

#include "file_masks.hpp"
#include "file_operations.hpp"
#include "local_files.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <algorithm>
#include <QPointer>

namespace muxora {
namespace {

using Action = CompareStep::Action;
using Direction = CompareOptions::Direction;

constexpr int settleAfter = 500; // As WinSCP: programs write in several steps.

// On the way up from `folder` of the source, the first that is on both sides.
std::optional<std::pair<FilePath, FilePath>> onBoth(FileSystem& source, FileSystem& target, FilePath folder, const FilePath& from, const FilePath& to, FileError* error)
{
    for (;; folder = folder.parent()) {
        QList<QByteArray> names;
        for (FilePath above = folder; above != from; above = above.parent())
            names.prepend(target.nameFor(above.name()));
        FilePath there = to;
        for (const QByteArray& name : names)
            there = there.child(name);
        const auto isFolder = [&](FileSystem& files, const FilePath& path) {
            const std::optional<FileInfo> info = files.stat(path, true, error);
            return info && info->kind == FileInfo::Kind::Directory;
        };
        if (isFolder(source, folder) && isFolder(target, there))
            return std::pair(folder, there);
        if (folder == from || error->kind == FileError::Kind::Lost)
            return {};
    }
}

} // namespace

FolderSync::FolderSync(Side left, Side right, TransferQueue& queue, Copy copy, QObject* parent)
    : QObject(parent), left_(std::move(left)), right_(std::move(right)), queue_(queue), copy_(std::move(copy))
{
    settle_.setSingleShot(true);
    settle_.setInterval(settleAfter);
    connect(&settle_, &QTimer::timeout, this, &FolderSync::keepUp);
    connect(&queue_, &TransferQueue::changed, this, [this] {
        if (copying_.isEmpty())
            return;
        copying_.removeIf([this](quint64 id) {
            const auto status = queue_.status(id);
            return !status || status->state == TransferQueue::State::Done || status->state == TransferQueue::State::Failed;
        });
        if (copying_.isEmpty())
            keepUp();
    });
}

void FolderSync::compare(const CompareOptions& options)
{
    comparing_.request_stop();
    comparing_ = {};
    jobs_.add([self = QPointer(this), left = left_, right = right_, options, stop = comparing_.get_token()](const std::stop_token& end) {
        std::stop_source either;
        const std::stop_callback one(stop, [&] { either.request_stop(); });
        const std::stop_callback other(end, [&] { either.request_stop(); });
        FileError error;
        const auto a = left.place->open(either.get_token(), &error);
        const auto b = a ? right.place->open(either.get_token(), &error) : nullptr;
        std::optional<QList<CompareStep>> steps;
        if (b) {
            steps = compareDirectories(*a, *b, left.folder, right.folder, options, either.get_token(), [&](const FilePath& folder) {
                QMetaObject::invokeMethod(qApp, [self, text = folder.text()] {
                    if (self)
                        emit self->reading(text);
                });
            }, &error);
        }
        QMetaObject::invokeMethod(qApp, [self, steps, stopped = either.stop_requested(), text = error.text] {
            if (!self)
                return;
            if (steps && !stopped)
                emit self->compared(*steps);
            else
                emit self->failed(stopped ? QString() : text);
        });
    });
}

void FolderSync::apply(const QList<CompareStep>& steps, const QString& exclude)
{
    struct Removal {
        FilePath path;
        QByteArray relative;
    };
    TransferQueue::Request toRight{.source = left_.place, .target = right_.place, .to = right_.folder, .whenExists = WhenExists::Replace};
    TransferQueue::Request toLeft{.source = right_.place, .target = left_.place, .to = left_.folder, .whenExists = WhenExists::Replace};
    QList<Removal> onLeft, onRight;
    const auto below = [](const FilePath& path, const Side& side) { return path.bytes.sliced(side.folder.child({}).bytes.size()); };
    for (const CompareStep& step : steps) {
        switch (step.action) {
        case Action::CopyRight:
            toRight.from << step.leftPath;
            toRight.as << step.rightPath;
            toRight.below << below(step.leftPath, left_);
            break;
        case Action::CopyLeft:
            toLeft.from << step.rightPath;
            toLeft.as << step.leftPath;
            toLeft.below << below(step.rightPath, right_);
            break;
        case Action::RemoveRight: onRight << Removal{step.rightPath, below(step.rightPath, right_)}; break;
        case Action::RemoveLeft: onLeft << Removal{step.leftPath, below(step.leftPath, left_)}; break;
        case Action::Conflict: break;
        }
    }
    for (const TransferQueue::Request& request : {toRight, toLeft}) {
        if (!request.from.isEmpty())
            copying_ << copy_(request);
    }
    for (const auto& [side, removals] : {std::pair(left_, onLeft), std::pair(right_, onRight)}) {
        if (removals.isEmpty())
            continue;
        jobs_.add([self = QPointer(this), place = side.place, removals, exclude](const std::stop_token& stop) {
            FileError error;
            const auto files = place->open(stop, &error);
            const auto removePath = [&](const FilePath& path) {
                return place->isServer() ? removeTree(*files, path, stop, &error) : !stop.stop_requested() && files->trash(path, &error);
            };
            const bool hasExclude = !FileMasks::asExclude(exclude).isEmpty();
            const bool done = files && std::ranges::all_of(removals, [&](const Removal& item) {
                if (!hasExclude)
                    return removePath(item.path);
                const auto info = files->stat(item.path, false, &error);
                if (!info)
                    return error.kind == FileError::Kind::NotFound;
                if (info->kind != FileInfo::Kind::Directory)
                    return removePath(item.path);
                const auto targets = folderRemovals(*files, item.path, item.relative, exclude, stop, &error);
                return targets && std::ranges::all_of(*targets, removePath);
            });
            QMetaObject::invokeMethod(qApp, [self, done, text = error.text] {
                if (!self)
                    return;
                if (!done)
                    emit self->failed(text);
                emit self->removed();
            });
        });
    }
}

bool FolderSync::keep(const CompareOptions& options)
{
    stopKeeping();
    options_ = options;
    const FilePath& folder = source(options).folder;
    tree_ = std::make_unique<WatchedTree>(LocalFiles::native(folder));
    if (!tree_->watching()) {
        tree_.reset();
        return false;
    }
    connect(tree_.get(), &WatchedTree::changed, this, [this, folder](const QStringList& directories) {
        all_ |= directories.isEmpty();
        for (const QString& directory : directories) {
            FilePath path = folder;
            for (const QString& name : directory.split(u'/', Qt::SkipEmptyParts))
                path = path.child(name.toUtf8());
            changed_ << path;
        }
        settle_.start();
    });
    connect(tree_.get(), &WatchedTree::lost, this, [this] {
        stopKeeping();
        emit keepingStopped();
    }, Qt::QueuedConnection);
    all_ = true;
    keepUp();
    return true;
}

void FolderSync::stopKeeping()
{
    tree_.reset();
    looking_.reset();
    settle_.stop();
    changed_.clear();
    all_ = false;
}

// One round after the other: a file that is still on its way would seem to
// differ, and be sent again beside itself.
void FolderSync::keepUp()
{
    if (!tree_ || (changed_.isEmpty() && !all_) || looking_ || !copying_.isEmpty() || settle_.isActive())
        return;
    looking_ = std::make_shared<BackgroundJobs>();
    const bool toLeft = options_.direction == Direction::ToLeft;
    looking_->add([self = QPointer(this), run = std::weak_ptr(looking_), source = source(options_), target = toLeft ? left_ : right_, options = options_, toLeft,
                   all = std::exchange(all_, false), changed = std::exchange(changed_, {})](const std::stop_token& stop) {
        FileError error;
        const auto from = source.place->open(stop, &error);
        const auto to = from ? target.place->open(stop, &error) : nullptr;
        QList<CompareStep> steps;
        bool done = to != nullptr;
        QSet<FilePath> compared;
        std::optional<FileMasks> masks;
        if (const QString pattern = FileMasks::asExclude(options.exclude); !pattern.isEmpty()) {
            QString ignored;
            masks = FileMasks::parse(pattern, &ignored);
        }
        const auto segmentsOf = [&](const FilePath& folder) {
            QByteArrayList names;
            for (FilePath above = folder; above != source.folder && above.parent() != above; above = above.parent())
                names.prepend(above.name());
            return names;
        };
        const QDateTime now = masks ? QDateTime::currentDateTime() : QDateTime();
        const auto excludedFolder = [&](const QByteArrayList& names) {
            if (!masks)
                return false;
            QString rel;
            for (const QByteArray& name : names) {
                const QString text = QString::fromUtf8(name);
                if (!masks->matches({.name = text, .folder = rel, .isFolder = true}, now))
                    return true;
                rel = rel.isEmpty() ? text : rel + u'/' + text;
            }
            return false;
        };
        for (const FilePath& folder : all ? QSet{source.folder} : changed) {
            if (!done || stop.stop_requested())
                break;
            if (excludedFolder(segmentsOf(folder)))
                continue;
            const auto both = onBoth(*from, *to, folder, source.folder, target.folder, &error);
            done = both.has_value();
            if (!done || compared.contains(both->first))
                continue;
            const QByteArrayList relNames = segmentsOf(both->first);
            if (excludedFolder(relNames))
                continue;
            compared << both->first;
            CompareOptions here = options;
            here.below = all;
            here.relative = relNames.join('/');
            const auto found = toLeft ? compareDirectories(*to, *from, both->second, both->first, here, stop, {}, &error)
                                      : compareDirectories(*from, *to, both->first, both->second, here, stop, {}, &error);
            done = found.has_value();
            if (found)
                steps += *found;
        }
        if (stop.stop_requested())
            return;
        QMetaObject::invokeMethod(qApp, [self, run, steps, all, changed, done, text = error.text, exclude = options.exclude] {
            if (!self || run.expired())
                return;
            self->looking_.reset();
            self->apply(steps, exclude);
            if (!done) {
                self->all_ |= all; // With the next change.
                self->changed_ += changed;
                emit self->failed(text);
                return;
            }
            self->keepUp();
        });
    });
}

} // namespace muxora
