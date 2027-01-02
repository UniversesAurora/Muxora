#include "transfer_queue.hpp"

#include "file_masks.hpp"
#include "local_files.hpp"

#include <QDateTime>
#include <QJsonObject>
#include <QUuid>
#include <cmath>
#include <map>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto refreshEvery = 200ms;
constexpr auto speedOver = 3s;
constexpr std::chrono::seconds keepOpenFor = 5s; // For what a folder that is being read may contain.
constexpr auto graceAtEnd = 2s; // To write down how far it got.
constexpr qsizetype maxSkippedLinks = 100;



} // namespace

struct TransferQueue::Item {
    struct Running {
        FilePath file;
        std::atomic<quint64> bytes = 0;
    };

    quint64 id = 0;
    std::shared_ptr<FilePlace> source;
    std::shared_ptr<FilePlace> target;
    FilePath from;
    int roots = 1;
    FilePath to;
    WhenExists whenExists = WhenExists::Ask;
    bool keepTimes = true;
    bool deleteSource = false;
    QString mask;
    std::optional<FileMasks> masks;
    QString maskProblem;
    qint64 bytesPerSecond = 0;
    SpeedLimit limit;

    std::deque<Task> tasks; // Those of a folder come before what follows it.
    std::deque<Task> asking;
    std::deque<Task> failed;
    std::list<std::shared_ptr<Running>> running;
    QList<FilePath> sourceFolders; // Entered folders on source, parent before child.
    std::stop_source stop;
    bool paused = false;
    bool broken = false; // It cannot go on by itself.
    bool cancelled = false;
    QString text;
    RetryWaits waits;
    std::optional<Clock::time_point> retryAt;

    quint64 bytes = 0; // Of files that are done.
    quint64 allBytes = 0;
    qint64 files = 0;
    qint64 allFiles = 0;
    qint64 skipped = 0;
    QStringList skippedLinks;
    qint64 skippedLinkCount = 0;
    std::atomic<qint64> moved = 0; // Now and before, for the speed.
    std::deque<std::pair<Clock::time_point, qint64>> samples;

    void setMask(const QString& written)
    {
        mask = written;
        if (!mask.isEmpty())
            masks = FileMasks::parse(mask, &maskProblem);
    }
    [[nodiscard]] bool leavesFolders() const
    {
        return deleteSource && tasks.empty() && asking.empty() && running.empty() && failed.empty() && !sourceFolders.empty();
    }
    [[nodiscard]] bool over() const
    {
        return tasks.empty() && asking.empty() && running.empty() && !leavesFolders();
    }
};

struct TransferQueue::Work {
    std::shared_ptr<Item> item;
    Task task;
    std::stop_token stop;
    std::shared_ptr<Item::Running> running;
    bool cancelled = false; // Only what is there of it is to be removed.
    std::vector<Task> found; // In a folder.
    bool cannotOpen = false; // One of the places.
    std::optional<FilePath> enteredFolder;
    QList<FilePath> foldersToClean;
    qint64 maskedSkipped = 0;
};

// One of the threads, with the connections it uses.
class TransferQueue::Worker {
public:
    explicit Worker(TransferQueue& queue)
        : queue_(queue)
    {
    }

    void run(const std::stop_token& stop)
    {
        std::unique_lock lock(queue_.mutex_);
        while (!stop.stop_requested()) {
            if (std::optional<Work> work = queue_.takeWork()) {
                lock.unlock();
                FileError error;
                const FileCopy::Result result = perform(*work, &error);
                if (error.kind == FileError::Kind::Lost)
                    open_.clear();
                lock.lock();
                queue_.settle(*work, result, error);
            } else {
                Clock::time_point until = Clock::now() + (open_.empty() ? std::chrono::seconds(1h) : keepOpenFor);
                for (const auto& item : queue_.items_)
                    until = std::min(until, item->retryAt.value_or(until));
                if (queue_.changed_.wait_until(lock, stop, until, [&, seen = queue_.changes_] { return queue_.changes_ != seen; }))
                    continue;
                lock.unlock();
                open_.clear(); // Which may take a moment.
                lock.lock();
            }
        }
    }

private:
    FileSystem* open(const std::shared_ptr<FilePlace>& place, Work& work, FileError* error)
    {
        std::shared_ptr<FileSystem>& files = open_[place];
        if (!files) {
            files = place->openForTransfer(work.stop, error);
            if (files) {
                const std::scoped_lock lock(queue_.mutex_);
                std::erase_if(queue_.open_, [](const auto& old) { return old.expired(); });
                queue_.open_.push_back(files);
                work.item->waits.opened();
            } else {
                open_.erase(place);
                work.cannotOpen = error->kind != FileError::Kind::Lost;
                return nullptr;
            }
        }
        return files.get();
    }

