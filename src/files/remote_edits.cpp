#include "remote_edits.hpp"

#include "local_files.hpp"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QTimeZone>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

struct Stamp {
    qint64 size;
    QDateTime modified;
    bool operator==(const Stamp&) const = default;
};

Stamp stamp(const QString& file)
{
    const QFileInfo info(file);
    return {info.size(), info.lastModified(QTimeZone::UTC)};
}

void removeCopyDir(const QString& directory)
{
    QDir dir(directory);
    for (const QFileInfo& file : dir.entryInfoList(QDir::Files | QDir::Hidden)) {
        const QString path = file.absoluteFilePath();
        QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::WriteOwner | QFileDevice::WriteUser);
    }
    dir.removeRecursively();
}

} // namespace

struct RemoteEdits::Edit {
    Status status;
    std::shared_ptr<FilePlace> place;
    Job job = Job::Download;
    FileCopy copy;
    FileInfo server;
    Stamp local{}; // Nothing until it was downloaded once.

    [[nodiscard]] QString sending() const { return status.localFile + u".sending"_s; }

    State transfer(const std::stop_token& stop, FileError* error)
    {
        LocalFiles disk;
        const bool download = job == Job::Download;
        if (const QString directory = QFileInfo(status.localFile).absolutePath(); !QDir().mkpath(directory)) {
            error->text = QCoreApplication::translate("Muxora", "Cannot create the folder %1.").arg(directory);
            return State::Failed;
        }

        copy.sourceInfo.reset();
        const auto files = place->open(stop, error);
        if (!files)
            return State::Failed;
        const std::stop_callback abort(stop, [&] { files->abort(); });
        if (job == Job::Upload || job == Job::Overwrite) {
            const auto now = files->stat(status.remote, true, error);
            if (!now && error->kind != FileError::Kind::NotFound)
                return State::Failed;
            if (const Stamp saved = stamp(status.localFile); local != saved) {
                // What was to be sent before is not the last that was saved.
                copy.part.reset();
                if (QFile old(sending()); old.exists() && !old.remove()) {
                    error->text = old.errorString();
                    return State::Failed;
                }
                local = saved;
            }
            if (job == Job::Upload && (!now || now->size != server.size || now->modified != server.modified))
                return State::Conflict;
            // While a file is read, nobody can put another in its place: the
            // editor could not save until all is sent.
            if (!QFileInfo::exists(sending())) {
                if (QFile file(status.localFile); !file.copy(sending())) {
                    error->text = file.errorString();
                    return State::Failed;
                }
            }
        }
        if (job != Job::ReadBack) {
            if (status.readOnly && QFileInfo::exists(status.localFile)) // It could not be replaced.
                QFile::setPermissions(status.localFile, QFile::permissions(status.localFile) | QFileDevice::WriteOwner | QFileDevice::WriteUser);
            const FilePath path = LocalFiles::path(download ? status.localFile : sending());
            copy.from = download ? status.remote : path;
            copy.to = download ? path : status.remote;
            copy.whenExists = WhenExists::Replace;
            FileCopy::Options options;
            options.keepTimes = download;
            const auto result = download ? copy.run(*files, disk, options, stop, error)
                                         : copy.run(disk, *files, options, stop, error);
            if (result != FileCopy::Result::Done) {
                if (result == FileCopy::Result::Skipped || result == FileCopy::Result::Exists)
                    error->text = QCoreApplication::translate("Muxora", "The file could not be replaced.");
                return State::Failed;
            }
            if (download) {
                server = *copy.sourceInfo;
                if (status.readOnly) {
                    const auto readOnlyPerms = QFile::permissions(status.localFile)
                        & ~(QFileDevice::WriteOwner | QFileDevice::WriteUser | QFileDevice::WriteGroup | QFileDevice::WriteOther);
                    QFile::setPermissions(status.localFile, readOnlyPerms);
                    return State::Viewing;
                }
                local = stamp(status.localFile);
                return State::Watching;
            }
            QFile::remove(sending());
            job = Job::ReadBack;
        }
        const auto written = files->stat(status.remote, true, error);
        if (!written)
            return State::Failed;
        server = *written;
        return State::Watching;
    }
};

RemoteEdits::RemoteEdits(QString baseDirectory, QObject* parent)
    : QObject(parent)
    , base_(std::move(baseDirectory))
    , worker_([this](const std::stop_token& stop) { run(stop); })
{
    for (const QFileInfo& entry : QDir(base_).entryInfoList({u"view-*"_s}, QDir::Dirs | QDir::NoDotAndDotDot))
        removeCopyDir(entry.absoluteFilePath());
    connect(&watcher_, &WatchedFiles::changed, this, [this] {
        watch();
        const QPointer guard(this);
        for (const Status& status : list()) {
            if (status.readOnly)
                continue;
            Edit& edit = edits_.at(status.id);
            // Somebody who has saved again wants it there, whatever was before.
            if (edit.status.state != State::Downloading && edit.status.state != State::Uploading && QFileInfo::exists(edit.status.localFile)
                && stamp(edit.status.localFile) != edit.local)
                start(edit, Job::Upload);
            if (!guard)
                return;
        }
    });
}

