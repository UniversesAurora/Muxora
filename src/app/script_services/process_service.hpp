#pragma once

#include <lua_runtime/script_runtime.hpp>
#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QStringList>

class QTimer;

namespace muxora {

struct ProgramRequest {
    QString program;
    QStringList arguments;
    QString workingDirectory;
    int timeoutMs = 0; // Only of app.run.
};

// Shared validation for detached app.launch and awaited app.run calls.
[[nodiscard]] QString parseProgramRequest(const QVariantList &args, bool allowTimeout, int maximumTimeoutMs,
                                          ProgramRequest &request);

class ProcessService final : public QObject {
    Q_OBJECT
  public:
    static constexpr int maximumRunningProcesses = 8;
    static constexpr qint64 maximumOutputBytes = 16 * 1024 * 1024;
    static constexpr int defaultTimeoutMs = 30'000;

    explicit ProcessService(QObject *parent = nullptr);
    ~ProcessService() override;

    void setRuntime(lua_runtime::ScriptRuntime *runtime);
    lua_runtime::ScriptResult invoke(const QVariantList &args);
    void cancel(quint64 jobId);
    void stop();
    [[nodiscard]] int runningCount() const { return int(processes_.size()); }

  private:
    struct ActiveProcess {
        QProcess *process = nullptr;
        QTimer *timer = nullptr;
        QByteArray standardOutput;
        QByteArray standardError;
    };

    bool readChannel(quint64 jobId, QProcess::ProcessChannel channel);
    void finishProcess(quint64 jobId, int exitCode, QProcess::ExitStatus exitStatus);
    void failProcess(quint64 jobId, QString message);
    void disposeProcess(ActiveProcess &active, bool immediateDelete = false);

    QPointer<lua_runtime::ScriptRuntime> runtime_;
    QMetaObject::Connection cancelledConnection_;
    QHash<quint64, ActiveProcess> processes_;
};

} // namespace muxora