    FileCopy::Result perform(Work& work, FileError* error)
    {
        Item& item = *work.item;
        if (work.task.kind == Task::Kind::CleanFolders) {
            FileSystem* const source = open(item.source, work, error);
            if (!source)
                return work.stop.stop_requested() ? FileCopy::Result::Stopped : FileCopy::Result::Failed;
            return cleanFolders(work, *source, error);
        }
        FileCopy& copy = work.task.copy;
        FileSystem* const target = open(item.target, work, error);
        FileSystem* const source = target && !work.cancelled ? open(item.source, work, error) : nullptr;
        if (target && work.cancelled) {
            target->remove(copy.part->file, false, error);
            return FileCopy::Result::Done;
        }
        if (!source)
            return work.stop.stop_requested() ? FileCopy::Result::Stopped : FileCopy::Result::Failed;
        if (work.task.kind == Task::Kind::Root) {
            if (item.deleteSource) {
                const std::optional<FileInfo> chosen = source->stat(copy.from, false, error);
                if (!chosen)
                    return FileCopy::Result::Failed;
                // To go through it would delete the files of the other folder.
                if (chosen->leadsToDirectory) {
                    *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "This is a link to a folder, which can be copied but not moved.")};
                    return FileCopy::Result::Failed;
                }
            }
            const std::optional<FileInfo> info = source->stat(copy.from, true, error);
            if (!info)
                return FileCopy::Result::Failed;
            work.task.kind = info->kind == FileInfo::Kind::Directory ? Task::Kind::Directory : Task::Kind::File;
            work.task.size = info->size;
            if (!work.task.named)
                copy.to = copy.to.child(target->nameFor(copy.from.name()));
            if (work.task.kind == Task::Kind::File) {
                copy.sourceInfo = info;
                work.task.listed = true;
                const std::scoped_lock lock(queue_.mutex_);
                ++item.allFiles;
                item.allBytes += info->size;
            }
        }
        return work.task.kind == Task::Kind::Directory ? enter(work, *source, *target, error) : move(work, *source, *target, error);
    }

    // Removes source folders deepest-first; non-empty ones stay because remove(dir) only removes empty ones.
    static FileCopy::Result cleanFolders(Work& work, FileSystem& source, FileError* error)
    {
        while (!work.foldersToClean.isEmpty()) {
            if (work.stop.stop_requested())
                return FileCopy::Result::Stopped;
            FileError removeError;
            if (!source.remove(work.foldersToClean.last(), true, &removeError) && removeError.kind == FileError::Kind::Lost) {
                *error = std::move(removeError);
                return FileCopy::Result::Failed;
            }
            work.foldersToClean.removeLast();
        }
        return FileCopy::Result::Done;
    }

    // Makes a folder, and finds out what goes into it.
    static FileCopy::Result enter(Work& work, FileSystem& source, FileSystem& target, FileError* error)
    {
        const FileCopy& folder = work.task.copy;
        if (!work.item->maskProblem.isEmpty()) { // Otherwise what the user wants to leave out would go too.
            *error = {FileError::Kind::Other, work.item->maskProblem};
            return FileCopy::Result::Failed;
        }
        if (work.item->source->id() == work.item->target->id()
            && (folder.to == folder.from || folder.to.bytes.startsWith(folder.from.child({}).bytes))) {
            *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "A folder cannot be copied into itself.")};
            return FileCopy::Result::Failed;
        }
        const bool created = target.makeDirectory(folder.to, error);
        if (!created) {
            if (error->kind != FileError::Kind::Exists)
                return FileCopy::Result::Failed;
            const FileError exists = *error;
            const std::optional<FileInfo> there = target.stat(folder.to, true, error);
            if (!there)
                return FileCopy::Result::Failed;
            if (there->kind != FileInfo::Kind::Directory) {
                *error = exists;
                return FileCopy::Result::Failed;
            }
        }
        const QDateTime now = work.item->masks ? QDateTime::currentDateTime() : QDateTime();
        const QString relativeFolder = work.item->masks ? QString::fromUtf8(work.task.relative) : QString();
        const bool listed = source.list(folder.from, [&](const QList<FileInfo>& part) {
            for (const FileInfo& info : part) {
                const bool isDir = info.kind == FileInfo::Kind::Directory;
                if (work.item->masks) {
                    const QString name = QString::fromUtf8(info.name);
                    const quint64 itemSize = info.kind == FileInfo::Kind::File ? info.size : 0;
                    if (!work.item->masks->matches({.name = name, .folder = relativeFolder, .isFolder = isDir,
                                                    .size = itemSize, .modified = info.modified}, now)) {
                        ++work.maskedSkipped;
                        continue;
                    }
                }
                Task task;
                task.kind = isDir ? Task::Kind::Directory : Task::Kind::File;
                task.copy.from = folder.from.child(info.name);
                task.copy.to = folder.to.child(target.nameFor(info.name));
                task.size = info.kind == FileInfo::Kind::File ? info.size : 0;
                task.listed = info.kind == FileInfo::Kind::File && info.size > 0 && info.modified; // Not every server says it all.
                if (task.listed)
                    task.copy.sourceInfo = info;
                task.newDirectory = created;
                task.relative = isDir ? (work.task.relative.isEmpty() ? info.name : work.task.relative + '/' + info.name) : work.task.relative;
                task.link = info.kind == FileInfo::Kind::Link;
                work.found.push_back(std::move(task));
            }
            return !work.stop.stop_requested();
        }, error);
        if (listed && !work.stop.stop_requested()) {
            if (work.item->deleteSource)
                work.enteredFolder = folder.from;
            return FileCopy::Result::Done;
        }
        work.found.clear();
        work.maskedSkipped = 0;
        return listed ? FileCopy::Result::Stopped : FileCopy::Result::Failed;
    }

    FileCopy::Result move(Work& work, FileSystem& source, FileSystem& target, FileError* error)
    {
        Item& item = *work.item;
        FileCopy::Options options;
        options.listed = std::exchange(work.task.listed, false);
        options.newDirectory = std::exchange(work.task.newDirectory, false);
        options.keepTimes = item.keepTimes;
        options.moves = [&](qint64 bytes) {
            if (item.target->isServer())
                queue_.upload_.take(bytes, work.stop);
            if (item.source->isServer())
                queue_.download_.take(bytes, work.stop);
            item.limit.take(bytes, work.stop);
        };
        options.progress = [&, before = std::optional<quint64>()](quint64 done, quint64) mutable {
            if (before && done > *before)
                item.moved += qint64(done - *before);
            before = done;
            work.running->bytes = done;
            queue_.tell();
        };
        if (!work.task.copied) {
            const FileCopy::Result result = work.task.copy.run(source, target, options, work.stop, error);
            if (result != FileCopy::Result::Done || !item.deleteSource)
                return result;
            work.task.copied = true;
            work.task.restoredCopied = false;
            FileError statError;
            if (const std::optional<FileInfo> written = target.stat(work.task.copy.to, false, &statError);
                written && written->kind == FileInfo::Kind::File) {
                work.task.copiedTarget = Task::CopiedTarget{written->size, written->modified};
            } else {
                work.task.copiedTarget.reset();
            }
        }
        if (!item.deleteSource)
            return FileCopy::Result::Done;
        return removeOriginal(item, work.task, source, target, error) ? FileCopy::Result::Done : FileCopy::Result::Failed;
    }

    // Two sessions, or a share and its folder, can lead to the same file. Then
    // what is put beside the one is beside the other too. The original itself
    // is not touched for this: the connection may be gone at any time.
    static std::optional<bool> sameFile(FileSystem& source, const FilePath& from, FileSystem& target, const FilePath& to, FileError* error)
    {
        const std::optional<FilePath> written = target.resolve(to, error);
        if (!written)
            return {};
        const auto key = [&](const FilePath& path) { return source.nameKey(target.nameKey(path.name())); };
        if (key(from) != key(*written))
            return false;
        const QByteArray name = QUuid::createUuid().toByteArray(QUuid::WithoutBraces) + ".filepart";
        const FilePath mark = written->parent().child(name);
        const auto writer = target.write(mark, FileSystem::Open::New, 0, error);
        if (!writer || !writer->finish(error))
            return {};
        const bool seen = source.stat(from.parent().child(name), false, error).has_value();
        const bool known = seen || error->kind == FileError::Kind::NotFound;
        FileError none;
        target.remove(mark, false, &none);
        return known ? std::optional(seen) : std::nullopt;
    }

    // Only once the copy is there for certain, and nobody has changed the original meanwhile.
    static bool removeOriginal(const Item& item, Task& task, FileSystem& source, FileSystem& target, FileError* error)
    {
        if (!item.deleteSource)
            return true;
        const FileCopy& copy = task.copy;
        if (!copy.sourceInfo) {
            *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "The copied file could not be verified; the original was kept.")};
            return false;
        }
        const bool followLinks = !task.restoredCopied;
        const std::optional<FileInfo> written = target.stat(copy.to, followLinks, error);
        if (!written) {
            if (error->kind == FileError::Kind::NotFound) {
                if (task.restoredCopied) {
                    *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "The copied file is no longer there; the original was kept.")};
                } else {
                    task.copied = false;
                    task.copiedTarget.reset();
                }
            }
            return false;
        }
        if (written->kind != FileInfo::Kind::File) {
            if (!task.restoredCopied) {
                task.copied = false;
                task.copiedTarget.reset();
            }
            *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "The copied file is no longer a regular file; the original was kept.")};
            return false;
        }
        const bool targetMatches = task.restoredCopied
            ? (task.copiedTarget && written->size == task.copiedTarget->size
               && written->modified && task.copiedTarget->modified
               && *written->modified == *task.copiedTarget->modified)
            : (written->size == copy.sourceInfo->size
               && (!task.copiedTarget
                   || (written->size == task.copiedTarget->size
                       && (!task.copiedTarget->modified || written->modified == task.copiedTarget->modified))));
        if (!targetMatches) {
            if (!task.restoredCopied) {
                task.copied = false;
                task.copiedTarget.reset();
            }
            *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "The copied file does not match the original; the original was kept.")};
            return false;
        }
        const std::optional<FileInfo> now = source.stat(copy.from, followLinks, error);
        if (!now)
            return error->kind == FileError::Kind::NotFound;
        const bool sourceMatches = now->kind == FileInfo::Kind::File
            && now->size == copy.sourceInfo->size
            && (task.restoredCopied
                    ? (now->modified && copy.sourceInfo->modified && *now->modified == *copy.sourceInfo->modified)
                    : (now->modified == copy.sourceInfo->modified));
        if (!sourceMatches) {
            if (!task.restoredCopied) {
                task.copied = false;
                task.copiedTarget.reset();
            }
            *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "The original changed before it could be deleted and was kept.")};
            return false;
        }
        if (copy.targetInfo) {
            const std::optional<bool> same = sameFile(source, copy.from, target, copy.to, error);
            if (!same)
                return false;
            if (*same) {
                *error = {FileError::Kind::Other, QCoreApplication::translate("Muxora", "This is the same file.")};
                return false;
            }
        }
        if (!item.source->isServer() && !LocalFiles::native(copy.from).startsWith(u"\\\\"_s)) {
            if (source.trash(copy.from, error))
                return true;
            if (error->kind != FileError::Kind::Unsupported)
                return error->kind == FileError::Kind::NotFound;
        }
        return source.remove(copy.from, false, error) || error->kind == FileError::Kind::NotFound;
    }

    TransferQueue& queue_;
    std::map<std::shared_ptr<FilePlace>, std::shared_ptr<FileSystem>> open_;
};