RemoteEdits::~RemoteEdits()
{
    worker_.request_stop();
    worker_.join();
    watcher_.watch({});
    for (const auto& [id, edit] : edits_) {
        if (edit.status.readOnly || edit.local == Stamp{} || (edit.status.state == State::Watching && stamp(edit.status.localFile) == edit.local))
            removeCopyDir(QFileInfo(edit.status.localFile).absolutePath());
    }
}

quint64 RemoteEdits::open(const std::shared_ptr<FilePlace>& place, FilePath file, bool readOnly)
{
    for (auto& [key, edit] : edits_) {
        if (edit.place->id() != place->id() || edit.status.remote != file || edit.status.readOnly != readOnly)
            continue;
        const quint64 id = key;
        if (edit.status.state != State::Downloading) {
            if (!readOnly && QFileInfo::exists(edit.status.localFile))
                emit ready(id, edit.status.localFile);
            else if (edit.status.state != State::Uploading)
                start(edit, Job::Download);
        }
        return id;
    }
    const quint64 id = ++lastId_;
    const QString directory = (readOnly ? u"view-"_s : u"edit-"_s) + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString localFile = QDir(base_).filePath(directory + u'/' + QString::fromUtf8(LocalFiles().nameFor(file.name())));
    auto it = edits_.emplace(id, Edit{{id, place->id(), std::move(file), localFile, State::Downloading, {}, readOnly}, place}).first;
    start(it->second, Job::Download);
    return id;
}

QList<RemoteEdits::Status> RemoteEdits::list() const
{
    QList<Status> result;
    for (const auto& [id, edit] : edits_)
        result.append(edit.status);
    return result;
}

RemoteEdits::Status RemoteEdits::status(quint64 id) const
{
    return edits_.at(id).status;
}

void RemoteEdits::overwrite(quint64 id)
{
    start(edits_.at(id), Job::Overwrite);
}

void RemoteEdits::reload(quint64 id)
{
    start(edits_.at(id), Job::Download);
}

void RemoteEdits::retry(quint64 id)
{
    Edit& edit = edits_.at(id);
    start(edit, edit.job);
}

void RemoteEdits::watch()
{
    QStringList files;
    for (const auto& [id, edit] : edits_) {
        if (!edit.status.readOnly)
            files.append(edit.status.localFile);
    }
    watcher_.watch(files);
}

void RemoteEdits::start(Edit& edit, Job job)
{
    if (edit.job != job)
        edit.copy = {};
    edit.job = job;
    edit.status.state = job == Job::Download ? State::Downloading : State::Uploading;
    edit.status.text.clear();
    {
        const std::scoped_lock lock(mutex_);
        jobs_.push_back(edit);
    }
    pending_.notify_one();
    emit changed(edit.status.id);
}

void RemoteEdits::run(const std::stop_token& stop)
{
    std::unique_lock lock(mutex_);
    while (pending_.wait(lock, stop, [this] { return !jobs_.empty(); }) && !stop.stop_requested()) {
        Edit edit = std::move(jobs_.front());
        jobs_.pop_front();
        lock.unlock();
        FileError error;
        edit.status.state = edit.transfer(stop, &error);
        if (edit.status.state == State::Failed)
            edit.status.text = error.text;
        QMetaObject::invokeMethod(this, [this, result = std::move(edit)]() mutable {
            const quint64 id = result.status.id;
            Edit& current = edits_.at(id);
            current = std::move(result);
            watch();
            const QString file = current.status.localFile;
            const bool download = current.job == Job::Download;
            const bool copied = current.status.state == State::Watching;
            const bool interrupted = current.job != Job::ReadBack && current.copy.sourceInfo.has_value();
            if (!current.status.readOnly && !download && (copied || interrupted) && QFileInfo::exists(file) && current.local != stamp(file)) {
                start(current, current.job == Job::Overwrite ? Job::Overwrite : Job::Upload);
                return;
            }
            const bool opened = download && (current.status.state == State::Watching || current.status.state == State::Viewing);
            const QPointer guard(this);
            emit changed(id);
            if (guard && opened)
                emit ready(id, file);
        }, Qt::QueuedConnection);
        lock.lock();
    }
}

} // namespace muxora
