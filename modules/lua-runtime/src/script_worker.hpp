#pragma once

#include <lua_runtime/script_runtime.hpp>
#include <lua.h>
#include <QElapsedTimer>
#include <QHash>
#include <QQueue>
#include <QSet>
#include <QTimer>
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <mutex>

namespace lua_runtime::detail {

struct SharedStatistics {
    std::atomic<quint64> memory{0};
    std::atomic<quint64> peak{0};
    std::atomic<int> pending{0};
    std::atomic<int> suspended{0};
    std::atomic<int> pendingRejections{0};
    std::atomic<int> retainedCallbacks{0};
    std::atomic<quint64> queuedBytes{0};
    std::atomic<int> pendingLogs{0};
    std::atomic<quint64> generation{1};
    std::atomic<quint64> cancellation{1};
    std::atomic<qint64> executionStarted{0};
    std::atomic<bool> stopping{false};
    mutable std::mutex cancelledMutex;
    QSet<quint64> cancelledJobs;
    std::atomic<int> cancelledCount{0};

    void markJobCancelled(quint64 id) {
        const std::lock_guard lock(cancelledMutex);
        if (!cancelledJobs.contains(id)) {
            cancelledJobs.insert(id);
            cancelledCount.store(int(cancelledJobs.size()), std::memory_order_release);
        }
    }

    bool isJobCancelled(quint64 id) const {
        if (cancelledCount.load(std::memory_order_acquire) == 0)
            return false;
        const std::lock_guard lock(cancelledMutex);
        return cancelledJobs.contains(id);
    }

    void clearJobCancelled(quint64 id) {
        if (cancelledCount.load(std::memory_order_acquire) == 0)
            return;
        const std::lock_guard lock(cancelledMutex);
        if (cancelledJobs.remove(id))
            cancelledCount.store(int(cancelledJobs.size()), std::memory_order_release);
    }

    void clearAllCancelledJobs() {
        const std::lock_guard lock(cancelledMutex);
        cancelledJobs.clear();
        cancelledCount.store(0, std::memory_order_release);
    }
};

struct ScriptJob {
    quint64 id = 0;
    quint64 generation = 0;
    quint64 cancellation = 0;
    quint64 retainedBytes = 0;
    int timeoutMs = 0;
    QByteArray source;
    QByteArray name;
    QString callbackId;
    QVariantMap context;
    QVariant event;
};

class ScriptWorker final : public QObject {
    Q_OBJECT
  public:
    ScriptWorker(RuntimeLimits limits, std::shared_ptr<SharedStatistics> statistics);
    ~ScriptWorker() override;
    void enqueue(ScriptJob job);
    void setHostInteractive(quint64 job, quint64 generation, quint64 cancellation);
    void hostReply(quint64 job, quint64 generation, quint64 cancellation, ScriptResult result);
    void releaseCallback(const QString &id);
    void reset(quint64 generation);
    void cancel();
    void cancelJob(quint64 jobId);
    void shutdown();

  signals:
    void jobFinished(quint64 id, lua_runtime::ScriptResult result, quint64 retainedBytes);
    void logReady(quint64 id, QString message);
    void hostRequested(quint64 id, quint64 generation, quint64 cancellation, QString method,
                       QVariantList arguments, QVariantMap context);
    void didReset(quint64 generation);

  private:
    friend struct ScriptWorkerTestAccess;
    struct HostRequest {
        QString method;
        QVariantList arguments;
    };
    struct ActiveJob {
        ScriptJob job;
        lua_State *coroutine = nullptr;
        int reference = -2;
        lua_State *hostCoroutine = nullptr;
        int hostCoroutineReference = -2;
        int logMessages = 0;
        bool awaitingHost = false;
        qint64 deadlineMs = 0; // Of the host call; none if 0.
        qint64 executionDeadlineMs = 0; // Optional per-job deadline; none if 0.
        bool aborted = false;
        bool abortCancelled = false;
        QString abortReason;
        ScriptResult reply;
        HostRequest pendingRequest;
    };

    RuntimeLimits limits_;
    std::shared_ptr<SharedStatistics> statistics_;
    QQueue<ScriptJob> queue_;
    std::deque<std::unique_ptr<ActiveJob>> resumable_;
    std::map<quint64, std::unique_ptr<ActiveJob>> suspended_; // By job, so that all end in order.
    std::unique_ptr<ActiveJob> active_;
    lua_State *state_ = nullptr;
    QHash<QString, int> callbacks_;
    quint64 nextCallback_ = 0;
    quint64 stateGeneration_ = 0;
    QTimer hostDeadline_;
    bool cleanup_ = false;
    bool shutdown_ = false;
    bool pumpQueued_ = false;
    QString initializationError_;
    QSet<lua_State *> executingUserHooks_;

    static ScriptWorker *self(lua_State *state);
    static void *allocate(void *user, void *pointer, size_t oldSize, size_t newSize);
    static void hook(lua_State *state, lua_Debug *debug);
    static void restoreRuntimeHook(lua_State *state, int userMask, int userCount);
    static int initialize(lua_State *state);
    static int prepare(lua_State *state);
    static int hostCall(lua_State *state);
    static int hostContinuation(lua_State *state, int status, lua_KContext context);
    static int createCallback(lua_State *state);
    static int releaseRetainedCallback(lua_State *state);
    static int print(lua_State *state);
    static int checkStop(lua_State *state);
    static int setUserHook(lua_State *state);
    static int getUserHook(lua_State *state);

    bool ensureState();
    void closeState();
    void schedulePump();
    void pump();
    void resume(int arguments);
    void updateHostDeadline();
    void expireHostDeadlines();
    std::unique_ptr<ActiveJob> takeSuspended(quint64 job);
    void finish(ScriptResult result);
    void finishJob(std::unique_ptr<ActiveJob> job, ScriptResult result);
    void deliver(const ScriptJob &job, ScriptResult result);
    void finishQueued(const ScriptJob &job, const QString &error);
    void disposeCoroutine(ActiveJob &job);
    bool stale(const ScriptJob &job) const;
    bool checkCurrentStop();
    void setAbort(QString message, bool perJobCancel = false);
    QString stackError(lua_State *state, int status) const;
};

} // namespace lua_runtime::detail