TransferQueue::TransferQueue(QObject* parent)
    : QObject(parent)
{
    refresh_.setInterval(refreshEvery);
    refresh_.setSingleShot(true);
    connect(&refresh_, &QTimer::timeout, this, &TransferQueue::refresh);
}

TransferQueue::~TransferQueue()
{
    stop();
}

void TransferQueue::setThreads(int count)
{
    {
        const std::scoped_lock lock(mutex_);
        wanted_ = count;
        ++changes_;
    }
    changed_.notify_all();
    while (int(threads_.size()) < count)
        threads_.emplace_back([this](const std::stop_token& stop) { Worker(*this).run(stop); });
}

void TransferQueue::setLimits(qint64 uploadPerSecond, qint64 downloadPerSecond)
{
    upload_.set(uploadPerSecond);
    download_.set(downloadPerSecond);
}

void TransferQueue::setRetries(std::function<bool(const FilePlace&, int)> retries)
{
    const std::scoped_lock lock(mutex_);
    retries_ = std::move(retries);
}

std::optional<TransferQueue::Work> TransferQueue::takeWork()
{
    if (running_ >= wanted_)
        return {};
    const auto now = Clock::now();
    for (const auto& item : items_) {
        const bool clean = !item->cancelled && item->leavesFolders();
        if ((item->tasks.empty() && !clean) || (!item->cancelled && (paused_ || item->paused || item->broken)))
            continue;
        if (item->retryAt && *item->retryAt > now && !item->cancelled)
            continue;
        item->retryAt.reset();
        Task task;
        QList<FilePath> foldersToClean;
        if (clean) {
            task.kind = Task::Kind::CleanFolders;
            foldersToClean = std::exchange(item->sourceFolders, {});
        } else {
            task = std::move(item->tasks.front());
            item->tasks.pop_front();
        }
        Work work{item, std::move(task), item->stop.get_token(), std::make_shared<Item::Running>(), item->cancelled};
        work.foldersToClean = std::move(foldersToClean);
        work.running->file = work.task.copy.from;
        item->running.push_back(work.running);
        ++running_;
        tell();
        return work;
    }
    return {};
}

