#include "files_service.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>

namespace muxora {
namespace {

lua_runtime::ScriptResult failure(QString message) { return {false, {}, std::move(message)}; }

} // namespace

FilesService::FilesService(QObject *parent) : QObject(parent) {}

FilesService::~FilesService() { stop(); }

void FilesService::setRuntime(lua_runtime::ScriptRuntime *runtime) {
    if (runtime_ == runtime)
        return;
    disconnect(finishedConnection_);
    stop();
    runtime_ = runtime;
    if (runtime_)
        finishedConnection_ =
            connect(runtime_, &lua_runtime::ScriptRuntime::finished, this, &FilesService::onJobFinished);
}

FilesService::Stamp FilesService::readStamp(const QString &path) {
    std::error_code error;
    const std::filesystem::path native(path.toStdU16String());
    const auto status = std::filesystem::status(native, error);
    if (error || !std::filesystem::exists(status))
        return {};
    const bool directory = std::filesystem::is_directory(status);
    const auto size = directory ? 0 : std::filesystem::file_size(native, error);
    error.clear();
    const auto modified = std::filesystem::last_write_time(native, error);
    return {true, directory, error ? 0 : size, error ? std::filesystem::file_time_type{} : modified};
}

void FilesService::armWatcher(Watch &watch) {
    if (QFileInfo(watch.path).isDir())
        watch.watcher.watch({watch.path + QStringLiteral("/*")});
    else
        watch.watcher.watch({watch.path});
}

lua_runtime::ScriptResult FilesService::invoke(const QString &method, const QVariantList &args,
                                               const QVariantMap &context) {
    if (method == QStringLiteral("files.watch")) {
        const QString callback = args.value(1).toString();
        const QPointer<lua_runtime::ScriptRuntime> runtime(runtime_);
        bool transferred = false;
        const auto release = qScopeGuard([&] {
            if (!transferred && runtime && !callback.isEmpty())
                runtime->releaseCallback(callback);
        });
        if (!runtime_ || args.value(1).metaType().id() != QMetaType::QString || callback.isEmpty())
            return failure(QCoreApplication::translate("Muxora", "Watching a path requires a valid callback."));
        if (args.value(0).metaType().id() != QMetaType::QString)
            return failure(QCoreApplication::translate("Muxora", "Watched path must be a non-empty string."));
        const QString rawPath = args[0].toString();
        if (rawPath.trimmed().isEmpty() || rawPath.size() > 32768 || rawPath.contains(QChar::Null))
            return failure(QCoreApplication::translate("Muxora", "Watched path must be a non-empty string."));
        if (int(watches_.size()) >= maximumWatches)
            return failure(QCoreApplication::translate("Muxora", "At most 64 file watches may be active at once."));
        const QString target = QDir::cleanPath(QFileInfo(rawPath).absoluteFilePath());
        const QString id = QStringLiteral("watch.%1").arg(++nextId_);
        auto watch = std::make_unique<Watch>();
        watch->id = id;
        watch->path = target;
        watch->callback = callback;
        watch->context = context;
        watch->stamp = readStamp(target);
        armWatcher(*watch);
        connect(&watch->watcher, &WatchedFiles::changed, this, [this, id] { onWatchChanged(id); });
        watches_.emplace(id, std::move(watch));
        transferred = true;
        return {true, {id}, {}};
    }
    if (method == QStringLiteral("files.unwatch")) {
        if (args.isEmpty() || args[0].metaType().id() != QMetaType::QString)
            return failure(QCoreApplication::translate("Muxora", "File watch ID must be a string."));
        return {true, {unwatch(args[0].toString())}, {}};
    }
    return failure(QCoreApplication::translate("Muxora", "Unknown script service: %1").arg(method));
}

void FilesService::onWatchChanged(const QString &id) {
    const auto found = watches_.find(id);
    if (found == watches_.end())
        return;
    Watch &watch = *found->second;
    const bool wasDirectory = watch.stamp.exists && watch.stamp.isDirectory;
    const Stamp now = readStamp(watch.path);
    armWatcher(watch);
    // Directory watches attach only to the target directory itself while it
    // exists, so any settled notification reflects a change inside it.
    const bool changed = (wasDirectory && now.exists && now.isDirectory) || now != watch.stamp;
    watch.stamp = now;
    if (changed)
        dispatchWatch(watch);
}

void FilesService::dispatchWatch(Watch &watch) {
    if (!runtime_)
        return;
    if (watch.runningJob != 0) {
        watch.pending = true;
        return;
    }
    const QVariantMap event{
        {QStringLiteral("id"), watch.id},
        {QStringLiteral("path"), watch.path},
        {QStringLiteral("exists"), watch.stamp.exists},
    };
    const quint64 job = runtime_->invoke(watch.callback, watch.context, event);
    if (!job) {
        const QString id = watch.id;
        const QString callback = watch.callback;
        watches_.erase(id);
        if (runtime_)
            runtime_->releaseCallback(callback);
        emit scriptError(
            QCoreApplication::translate("Muxora", "Lua runtime is overloaded; stopped file watch %1.").arg(id));
        return;
    }
    watch.runningJob = job;
    callbackJobs_.insert(job, watch.id);
}

void FilesService::onJobFinished(quint64 job, const lua_runtime::ScriptResult &result) {
    if (const QString retired = retiredCallbacks_.take(job); !retired.isEmpty()) {
        if (runtime_)
            runtime_->releaseCallback(retired);
        return;
    }
    const QString id = callbackJobs_.take(job);
    if (id.isEmpty())
        return;
    const auto found = watches_.find(id);
    if (found == watches_.end())
        return;
    Watch &watch = *found->second;
    watch.runningJob = 0;
    if (!result.ok) {
        const QString callback = watch.callback;
        watches_.erase(found);
        if (runtime_)
            runtime_->releaseCallback(callback);
        emit scriptError(result.error);
        return;
    }
    if (std::exchange(watch.pending, false)) {
        watch.stamp = readStamp(watch.path);
        dispatchWatch(watch);
    }
}

bool FilesService::unwatch(const QString &id) {
    const auto found = watches_.find(id);
    if (found == watches_.end())
        return false;
    const quint64 runningJob = found->second->runningJob;
    const QString callback = found->second->callback;
    watches_.erase(found);
    if (runningJob != 0) {
        callbackJobs_.remove(runningJob);
        retiredCallbacks_.insert(runningJob, callback);
    } else if (runtime_) {
        runtime_->releaseCallback(callback);
    }
    return true;
}

void FilesService::stop() {
    auto active = std::exchange(watches_, {});
    callbackJobs_.clear();
    auto retired = std::exchange(retiredCallbacks_, {});
    if (!runtime_)
        return;
    for (auto &[id, watch] : active)
        runtime_->releaseCallback(watch->callback);
    for (auto it = retired.cbegin(); it != retired.cend(); ++it)
        runtime_->releaseCallback(it.value());
}

} // namespace muxora
