#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <memory>

namespace lua_runtime {

// The runtime's own diagnostics use the LuaRuntime translation context. This
// is the Qt resource prefix of its catalog: prefix + "_en.qm" and prefix +
// "_zh_CN.qm". Hosts load it with their other catalogs, for example through
// window_system::TranslationManager::addCatalog(); without it they get the
// English source text.
[[nodiscard]] QString translationCatalog();

struct ScriptResult {
    enum class ReplyMode {
        Immediate,
        Deferred,
        Interactive,
    };

    bool ok = false;
    QVariantList values;
    QString error;
    ReplyMode mode = ReplyMode::Immediate;
    bool cancelled = false;

    [[nodiscard]] static ScriptResult deferred() {
        return {false, {}, {}, ReplyMode::Deferred};
    }
    [[nodiscard]] static ScriptResult interactive() {
        return {false, {}, {}, ReplyMode::Interactive};
    }
};

struct RuntimeLimits {
    int hostReplyTimeoutMs = 30'000;
    int maximumPendingJobs = 128;
    int maximumSuspendedJobs = 64;
    int maximumCallbacks = 1'000'000;
    int maximumSourceBytes = 64 * 1024 * 1024;
    quint64 maximumQueuedBytes = 256 * 1024 * 1024;
    int maximumValueNodes = 1'000'000;
    int maximumValueDepth = 32;
    int maximumStringBytes = 64 * 1024 * 1024;
    int maximumLogMessagesPerJob = 128;
    int maximumLogMessageBytes = 16 * 1024;
};

// All operations except statistics are called on this object's owning thread.
// The worker thread and interpreter start on the first execute(), invoke() or
// reset(), and releaseIfIdle() stops them once no work or callbacks remain.
// Host handlers run on this object's thread; no QObject or raw application
// pointer is exposed to Lua. Each accepted job runs in its own coroutine on
// one Lua state and has one finished() signal. While a job awaits a deferred
// or interactive host reply, other jobs continue to run; execution order is
// deterministic: resumable jobs run before newly queued jobs, and jobs of the
// same kind run in arrival order.
class ScriptRuntime final : public QObject {
    Q_OBJECT
  public:
    using HostHandler = std::function<ScriptResult(QString, QVariantList, QVariantMap)>;

    explicit ScriptRuntime(QObject *parent = nullptr);
    explicit ScriptRuntime(const RuntimeLimits &limits, QObject *parent = nullptr);
    ~ScriptRuntime() override;
    ScriptRuntime(const ScriptRuntime &) = delete;
    ScriptRuntime &operator=(const ScriptRuntime &) = delete;

    void setHostHandler(HostHandler handler);
    // Nonzero only while HostHandler runs. Handlers returning ScriptResult::deferred()
    // or ScriptResult::interactive() pass this job ID to reply() later; interactive
    // calls do not expire after hostReplyTimeoutMs.
    [[nodiscard]] quint64 currentHostJob() const;
    bool reply(quint64 jobId, ScriptResult result);
    // A nonzero ID receives one asynchronous result, including validation or
    // capacity errors. If rejection replies are also full, returns 0 without
    // accepting the request or posting finished(). Callers must handle 0.
    // Lua chunks are text-only; successful return values use JSON-like data.
    quint64 execute(const QString &source, const QString &name = {}, QVariantMap context = {});
    // _callback(function) retains the function until releaseCallback()/reset().
    // Invocations pass the context as argument 1 and the event as argument 2.
    // A positive timeoutMs aborts this job alone via the VM hook once elapsed.
    quint64 invoke(QString callbackId, QVariantMap context = {}, QVariant event = {}, int timeoutMs = 0);
    // Cooperatively cancels one running, queued or suspended job without affecting others.
    void cancelJob(quint64 jobId);
    void releaseCallback(QString callbackId);
    // Reset cancels outstanding jobs, invalidates callback IDs, and drops the
    // complete VM. Hosts may execute their bootstrap after resetFinished().
    void reset();
    // Cooperatively stop existing jobs. A blocking standard-library C call
    // cannot observe this request until it returns; later jobs remain usable.
    void cancelAll();
    [[nodiscard]] bool isLoaded() const;
    // Stops the worker thread and frees the interpreter when no queued or
    // suspended jobs, pending resets or retained callbacks exist.
    void releaseIfIdle();

    // True only while executing Lua or a synchronous standard-library call,
    // not while awaiting a host reply. These accessors are thread-safe.
    [[nodiscard]] bool isRunning() const;
    [[nodiscard]] bool isLongRunning() const;

    [[nodiscard]] quint64 memoryBytes() const;
    [[nodiscard]] quint64 peakMemoryBytes() const;
    [[nodiscard]] int pendingJobs() const;
    [[nodiscard]] int suspendedJobs() const;
    [[nodiscard]] int pendingRejections() const;
    [[nodiscard]] int retainedCallbacks() const;
    [[nodiscard]] RuntimeLimits limits() const;
    bool measureValue(const QVariant &value, quint64 &retainedBytes, QString &error) const;

  signals:
    void finished(quint64 jobId, lua_runtime::ScriptResult result);
    // Emitted when a deferred or interactive host call ends via cancelAll(),
    // reset() or timeout, so waiting host UI can close.
    void hostCallCancelled(quint64 jobId);
    void logMessage(quint64 jobId, QString message);
    void resetFinished();
    void runningChanged(bool running);
    // A continuous execution lasting two seconds, with no automatic stop.
    void longRunningChanged(bool running);
    // Reset is still pending after two seconds in a blocking C call. The
    // original resetFinished() is emitted once the call actually returns.
    void resetBlocked();

  private:
    struct Private;
    std::unique_ptr<Private> d;
};

} // namespace lua_runtime

Q_DECLARE_METATYPE(lua_runtime::ScriptResult)