void TransferQueue::settle(Work& work, FileCopy::Result result, const FileError& error)
{
    Item& item = *work.item;
    item.running.remove(work.running);
    --running_;
    if (work.task.kind == Task::Kind::CleanFolders) {
        if (result == FileCopy::Result::Stopped || (result == FileCopy::Result::Failed && (error.kind == FileError::Kind::Lost || work.cannotOpen))) {
            item.sourceFolders = std::move(work.foldersToClean);
            if (result == FileCopy::Result::Failed && !item.retryAt && !item.broken) {
                item.text = error.text;
                if (const int seconds = item.waits.next(); !work.cannotOpen && retries_(*item.source, item.waits.tries()))
                    item.retryAt = Clock::now() + std::chrono::seconds(seconds);
                else
                    item.broken = true;
            }
        }
        if (item.cancelled)
            interrupt(item);
        settleEnd(item);
        return;
    }
    const bool file = work.task.kind == Task::Kind::File;
    switch (result) {
    case FileCopy::Result::Done:
        if (file && !item.cancelled) {
            ++item.files;
            item.bytes += work.task.size;
        }
        if (work.enteredFolder)
            item.sourceFolders.append(*work.enteredFolder);
        item.skipped += work.maskedSkipped;
        for (Task& found : work.found) {
            found.copy.whenExists = item.whenExists;
            item.allFiles += found.kind == Task::Kind::File;
            item.allBytes += found.size;
        }
        // Files before folders: so there are fewer folders to remember.
        std::ranges::stable_partition(work.found, [](const Task& task) { return task.kind == Task::Kind::File; });
        item.tasks.insert(item.tasks.begin(), std::move_iterator(work.found.begin()), std::move_iterator(work.found.end()));
        break;
    case FileCopy::Result::Skipped:
        ++item.skipped;
        item.bytes += work.task.size;
        if (work.task.link && work.task.copy.sourceInfo && work.task.copy.sourceInfo->kind == FileInfo::Kind::Directory) {
            ++item.skippedLinkCount;
            if (item.skippedLinks.size() < maxSkippedLinks) {
                const QByteArray base = (item.roots == 1 ? item.from : item.from.parent()).child({}).bytes;
                const FilePath& link = work.task.copy.from;
                item.skippedLinks.append(!base.isEmpty() && link.bytes.startsWith(base) && link.bytes.size() > base.size()
                                             ? QString::fromUtf8(link.bytes.sliced(base.size()))
                                             : item.source->text(link));
            }
        }
        break;
    case FileCopy::Result::Exists:
        // Another answer may have been given for all meanwhile.
        (item.whenExists == WhenExists::Ask ? item.asking : item.tasks).push_back(std::move(work.task));
        if (item.whenExists != WhenExists::Ask)
            item.tasks.back().copy.whenExists = item.whenExists;
        break;
    case FileCopy::Result::Stopped:
        item.tasks.push_front(std::move(work.task));
        break;
    case FileCopy::Result::Failed:
        if (error.kind != FileError::Kind::Lost && !work.cannotOpen) {
            if (item.text.isEmpty())
                item.text = error.text;
            work.task.error = error.text;
            item.failed.push_back(std::move(work.task));
            break;
        }
        item.tasks.push_front(std::move(work.task));
        // Several threads notice it when a connection is lost.
        if (item.retryAt || item.broken)
            break;
        item.text = error.text;
        if (const int seconds = item.waits.next(); !work.cannotOpen && retries_(item.source->isServer() ? *item.source : *item.target, item.waits.tries()))
            item.retryAt = Clock::now() + std::chrono::seconds(seconds);
        else
            item.broken = true;
        break;
    }
    if (item.cancelled)
        interrupt(item);
    settleEnd(item);
}

