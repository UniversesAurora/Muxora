#include "control/file_control.hpp"

#include "files/file_copy.hpp"
#include "files/file_operations.hpp"
#include "files/local_files.hpp"

#include <window_system/window_manager.hpp>

#include <QMimeDatabase>
#include <QPointer>
#include <QTemporaryFile>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <vector>

using namespace std::chrono_literals;
using namespace Qt::StringLiterals;

namespace muxora {
namespace {

constexpr qsizetype maxDirectoryEntries = 10'000;
constexpr qsizetype sniffSize = 8 * 1024;
constexpr size_t bufferSize = 64 * 1024;
constexpr quint64 maxEditableBytes = 16 * 1024 * 1024;
constexpr int maxPoolThreads = 4;
constexpr auto idleTimeout = 30s;

QByteArrayView completeUtf8(QByteArrayView bytes, bool atEof)
{
    if (atEof)
        return bytes;
    for (qsizetype k = 1; k <= 3 && k <= bytes.size(); ++k) {
        const uchar b = uchar(bytes[bytes.size() - k]);
        if ((b & 0x80) == 0)
            break;
        if ((b & 0xC0) == 0xC0) {
            if (const int len = (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 1; len > k)
                bytes.chop(k);
            break;
        }
    }
    return bytes;
}

} // namespace

std::optional<DirectorySlice> listDirectory(const FilePlace& place, FileSystem& files, const QString& path,
                                            const FilePath& current, const std::optional<FileMasks>& masks,
                                            qsizetype from, qsizetype limit, const std::stop_token& stop,
                                            FileError* error)
{
    const auto folder = resolvePath(place, files, path, current, true, error);
    const auto folderInfo = folder ? files.stat(*folder, true, error) : std::nullopt;
    if (!folderInfo)
        return {};
    if (folderInfo->kind != FileInfo::Kind::Directory) {
        *error = {FileError::Kind::Other, u"This path is not a folder. Use file_read for a file."_s};
        return {};
    }

    const QDateTime now = masks ? QDateTime::currentDateTime() : QDateTime();
    const bool wantFiles = !masks || masks->includesAny(false) || !masks->includesAny(true);
    const bool wantFolders = !masks || masks->includesAny(true) || !masks->includesAny(false);
    QList<FileInfo> matched;
    const bool ok = files.list(*folder, [&](const QList<FileInfo>& batch) {
        for (const FileInfo& info : batch) {
            const bool isDir = info.kind == FileInfo::Kind::Directory;
            if (masks) {
                const FileMasks::Item item{.name = QString::fromUtf8(info.name), .isFolder = isDir,
                                           .size = info.kind == FileInfo::Kind::File ? info.size : 0, .modified = info.modified};
                if (!(isDir ? wantFolders : wantFiles) || !masks->matches(item, now))
                    continue;
            }
            matched.append(info);
            if (matched.size() >= maxDirectoryEntries)
                return false;
        }
        return !stop.stop_requested();
    }, error);
    if (!ok || stop.stop_requested())
        return {};

    std::ranges::sort(matched, [](const FileInfo& a, const FileInfo& b) {
        if ((a.kind == FileInfo::Kind::Directory) != (b.kind == FileInfo::Kind::Directory))
            return a.kind == FileInfo::Kind::Directory;
        const int cmp = QString::fromUtf8(a.name).compare(QString::fromUtf8(b.name), Qt::CaseInsensitive);
        return cmp != 0 ? cmp < 0 : a.name < b.name;
    });

    const qsizetype start = std::clamp<qsizetype>(from, 0, matched.size());
    return DirectorySlice{*folder, matched.sliced(start, std::clamp<qsizetype>(limit, 0, matched.size() - start)), matched.size()};
}

std::optional<FileSlice> readFileLines(const FilePlace& place, FileSystem& files, const QString& path,
                                       const FilePath& current, qint64 fromLine, qint64 maxLines,
                                       qsizetype maxChars, const std::stop_token& stop, FileError* error)
{
    const auto file = resolvePath(place, files, path, current, true, error);
    const auto info = file ? files.stat(*file, true, error) : std::nullopt;
    if (!info)
        return {};
    if (info->kind == FileInfo::Kind::Directory) {
        *error = {FileError::Kind::Other, u"This path is a folder, not a file. Use file_list to list it."_s};
        return {};
    }
    auto reader = files.read(*file, 0, error);
    if (!reader)
        return {};

    FileSlice slice{.file = *file, .fileSize = info->size, .firstLine = fromLine, .lastLine = fromLine - 1};
    const qsizetype lineByteCap = maxChars * 4 + 4;
    qint64 line = 1, kept = 0;
    QByteArray lineBuf;
    quint64 lineBytes = 0;
    bool moreAfter = false, finished = false, atEof = false, checkedBinary = false;

    const auto finishLine = [&](bool hasNewline, bool moreInChunk) {
        const bool full = lineBytes == quint64(lineBuf.size());
        const QString decoded = QString::fromUtf8(completeUtf8(lineBuf, full));
        if (kept == 0 && (!full || decoded.size() > maxChars)) {
            qsizetype cut = std::min<qsizetype>(decoded.size(), maxChars);
            if (cut > 0 && cut < decoded.size() && decoded[cut - 1].isHighSurrogate())
                --cut;
            slice.text = decoded.first(cut);
            slice.lastLine = fromLine;
            slice.truncatedLineBytes = hasNewline ? lineBytes - 1 : lineBytes;
            moreAfter = hasNewline && moreInChunk;
            finished = true;
        } else if (!full || slice.text.size() + decoded.size() > maxChars) {
            moreAfter = finished = true;
        } else {
            slice.text += decoded;
            slice.lastLine = fromLine + ++kept - 1;
            lineBuf.clear();
            lineBytes = 0;
            ++line;
            if (kept >= maxLines) {
                moreAfter = moreInChunk;
                finished = true;
            }
        }
    };

    std::vector<char> buffer(bufferSize);
    while (!finished && !atEof) {
        if (stop.stop_requested())
            return {};
        const qint64 n = reader->read(buffer, error);
        if (n < 0)
            return {};
        if (n == 0) {
            atEof = true;
            break;
        }
        const QByteArrayView chunk(buffer.data(), n);
        if (!std::exchange(checkedBinary, true)) {
            const QByteArrayView head = chunk.first(std::min<qsizetype>(chunk.size(), sniffSize));
            if (head.contains('\0') || !completeUtf8(head, chunk.size() < sniffSize && info->size <= quint64(chunk.size())).isValidUtf8()) {
                const QMimeType mime = QMimeDatabase().mimeTypeForFileNameAndData(QString::fromUtf8(file->name()), QByteArray(head));
                return FileSlice{.file = *file, .fileSize = info->size, .binary = true, .mimeType = mime.name()};
            }
        }
        for (qsizetype pos = 0; pos < chunk.size() && !finished;) {
            const void* nl = std::memchr(chunk.data() + pos, '\n', size_t(chunk.size() - pos));
            const qsizetype span = nl ? (static_cast<const char*>(nl) - (chunk.data() + pos) + 1) : (chunk.size() - pos);
            if (line >= fromLine) {
                if (lineBuf.size() < lineByteCap)
                    lineBuf.append(chunk.data() + pos, std::min(span, lineByteCap - lineBuf.size()));
                lineBytes += quint64(span);
                if (nl)
                    finishLine(true, pos + span < chunk.size());
            } else if (nl) {
                ++line;
            }
            pos += span;
        }
    }
    if (!finished && line >= fromLine && lineBytes > 0)
        finishLine(false, false);
    if (!moreAfter && !atEof && (kept >= maxLines || slice.truncatedLineBytes)) {
        char peek = 0;
        const qint64 n = reader->read(std::span(&peek, 1), error);
        if (n < 0)
            return {};
        moreAfter = n > 0;
    }
    if (moreAfter)
        slice.nextLine = slice.lastLine + 1;
    return slice;
}

bool writeBytes(FileSystem& target, const FilePath& to, QByteArrayView bytes, bool overwrite,
                const std::stop_token& stop, FileError* error)
{
    QTemporaryFile temp;
    if (!temp.open() || temp.write(bytes.data(), bytes.size()) != bytes.size() || !temp.flush()) {
        *error = {FileError::Kind::Other, temp.errorString()};
        return false;
    }
    temp.close();
    LocalFiles local;
    FileCopy copy{.from = LocalFiles::path(temp.fileName()), .to = to,
                  .whenExists = overwrite ? WhenExists::Replace : WhenExists::Ask};
    const FileCopy::Result result = copy.run(local, target, {.keepTimes = false}, stop, error);
    if (result == FileCopy::Result::Done)
        return true;
    if (copy.part) {
        FileError ignored;
        target.remove(copy.part->file, false, &ignored);
    }
    if (result == FileCopy::Result::Exists)
        *error = {FileError::Kind::Exists, u"The file already exists. Pass overwrite: true to replace it, or old_text to edit part of it."_s};
    return false;
}

bool replaceInTextFile(FileSystem& files, const FilePath& path, const QString& oldText, const QString& newText,
                       const std::stop_token& stop, FileError* error)
{
    const auto before = files.stat(path, true, error);
    if (!before)
        return false;
    if (before->kind != FileInfo::Kind::File) {
        *error = {FileError::Kind::Other, u"This path is not a regular file."_s};
        return false;
    }
    if (before->size > maxEditableBytes) {
        *error = {FileError::Kind::Unsupported, u"The file is larger than 16 MB; edit it in a terminal or transfer it."_s};
        return false;
    }

    auto reader = files.read(path, 0, error);
    if (!reader)
        return false;
    QByteArray raw;
    raw.reserve(qsizetype(before->size));
    std::vector<char> buffer(bufferSize);
    for (;;) {
        if (stop.stop_requested())
            return false;
        const qint64 n = reader->read(buffer, error);
        if (n < 0)
            return false;
        if (n == 0)
            break;
        if (quint64(raw.size() + n) > maxEditableBytes) {
            *error = {FileError::Kind::Unsupported, u"The file is larger than 16 MB."_s};
            return false;
        }
        raw.append(buffer.data(), n);
    }
    const auto after = reader->info(error);
    if (!after)
        return false;
    reader.reset();
    if (after->size != before->size || after->modified != before->modified) {
        *error = {FileError::Kind::Other, u"The file changed while it was being read."_s};
        return false;
    }
    if (raw.contains('\0') || !raw.isValidUtf8()) {
        *error = {FileError::Kind::Unsupported, u"The file is not valid UTF-8 text."_s};
        return false;
    }

    QString content = QString::fromUtf8(raw), needle = oldText, replacement = newText;
    qsizetype at = content.indexOf(needle);
    if (at < 0 && content.contains(u"\r\n"_s) && !oldText.contains(u"\r\n"_s) && oldText.contains(u'\n')) {
        needle = QString(oldText).replace(u"\n"_s, u"\r\n"_s);
        at = content.indexOf(needle);
        if (at >= 0 && !newText.contains(u"\r\n"_s))
            replacement = QString(newText).replace(u"\n"_s, u"\r\n"_s);
    }
    if (at < 0) {
        *error = {FileError::Kind::NotFound, u"old_text was not found in the file."_s};
        return false;
    }
    if (content.indexOf(needle, at + 1) >= 0) {
        *error = {FileError::Kind::Other, u"old_text appears more than once in the file. Include more surrounding text."_s};
        return false;
    }
    content.replace(at, needle.size(), replacement);
    return writeBytes(files, path, content.toUtf8(), true, stop, error);
}

std::optional<FilePath> moveEntry(const FilePlace& place, FileSystem& files, const FilePath& from, const QString& to,
                                  const FilePath& current, FileError* error)
{
    const QString trimmed = to.trimmed();
    if (!files.stat(from, false, error))
        return {};
    const bool bareName = !trimmed.contains(u'/') && !trimmed.contains(u'\\') && !trimmed.startsWith(u'~')
        && trimmed != "."_L1 && trimmed != ".."_L1;
    auto dest = resolvePath(place, files, trimmed, bareName ? from.parent() : current, false, error);
    if (!dest)
        return {};

    const LocalFiles local;
    const auto sameNameOnDisk = [&](const FilePath& a, const FilePath& b) {
        return !place.isServer() && a.parent() == b.parent() && local.nameKey(a.name()) == local.nameKey(b.name());
    };
    FileError ignored;
    if (const auto existing = files.stat(*dest, true, &ignored);
        existing && existing->kind == FileInfo::Kind::Directory && !sameNameOnDisk(from, *dest)) {
        dest = dest->child(from.name());
    }
    if (*dest == from) {
        *error = {FileError::Kind::Other, u"Source and destination are the same."_s};
        return {};
    }
    if (dest->bytes.startsWith(from.child({}).bytes)) {
        *error = {FileError::Kind::Other, u"A folder cannot be moved into itself."_s};
        return {};
    }
    return files.rename(from, *dest, sameNameOnDisk(from, *dest), error) ? dest : std::nullopt;
}

DeleteOutcome deleteEntry(const FilePlace& place, FileSystem& files, const FilePath& path,
                          const std::stop_token& stop, FileError* error)
{
    if (!files.stat(path, false, error))
        return DeleteOutcome::Failed;
    if (!place.isServer() && !LocalFiles::native(path).startsWith(u"\\\\"_s))
        return files.trash(path, error) ? DeleteOutcome::Trashed : DeleteOutcome::Failed;
    return removeTree(files, path, stop, error) ? DeleteOutcome::RemovedPermanently : DeleteOutcome::Failed;
}

FileRunner::FileRunner(window_system::WindowManager& windows, QObject* parent) : QObject(parent), windows_(windows) {}

FileRunner::~FileRunner() { clear(); }

void FileRunner::clear()
{
    ++generation_;
    if (idle_)
        idle_->stop();
    emit stopping();
    for (const Place& entry : std::as_const(places_)) {
        if (entry.files)
            entry.files->abort();
    }
    places_.clear();
    if (pool_)
        pool_->waitForDone();
    running_ = 0;
}

void FileRunner::submit(QObject& owner, std::shared_ptr<FilePlace> place,
                        std::function<void(FileSystem& files, const std::stop_token& stop, FileError* error)> work,
                        std::function<void(const QString& asksUser, const FileError& error)> done)
{
    const QString id = place->id();
    Place& kept = places_[id];
    kept.place = place;
    if (!kept.asking.isEmpty()) {
        if (running_ == 0)
            armIdle();
        return done(kept.asking, {});
    }

    if (!pool_) {
        pool_ = std::make_unique<QThreadPool>();
        pool_->setMaxThreadCount(maxPoolThreads);
    }
    if (idle_)
        idle_->stop();
    ++running_;

    struct Job {
        std::stop_source stop;
        std::atomic<bool> opening{true};
        std::atomic<bool> skipWork{false};
        bool answered = false;
    };
    const auto job = std::make_shared<Job>();
    auto* scope = new QObject(this);
    const QPointer guard(&owner);
    connect(this, &FileRunner::stopping, scope, [job] { job->stop.request_stop(); });
    connect(&owner, &QObject::destroyed, scope, [job] {
        if (!job->answered)
            job->stop.request_stop();
    });
    if (place->isServer()) {
        connect(&windows_, &window_system::WindowManager::userAsked, scope,
                [this, id, job, scope = QPointer(scope), guard, done](const QString& title) {
            if (job->answered || !job->opening.load())
                return;
            job->answered = true;
            job->skipWork.store(true);
            places_[id].asking = title;
            delete scope;
            if (guard)
                done(title, {});
        });
    }

    const QPointer self(this);
    const QPointer scopeGuard(scope);
    const quint64 generation = generation_;
    pool_->start([self, generation, id, place = std::move(place), job, scopeGuard, guard,
                  work = std::move(work), done = std::move(done)]() mutable {
        const std::stop_token stop = job->stop.get_token();
        FileError error;
        std::shared_ptr<FileSystem> files = stop.stop_requested() ? nullptr : place->open(stop, &error);
        job->opening.store(false);
        if (files && !job->skipWork.load() && !stop.stop_requested())
            work(*files, stop, &error);
        if (!self)
            return;
        QMetaObject::invokeMethod(self, [self, generation, id, files = std::move(files), error = std::move(error),
                                         job, scopeGuard, guard, done = std::move(done)]() mutable {
            delete scopeGuard;
            if (!self || generation != self->generation_)
                return;
            if (const auto it = self->places_.find(id); it != self->places_.end()) {
                it->asking.clear();
                if (files && error.kind != FileError::Kind::Lost)
                    it->files = std::move(files);
                else if (error.kind == FileError::Kind::Lost)
                    it->files.reset();
            }
            if (--self->running_ == 0)
                self->armIdle();
            if (!job->answered && guard && !job->stop.stop_requested()) {
                job->answered = true;
                done({}, error);
            }
        }, Qt::QueuedConnection);
    });
}

void FileRunner::armIdle()
{
    if (!idle_) {
        idle_ = new QTimer(this);
        idle_->setSingleShot(true);
        connect(idle_, &QTimer::timeout, this, [this] {
            if (running_ == 0)
                places_.clear();
        });
    }
    idle_->start(idleTimeout);
}

} // namespace muxora
