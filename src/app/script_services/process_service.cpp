#include "process_service.hpp"

#include "service_arguments.hpp"
#include "common/system_encoding.hpp"
#include <QCoreApplication>
#include <QStringDecoder>
#include <QTimer>

namespace muxora {
namespace {

lua_runtime::ScriptResult failure(QString message) { return {false, {}, std::move(message)}; }

QString decodeProcessOutput(const QByteArray &bytes) {
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text = decoder(bytes);
    if (!decoder.hasError())
        return text;
#ifdef Q_OS_WIN
    return fromSystemEncoding(bytes);
#else
    return QString::fromLocal8Bit(bytes);
#endif
}

} // namespace

QString parseProgramRequest(const QVariantList &args, bool allowTimeout, int maximumTimeoutMs,
                            ProgramRequest &request) {
    const bool descriptor = args.value(0).metaType().id() == QMetaType::QVariantMap;
    const QVariantMap options = descriptor ? args[0].toMap() : QVariantMap{};
    if (descriptor) {
        for (auto it = options.cbegin(); it != options.cend(); ++it) {
            const QString &key = it.key();
            const bool known = key == QStringLiteral("program") || key == QStringLiteral("args") ||
                               key == QStringLiteral("cwd") ||
                               (allowTimeout && key == QStringLiteral("timeout_ms"));
            if (!known)
                return QCoreApplication::translate("Muxora", "Unsupported program option: %1.").arg(key);
        }
    }
    const QVariant programValue = descriptor ? options.value(QStringLiteral("program")) : args.value(0);
    QVariant argumentsValue = descriptor ? options.value(QStringLiteral("args"), QVariantList{})
                                         : args.value(1, QVariantList{});
    const QVariant directoryValue = options.value(QStringLiteral("cwd"), QString());
    if (programValue.metaType().id() != QMetaType::QString || programValue.toString().trimmed().isEmpty() ||
        programValue.toString().size() > 32768 || programValue.toString().contains(QChar::Null) ||
        directoryValue.metaType().id() != QMetaType::QString ||
        directoryValue.toString().contains(QChar::Null))
        return QCoreApplication::translate("Muxora", "Launching a program requires valid program and cwd strings.");
    if (argumentsValue.metaType().id() == QMetaType::QVariantMap && argumentsValue.toMap().isEmpty())
        argumentsValue = QVariantList{};
    if (argumentsValue.metaType().id() != QMetaType::QVariantList &&
        argumentsValue.metaType().id() != QMetaType::QStringList)
        return QCoreApplication::translate("Muxora", "Program args must be an array of strings.");
    QStringList arguments;
    qsizetype bytes = 0;
    for (const auto &argument : argumentsValue.toList()) {
        if (argument.metaType().id() != QMetaType::QString || argument.toString().contains(QChar::Null))
            return QCoreApplication::translate("Muxora", "Program args must be an array of strings.");
        arguments.append(argument.toString());
        bytes += argument.toString().size();
    }
    if (arguments.size() > 128 || bytes > 32768)
        return QCoreApplication::translate("Muxora", "Program arguments exceed the count or length limit.");

    if (allowTimeout) {
        request.timeoutMs = qMin(ProcessService::defaultTimeoutMs, maximumTimeoutMs);
        if (const QVariant value = options.value(QStringLiteral("timeout_ms")); value.isValid()) {
            const auto timeout = readTimeoutMs(value, maximumTimeoutMs);
            if (!timeout)
                return QCoreApplication::translate("Muxora", "Program timeout_ms must be between 1 and %1.")
                    .arg(maximumTimeoutMs);
            request.timeoutMs = *timeout;
        }
    }

    request.program = programValue.toString();
    request.arguments = std::move(arguments);
    request.workingDirectory = directoryValue.toString();
    return {};
}

ProcessService::ProcessService(QObject *parent) : QObject(parent) {}

ProcessService::~ProcessService() {
    auto activeProcesses = std::exchange(processes_, {});
    for (auto it = activeProcesses.begin(); it != activeProcesses.end(); ++it)
        disposeProcess(it.value(), true);
}

void ProcessService::setRuntime(lua_runtime::ScriptRuntime *runtime) {
    if (runtime_ == runtime)
        return;
    disconnect(cancelledConnection_);
    stop();
    runtime_ = runtime;
    if (runtime_)
        cancelledConnection_ =
            connect(runtime_, &lua_runtime::ScriptRuntime::hostCallCancelled, this, &ProcessService::cancel);
}

void ProcessService::disposeProcess(ActiveProcess &active, bool immediateDelete) {
    if (active.timer) {
        active.timer->stop();
        if (immediateDelete)
            delete active.timer;
        else
            active.timer->deleteLater();
        active.timer = nullptr;
    }
    if (active.process) {
        disconnect(active.process, nullptr, this, nullptr);
        if (active.process->state() != QProcess::NotRunning) {
            active.process->kill();
            active.process->waitForFinished(1000);
        }
        if (immediateDelete)
            delete active.process;
        else
            active.process->deleteLater();
        active.process = nullptr;
    }
}

lua_runtime::ScriptResult ProcessService::invoke(const QVariantList &args) {
    if (!runtime_ || runtime_->currentHostJob() == 0)
        return failure(QCoreApplication::translate("Muxora", "Running a program requires an active Lua task."));
    ProgramRequest request;
    if (const QString error =
            parseProgramRequest(args, true, runtime_->limits().hostReplyTimeoutMs, request);
        !error.isEmpty())
        return failure(error);
    if (processes_.size() >= maximumRunningProcesses)
        return failure(QCoreApplication::translate("Muxora", "At most 8 external programs may run at once."));

    const quint64 jobId = runtime_->currentHostJob();
    auto *process = new QProcess(this);
    process->setProgram(request.program);
    process->setArguments(request.arguments);
    if (!request.workingDirectory.isEmpty())
        process->setWorkingDirectory(request.workingDirectory);
    process->setStandardInputFile(QProcess::nullDevice());

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    processes_.insert(jobId, ActiveProcess{process, timer, {}, {}});

    connect(process, &QProcess::readyReadStandardOutput, this,
            [this, jobId] { readChannel(jobId, QProcess::StandardOutput); });
    connect(process, &QProcess::readyReadStandardError, this,
            [this, jobId] { readChannel(jobId, QProcess::StandardError); });
    connect(process, &QProcess::finished, this,
            [this, jobId](int exitCode, QProcess::ExitStatus exitStatus) {
                finishProcess(jobId, exitCode, exitStatus);
            });
    connect(timer, &QTimer::timeout, this, [this, jobId] {
        failProcess(jobId, QCoreApplication::translate("Muxora", "Program execution timed out."));
    });
    timer->start(request.timeoutMs);
    process->start(QIODevice::ReadOnly);
    // Some systems tell right away that it could not start, and others later.
    if (process->error() == QProcess::FailedToStart) {
        const QString message = process->errorString();
        cancel(jobId);
        return failure(message);
    }
    connect(process, &QProcess::errorOccurred, this, [this, jobId, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            failProcess(jobId, process->errorString());
    });
    return lua_runtime::ScriptResult::deferred();
}

bool ProcessService::readChannel(quint64 jobId, QProcess::ProcessChannel channel) {
    const auto found = processes_.find(jobId);
    if (found == processes_.end() || !found->process)
        return false;
    found->process->setReadChannel(channel);
    QByteArray &target =
        channel == QProcess::StandardOutput ? found->standardOutput : found->standardError;
    while (found->process->bytesAvailable() > 0) {
        const qint64 combined = found->standardOutput.size() + found->standardError.size();
        const qint64 limit = maximumOutputBytes + 1 - combined;
        const QByteArray chunk = found->process->read(qMax<qint64>(1, limit));
        if (chunk.isEmpty())
            break;
        target.append(chunk);
        if (found->standardOutput.size() + found->standardError.size() > maximumOutputBytes) {
            failProcess(jobId, QCoreApplication::translate("Muxora", "Program output exceeds the 16 MiB limit."));
            return false;
        }
    }
    return true;
}

void ProcessService::finishProcess(quint64 jobId, int exitCode, QProcess::ExitStatus exitStatus) {
    if (!readChannel(jobId, QProcess::StandardOutput) || !readChannel(jobId, QProcess::StandardError))
        return;
    const auto found = processes_.find(jobId);
    if (found == processes_.end())
        return;
    ActiveProcess active = processes_.take(jobId);
    disposeProcess(active);
    if (!runtime_)
        return;
    QVariantMap result{
        {QStringLiteral("ok"), exitStatus == QProcess::NormalExit && exitCode == 0},
        {QStringLiteral("exit_code"), exitCode},
        {QStringLiteral("stdout"), decodeProcessOutput(active.standardOutput)},
        {QStringLiteral("stderr"), decodeProcessOutput(active.standardError)},
    };
    runtime_->reply(jobId, {true, {std::move(result)}, {}});
}

void ProcessService::failProcess(quint64 jobId, QString message) {
    const auto found = processes_.find(jobId);
    if (found == processes_.end())
        return;
    ActiveProcess active = processes_.take(jobId);
    disposeProcess(active);
    if (runtime_)
        runtime_->reply(jobId, failure(std::move(message)));
}

void ProcessService::cancel(quint64 jobId) {
    const auto found = processes_.find(jobId);
    if (found == processes_.end())
        return;
    ActiveProcess active = processes_.take(jobId);
    disposeProcess(active);
}

void ProcessService::stop() {
    auto activeProcesses = std::exchange(processes_, {});
    for (auto it = activeProcesses.begin(); it != activeProcesses.end(); ++it)
        disposeProcess(it.value());
}

} // namespace muxora