void TransferQueue::settleEnd(Item& item)
{
    if (item.over()) {
        if (item.cancelled)
            std::erase_if(items_, [&](const auto& other) { return other.get() == &item; });
        else
            emit finished(item.id);
    }
    ++changes_;
    changed_.notify_all();
    tell();
}

// Whatever is under way comes back into the list soon.
void TransferQueue::interrupt(Item& item)
{
    item.stop.request_stop();
    item.stop = std::stop_source();
    if (!item.cancelled)
        return;
    item.sourceFolders.clear();
    // Only what is to be cleaned up is left; not where that means a login.
    std::ranges::move(item.asking, std::back_inserter(item.tasks));
    std::ranges::move(item.failed, std::back_inserter(item.tasks));
    item.asking.clear();
    item.failed.clear();
    std::erase_if(item.tasks, [&](const Task& task) {
        return !task.copy.part || task.copy.part->file == task.copy.to || (item.target->isServer() && (item.broken || item.retryAt));
    });
}

std::shared_ptr<TransferQueue::Item> TransferQueue::find(quint64 id) const
{
    const auto found = std::ranges::find_if(items_, [&](const auto& item) { return item->id == id; });
    return found == items_.end() ? nullptr : *found;
}

quint64 TransferQueue::add(const Request& request)
{
    const std::scoped_lock lock(mutex_);
    const auto item = std::make_shared<Item>();
    item->id = ++lastId_;
    item->source = request.source;
    item->target = request.target;
    item->from = request.from.first();
    item->roots = int(request.from.size());
    item->to = request.to;
    item->whenExists = request.whenExists;
    item->keepTimes = request.keepTimes;
    item->deleteSource = request.deleteSource;
    item->setMask(request.mask);
    item->bytesPerSecond = request.bytesPerSecond;
    item->limit.set(request.bytesPerSecond);
    for (qsizetype i = 0; i < request.from.size(); ++i) {
        const bool named = !request.as.isEmpty();
        item->tasks.push_back({Task::Kind::Root, {request.from[i], named ? request.as[i] : request.to, request.whenExists}, named});
        item->tasks.back().relative = request.below.value(i);
    }
    items_.push_back(item);
    ++changes_;
    changed_.notify_all();
    tell();
    return item->id;
}

TransferQueue::State TransferQueue::state(const Item& item) const
{
    if (item.over())
        return item.failed.empty() ? State::Done : State::Failed;
    if (item.paused || paused_)
        return State::Paused;
    if (item.broken)
        return State::Failed;
    if (!item.running.empty())
        return State::Running;
    if (item.retryAt)
        return State::Retrying;
    return item.tasks.empty() && !item.leavesFolders() ? State::Asking : State::Waiting;
}

