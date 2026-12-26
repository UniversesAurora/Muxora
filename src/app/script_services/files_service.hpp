#pragma once

#include "common/watched_files.hpp"
#include <lua_runtime/script_runtime.hpp>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <filesystem>
#include <map>
#include <memory>

namespace muxora {

class FilesService final : public QObject {
    Q_OBJECT
  public:
    static constexpr int maximumWatches = 64;

    explicit FilesService(QObject *parent = nullptr);
    ~FilesService() override;

    void setRuntime(lua_runtime::ScriptRuntime *runtime);
    lua_runtime::ScriptResult invoke(const QString &method, const QVariantList &args, const QVariantMap &context);
    void stop();
    [[nodiscard]] int activeCount() const { return int(watches_.size()); }

  signals:
    void scriptError(QString message);

  private:
    struct Stamp {
        bool exists = false;
        bool isDirectory = false;
        std::uintmax_t size = 0;
        std::filesystem::file_time_type modified{};
        bool operator==(const Stamp &) const = default;
    };

    struct Watch {
        QString id;
        QString path;
        QString callback;
        QVariantMap context;
        WatchedFiles watcher;
        Stamp stamp;
        quint64 runningJob = 0;
        bool pending = false;
    };

    static Stamp readStamp(const QString &path);
    static void armWatcher(Watch &watch);
    void onWatchChanged(const QString &id);
    void dispatchWatch(Watch &watch);
    void onJobFinished(quint64 job, const lua_runtime::ScriptResult &result);
    bool unwatch(const QString &id);

    QPointer<lua_runtime::ScriptRuntime> runtime_;
    QMetaObject::Connection finishedConnection_;
    std::map<QString, std::unique_ptr<Watch>> watches_;
    QHash<quint64, QString> callbackJobs_;
    QHash<quint64, QString> retiredCallbacks_;
    quint64 nextId_ = 0;
};

} // namespace muxora