TransferQueue::Status TransferQueue::status(const Item& item) const
{
    Status status;
    status.id = item.id;
    status.state = state(item);
    status.from = item.from;
    status.roots = item.roots;
    status.to = item.to;
    status.toText = item.target->text(item.to);
    status.source = item.source->id();
    status.target = item.target->id();
    status.upload = item.target->isServer();
    status.deleteSource = item.deleteSource;
    status.bytes = item.bytes;
    for (const auto& running : item.running) {
        status.bytes += running->bytes;
        status.current = running->file;
    }
    status.allBytes = item.allBytes;
    const auto unknown = [](const Task& task) { return task.kind != Task::Kind::File; };
    status.counting = std::ranges::any_of(item.tasks, unknown);
    status.files = item.files;
    status.allFiles = item.allFiles;
    status.skipped = item.skipped;
    status.skippedLinks = item.skippedLinks;
    status.skippedLinkCount = item.skippedLinkCount;
    status.failed = qint64(item.failed.size());
    status.text = item.text;
    if (status.state == State::Running && item.samples.size() > 1) {
        const auto& [since, before] = item.samples.front();
        const auto& [now, moved] = item.samples.back();
        status.bytesPerSecond = qint64(double(moved - before) / std::chrono::duration<double>(now - since).count());
    }
    return status;
}

QList<TransferQueue::Status> TransferQueue::list() const
{
    const std::scoped_lock lock(mutex_);
    QList<Status> result;
    for (const auto& item : items_) {
        if (!item->cancelled)
            result.append(status(*item));
    }
    return result;
}

std::optional<TransferQueue::Status> TransferQueue::status(quint64 id) const
{
    const std::scoped_lock lock(mutex_);
    const auto item = find(id);
    return item ? std::optional(status(*item)) : std::nullopt;
}

QList<TransferQueue::Failure> TransferQueue::failures(quint64 id) const
{
    const std::scoped_lock lock(mutex_);
    QList<Failure> result;
    if (const auto item = find(id)) {
        for (const Task& task : item->failed)
            result.append({item->source->text(task.copy.from), task.error});
    }
    return result;
}

void TransferQueue::pause(quint64 id)
{
    const std::scoped_lock lock(mutex_);
    if (const auto item = find(id); item && !item->over()) {
        item->paused = true;
        interrupt(*item);
        tell();
    }
}

void TransferQueue::resume(quint64 id)
{
    const std::scoped_lock lock(mutex_);
    const auto item = find(id);
    if (!item)
        return;
    item->paused = false;
    item->broken = false;
    item->retryAt.reset();
    item->waits.reset();
    item->text.clear();
    std::ranges::move(item->failed, std::back_inserter(item->tasks));
    item->failed.clear();
    ++changes_;
    changed_.notify_all();
    tell();
}

void TransferQueue::cancel(quint64 id)
{
    const std::scoped_lock lock(mutex_);
    if (const auto item = find(id)) {
        item->cancelled = true;
        interrupt(*item);
        settleEnd(*item);
    }
}

void TransferQueue::moveTo(quint64 id, int position)
{
    const std::scoped_lock lock(mutex_);
    const auto from = std::ranges::find_if(items_, [&](const auto& item) { return item->id == id; });
    if (from == items_.end())
        return;
    auto item = std::move(*from);
    items_.erase(from);
    items_.insert(std::next(items_.begin(), std::clamp(position, 0, int(items_.size()))), std::move(item));
    tell();
}

void TransferQueue::pauseAll(bool paused)
{
    const std::scoped_lock lock(mutex_);
    paused_ = paused;
    if (paused)
        std::ranges::for_each(items_, [this](const auto& item) { interrupt(*item); });
    ++changes_;
    changed_.notify_all();
    tell();
}

bool TransferQueue::allPaused() const
{
    const std::scoped_lock lock(mutex_);
    return paused_;
}

void TransferQueue::removeDone()
{
    const std::scoped_lock lock(mutex_);
    std::erase_if(items_, [this](const auto& item) { return state(*item) == State::Done; });
    tell();
}

std::optional<TransferQueue::Question> TransferQueue::question() const
{
    const std::scoped_lock lock(mutex_);
    for (const auto& item : items_) {
        if (item->asking.empty() || item->paused)
            continue;
        const FileCopy& copy = item->asking.front().copy;
        return Question{item->id, copy.from, copy.to, item->target->text(copy.to), *copy.sourceInfo, copy.targetInfo.value_or(FileInfo())};
    }
    return {};
}

void TransferQueue::answer(const Question& question, WhenExists what, bool forAll)
{
    const std::scoped_lock lock(mutex_);
    const auto item = find(question.id);
    if (!item)
        return;
    if (forAll) {
        item->whenExists = what;
        for (Task& task : item->tasks) {
            if (task.copy.whenExists == WhenExists::Ask)
                task.copy.whenExists = what;
        }
    }
    const auto answered = std::ranges::stable_partition(item->asking, [&](const Task& task) { return !forAll && task.copy.to != question.to; });
    for (Task& task : answered) {
        task.copy.whenExists = what;
        item->tasks.push_front(std::move(task));
    }
    item->asking.erase(answered.begin(), answered.end());
    ++changes_;
    changed_.notify_all();
    tell();
}

void TransferQueue::stop()
{
    if (threads_.empty())
        return;
    pauseAll(true);
    for (std::jthread& thread : threads_)
        thread.request_stop();
    {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, graceAtEnd, [this] { return running_ == 0; });
        for (const auto& files : open_) {
            if (const auto open = files.lock())
                open->abort();
        }
    }
    threads_.clear();
}

QJsonArray TransferQueue::save() const
{
    const std::scoped_lock lock(mutex_);
    QJsonArray items;
    for (const auto& item : items_) {
        if (item->cancelled || state(*item) == State::Done)
            continue;
        QJsonArray tasks;
        const auto add = [&](const Task& task) {
            QJsonObject saved{{u"kind"_s, int(task.kind)}, {u"from"_s, task.copy.from.encoded()}, {u"to"_s, task.copy.to.encoded()},
                              {u"named"_s, task.named}, {u"whenExists"_s, int(task.copy.whenExists)}, {u"size"_s, qint64(task.size)}};
            if (const auto& part = task.copy.part) {
                saved[u"part"_s] = part->file.encoded();
                saved[u"partSize"_s] = qint64(part->size);
                saved[u"sourceSize"_s] = qint64(part->sourceSize);
                if (part->sourceModified)
                    saved[u"sourceModified"_s] = *part->sourceModified;
            }
            if (!task.relative.isEmpty())
                saved[u"relative"_s] = FilePath{task.relative}.encoded();
            if (task.link)
                saved[u"link"_s] = true;
            if (task.copied && item->deleteSource && task.kind == Task::Kind::File && !task.copy.part) {
                saved[u"copied"_s] = true;
                if (task.copy.sourceInfo) {
                    saved[u"sourceSize"_s] = qint64(task.copy.sourceInfo->size);
                    if (task.copy.sourceInfo->modified)
                        saved[u"sourceModified"_s] = *task.copy.sourceInfo->modified;
                }
                if (task.copiedTarget) {
                    saved[u"targetSize"_s] = qint64(task.copiedTarget->size);
                    if (task.copiedTarget->modified)
                        saved[u"targetModified"_s] = *task.copiedTarget->modified;
                }
                if (task.copy.targetInfo)
                    saved[u"hadTarget"_s] = true;
            }
            tasks.append(saved);
        };
        std::ranges::for_each(item->asking, add);
        std::ranges::for_each(item->tasks, add);
        std::ranges::for_each(item->failed, add);
        QJsonObject entry{{u"source"_s, item->source->id()}, {u"target"_s, item->target->id()}, {u"from"_s, item->from.encoded()},
                          {u"roots"_s, item->roots}, {u"to"_s, item->to.encoded()}, {u"whenExists"_s, int(item->whenExists)},
                          {u"keepTimes"_s, item->keepTimes}, {u"deleteSource"_s, item->deleteSource},
                          {u"bytes"_s, qint64(item->bytes)}, {u"allBytes"_s, qint64(item->allBytes)},
                          {u"files"_s, item->files}, {u"allFiles"_s, item->allFiles}, {u"skipped"_s, item->skipped}, {u"tasks"_s, tasks}};
        if (!item->mask.isEmpty())
            entry[u"mask"_s] = item->mask;
        if (item->bytesPerSecond > 0)
            entry[u"bytesPerSecond"_s] = item->bytesPerSecond;
        if (!item->sourceFolders.isEmpty()) {
            QJsonArray folders;
            for (const FilePath& folder : item->sourceFolders)
                folders.append(folder.encoded());
            entry[u"sourceFolders"_s] = folders;
        }
        if (item->skippedLinkCount > 0) {
            entry[u"skippedLinkCount"_s] = item->skippedLinkCount;
            entry[u"skippedLinks"_s] = QJsonArray::fromStringList(item->skippedLinks);
        }
        items.append(entry);
    }
    return items;
}

void TransferQueue::restore(const QJsonArray& saved, const std::function<std::shared_ptr<FilePlace>(const QString&)>& find)
{
    const std::scoped_lock lock(mutex_);
    for (const QJsonValue& value : saved) {
        const auto item = std::make_shared<Item>();
        item->source = find(value[u"source"_s].toString());
        item->target = find(value[u"target"_s].toString());
        if (!item->source || !item->target)
            continue; // Its session was deleted.
        item->id = ++lastId_;
        item->from = FilePath::decoded(value[u"from"_s].toString());
        item->roots = value[u"roots"_s].toInt();
        item->to = FilePath::decoded(value[u"to"_s].toString());
        item->whenExists = WhenExists(value[u"whenExists"_s].toInt());
        item->keepTimes = value[u"keepTimes"_s].toBool();
        item->deleteSource = value[u"deleteSource"_s].toBool();
        item->setMask(value[u"mask"_s].toString());
        item->bytesPerSecond = value[u"bytesPerSecond"_s].toInteger();
        item->limit.set(item->bytesPerSecond);
        for (const QJsonValue& folder : value[u"sourceFolders"_s].toArray())
            item->sourceFolders.append(FilePath::decoded(folder.toString()));
        item->paused = true;
        item->bytes = quint64(value[u"bytes"_s].toInteger());
        item->allBytes = quint64(value[u"allBytes"_s].toInteger());
        item->files = value[u"files"_s].toInteger();
        item->allFiles = value[u"allFiles"_s].toInteger();
        item->skipped = value[u"skipped"_s].toInteger();
        item->skippedLinkCount = value[u"skippedLinkCount"_s].toInteger();
        for (const QJsonValue& name : value[u"skippedLinks"_s].toArray())
            item->skippedLinks.append(name.toString());
        const auto exactInt64 = [](const QJsonValue& candidate) -> std::optional<qint64> {
            if (!candidate.isDouble())
                return std::nullopt;
            const double number = candidate.toDouble();
            if (!std::isfinite(number) || std::trunc(number) != number)
                return std::nullopt;
            const qint64 integer = candidate.toInteger();
            return double(integer) == number ? std::optional(integer) : std::nullopt;
        };
        for (const QJsonValue& from : value[u"tasks"_s].toArray()) {
            const QJsonObject obj = from.toObject();
            Task task{Task::Kind(obj[u"kind"_s].toInt()),
                      {FilePath::decoded(obj[u"from"_s].toString()), FilePath::decoded(obj[u"to"_s].toString()), WhenExists(obj[u"whenExists"_s].toInt())},
                      obj[u"named"_s].toBool(), quint64(obj[u"size"_s].toInteger())};
            if (const QJsonValue rel = obj[u"relative"_s]; !rel.isUndefined())
                task.relative = FilePath::decoded(rel.toString()).bytes;
            task.link = obj[u"link"_s].toBool();
            const bool hasPart = obj.contains(u"part"_s);
            if (hasPart) {
                task.copy.part = {FilePath::decoded(obj[u"part"_s].toString()), quint64(obj[u"partSize"_s].toInteger()), quint64(obj[u"sourceSize"_s].toInteger())};
                if (const QJsonValue modified = obj[u"sourceModified"_s]; !modified.isUndefined())
                    task.copy.part->sourceModified = modified.toInteger();
            }
            if (obj[u"copied"_s].isBool() && obj[u"copied"_s].toBool()) {
                const auto sourceSize = exactInt64(obj[u"sourceSize"_s]);
                const auto targetSize = exactInt64(obj[u"targetSize"_s]);
                const auto sourceModified = obj.contains(u"sourceModified"_s) ? exactInt64(obj[u"sourceModified"_s]) : std::nullopt;
                const auto targetModified = obj.contains(u"targetModified"_s) ? exactInt64(obj[u"targetModified"_s]) : std::nullopt;
                const bool sourceModValid = !obj.contains(u"sourceModified"_s) || sourceModified.has_value();
                const bool targetModValid = !obj.contains(u"targetModified"_s) || targetModified.has_value();
                const bool hadTargetValid = !obj.contains(u"hadTarget"_s) || obj[u"hadTarget"_s].isBool();
                if (item->deleteSource && task.kind == Task::Kind::File && !hasPart
                    && sourceSize && *sourceSize >= 0 && targetSize && *targetSize >= 0
                    && sourceModValid && targetModValid && hadTargetValid) {
                    task.copied = true;
                    task.restoredCopied = true;
                    FileInfo info;
                    info.kind = FileInfo::Kind::File;
                    info.size = quint64(*sourceSize);
                    info.modified = sourceModified;
                    task.copy.sourceInfo = info;
                    task.copiedTarget = Task::CopiedTarget{quint64(*targetSize), targetModified};
                    if (obj[u"hadTarget"_s].toBool())
                        task.copy.targetInfo = FileInfo();
                }
            }
            item->tasks.push_back(std::move(task));
        }
        items_.push_back(item);
    }
    tell();
}

void TransferQueue::tell()
{
    if (!told_.exchange(true))
        QMetaObject::invokeMethod(this, [this] {
            if (!refresh_.isActive())
                refresh_.start();
        });
}

void TransferQueue::refresh()
{
    told_ = false;
    const auto now = Clock::now();
    bool running = false;
    {
        const std::scoped_lock lock(mutex_);
        for (const auto& item : items_) {
            item->samples.emplace_back(now, item->moved);
            while (now - item->samples.front().first > speedOver)
                item->samples.pop_front();
        }
        running = running_ > 0;
    }
    if (running)
        refresh_.start(); // The speed changes also when nothing arrives.
    emit changed();
    const std::optional<Question> next = question();
    const std::optional<FilePath> asked = next ? std::optional(next->to) : std::nullopt;
    if (std::exchange(asked_, asked) != asked)
        emit questionChanged();
}

} // namespace muxora
