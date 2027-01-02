// SPDX-License-Identifier: MIT
#include "script_services.hpp"
#include "beep.hpp"
#include "script_services/clipboard_service.hpp"
#include "script_services/files_service.hpp"
#include "script_services/http_service.hpp"
#include "script_services/process_service.hpp"
#include "script_services/sessions_api.hpp"
#include "script_services/sftp_api.hpp"
#include "script_services/storage_service.hpp"
#include "script_services/terminal_api.hpp"
#include <window_system/window_manager.hpp>
#include <QCoreApplication>
#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QThread>
#include <atomic>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <mmsystem.h>
#endif

namespace muxora {
namespace {
using Reply = lua_runtime::ScriptResult;
Reply failure(QString message) { return {false, {}, std::move(message)}; }
Reply success(QVariant value = true) { return {true, {std::move(value)}, {}}; }

constexpr int maximumLaunches = 8;
constexpr int maximumText = 8192;

class DetachedLauncher final : public QObject {
    Q_OBJECT
  public:
    explicit DetachedLauncher(std::shared_ptr<std::atomic<quint64>> generation)
        : generation_(std::move(generation)) {}
  public slots:
    void launch(quint64 id, quint64 generation, const QString& program, const QStringList& arguments, const QString& directory) {
        if (generation_->load() != generation)
            return;
        // QProcess is only a launch descriptor here. startDetached transfers
        // process ownership to the OS, and output cannot fill an unread pipe.
        QProcess process;
        process.setProgram(program);
        process.setArguments(arguments);
        process.setWorkingDirectory(directory);
        process.setStandardInputFile(QProcess::nullDevice());
        process.setStandardOutputFile(QProcess::nullDevice());
        process.setStandardErrorFile(QProcess::nullDevice());
        qint64 pid = 0;
        const bool ok = process.startDetached(&pid);
        emit completed(id, generation, ok ? pid : 0, ok ? QString() : process.errorString());
    }
  signals:
    void completed(quint64 id, quint64 generation, qint64 pid, QString error);

  private:
    std::shared_ptr<std::atomic<quint64>> generation_;
};

} // namespace

struct AppScriptServices::Private {
    QPointer<window_system::WindowManager> manager;
    QPointer<lua_runtime::ScriptRuntime> runtime;
    ShowNotification notify;
    StorageService storage;
    FilesService files;
    HttpService http;
    ProcessService processes;
    QSet<quint64> pending;
    quint64 nextLaunch = 0;
    std::shared_ptr<std::atomic<quint64>> generation = std::make_shared<std::atomic<quint64>>(1);
    QThread *thread = nullptr;
    DetachedLauncher *launcher = nullptr;
    std::unique_ptr<TerminalApi> terminal;
    std::unique_ptr<SessionsApi> sessions;
    std::unique_ptr<SftpApi> sftp;
};

AppScriptServices::AppScriptServices(window_system::WindowManager *manager, ShowNotification notify, QObject *parent)
    : QObject(parent), d(std::make_unique<Private>()) {
    d->manager = manager;
    d->notify = std::move(notify);
    connect(&d->storage, &StorageService::saveFailed, this, &AppScriptServices::scriptError);
    connect(&d->files, &FilesService::scriptError, this, &AppScriptServices::scriptError);
    d->terminal = std::make_unique<TerminalApi>(*manager);
    connect(d->terminal.get(), &TerminalApi::scriptError, this, &AppScriptServices::scriptError);
    d->sessions = std::make_unique<SessionsApi>(*manager);
    connect(d->sessions.get(), &SessionsApi::eventPublished, this, &AppScriptServices::eventPublished);
    d->sftp = std::make_unique<SftpApi>(*manager);
    connect(d->sftp.get(), &SftpApi::eventPublished, this, &AppScriptServices::eventPublished);
}

AppScriptServices::~AppScriptServices() {
    reset();
    if (d->thread) {
        disconnect(d->launcher, nullptr, this, nullptr);
        d->thread->quit();
        // Wait only for an in-flight CreateProcess/posix_spawn call, never for
        // the launched application's lifetime. No user program is killed.
        d->thread->wait();
    }
}

void AppScriptServices::attach(lua_runtime::ScriptRuntime *runtime, QString userDirectory) {
    d->runtime = runtime;
    d->storage.setUserDirectory(std::move(userDirectory));
    d->files.setRuntime(runtime);
    d->http.setRuntime(runtime);
    d->processes.setRuntime(runtime);
    d->terminal->setRuntime(runtime);
    d->sessions->setRuntime(runtime);
    d->sftp->setRuntime(runtime);
}

void AppScriptServices::stop() {
    d->storage.flush();
    d->files.stop();
    d->http.stop();
    d->processes.stop();
    d->terminal->stop();
    d->sessions->stop();
    d->sftp->stop();
}

void AppScriptServices::setWorkspace(window_system::QuickWorkspace *workspace) {
    d->terminal->setWorkspace(workspace);
    d->sessions->setWorkspace(workspace);
    d->sftp->setWorkspace(workspace);
}

void AppScriptServices::setCompletionSink(std::function<void(CommandCompletion::QueryExternal)> sink) {
    d->terminal->setCompletionSink(std::move(sink));
}

SessionsApi *AppScriptServices::sessions() const { return d->sessions.get(); }
SftpApi *AppScriptServices::sftp() const { return d->sftp.get(); }

void AppScriptServices::reset() {
    ++*d->generation;
    d->pending.clear();
    d->storage.reset();
    d->files.stop();
    d->http.reset();
    d->processes.stop();
    d->terminal->stop();
    d->sessions->reset();
    d->sftp->reset();
#ifdef Q_OS_WIN
    PlaySoundW(nullptr, nullptr, 0);
#endif
}
bool AppScriptServices::hasActiveOperations() const {
    return d->files.activeCount() > 0 || d->http.pendingCount() > 0 || d->processes.runningCount() > 0 ||
           d->terminal->activeCount() > 0 || d->sessions->activeCount() > 0 || d->sftp->activeCount() > 0;
}
int AppScriptServices::pendingLaunchCount() const { return d->pending.size(); }
int AppScriptServices::activeWatchCount() const { return d->files.activeCount(); }
int AppScriptServices::pendingHttpCount() const { return d->http.pendingCount(); }
int AppScriptServices::runningProcessCount() const { return d->processes.runningCount(); }

lua_runtime::ScriptResult AppScriptServices::invoke(const QString& method, QVariantList args, const QVariantMap& context) {
    if (!d->manager)
        return failure(QCoreApplication::translate("Muxora", "Script services have been closed."));
    if (method.startsWith(QStringLiteral("terminal.")))
        return d->terminal->invoke(method, std::move(args), context);
    if (method.startsWith(QStringLiteral("sessions.")) || method.startsWith(QStringLiteral("local_terminals.")))
        return d->sessions->invoke(method, std::move(args), context);
    if (method.startsWith(QStringLiteral("sftp.")))
        return d->sftp->invoke(method, std::move(args), context);
    if (method == QStringLiteral("app.exit")) {
        const auto window = QUuid(context.value(QStringLiteral("window")).toString());
        // The ordinary application command owns saving and close permission.
        // Lua's numeric exit status and close-state arguments are intentionally
        // ignored: a script must not bypass that application lifecycle.
        return success(d->manager->execute(QStringLiteral("application.exit"), {}, window));
    }
    if (method == QStringLiteral("ui.notify")) {
        const bool descriptor = args.value(0).metaType().id() == QMetaType::QVariantMap;
        const auto options = descriptor ? args[0].toMap() : QVariantMap{};
        const auto message = descriptor ? options.value(QStringLiteral("text")) : args.value(0);
        const auto title = options.value(QStringLiteral("title"), QStringLiteral("Muxora"));
        if (message.metaType().id() != QMetaType::QString || title.metaType().id() != QMetaType::QString ||
            message.toString().size() > maximumText || title.toString().size() > 256)
            return failure(QCoreApplication::translate(
                "Muxora", "Notifications require text; the message may contain up to 8192 characters and the title up to 256."));
        const auto source = QUuid(context.value(QStringLiteral("window")).toString());
        if (!d->notify({title.toString(), message.toString(), d->manager->context(source).window, {}}))
            return failure(QCoreApplication::translate("Muxora", "Could not show the system notification."));
        return success();
    }
    if (method == QStringLiteral("app.launch")) {
        ProgramRequest request;
        if (const QString error = parseProgramRequest(args, false, 0, request); !error.isEmpty())
            return failure(error);
        if (d->pending.size() >= maximumLaunches)
            return failure(QCoreApplication::translate("Muxora", "At most 8 program launch requests may be pending at once."));
        if (!d->thread) {
            d->thread = new QThread(this);
            d->thread->setObjectName(QStringLiteral("DetachedProgramLauncher"));
            d->launcher = new DetachedLauncher(d->generation);
            d->launcher->moveToThread(d->thread);
            connect(d->thread, &QThread::finished, d->launcher, &QObject::deleteLater);
            connect(this, &AppScriptServices::launchRequested, d->launcher, &DetachedLauncher::launch);
            connect(d->launcher, &DetachedLauncher::completed, this,
                    [this](quint64 id, quint64 generation, qint64 pid, const QString &error) {
                        if (generation != d->generation->load() || !d->pending.remove(id))
                            return;
                        const auto request = QStringLiteral("launch.%1").arg(id);
                        const QPointer<AppScriptServices> retained(this);
                        emit launchCompleted(request, pid, error);
                        if (!retained)
                            return;
                        emit eventPublished(QStringLiteral("app.launch.completed"),
                                            QVariantMap{{QStringLiteral("request"), request},
                                                        {QStringLiteral("pid"), pid},
                                                        {QStringLiteral("ok"), error.isEmpty()},
                                                        {QStringLiteral("error"), error}});
                    });
            d->thread->start();
        }
        const auto id = ++d->nextLaunch;
        d->pending.insert(id);
        emit launchRequested(id, d->generation->load(), request.program, request.arguments,
                             request.workingDirectory);
        return success(QStringLiteral("launch.%1").arg(id));
    }
    if (method == QStringLiteral("app.play_sound")) {
        if (args.isEmpty() || args[0].toString() == QStringLiteral("beep")) {
            beep();
            return success();
        }
        if (args[0].metaType().id() != QMetaType::QString)
            return failure(QCoreApplication::translate("Muxora", "Sound must be beep or the path to a local WAV file."));
        const auto file = QFileInfo(args[0].toString());
        if (!file.isFile() || file.suffix().compare(QStringLiteral("wav"), Qt::CaseInsensitive) ||
            file.size() > 16 * 1024 * 1024)
            return failure(
                QCoreApplication::translate("Muxora", "Sound must be a local WAV file no larger than 16 MiB."));
#ifdef Q_OS_WIN
        const auto path = file.absoluteFilePath().toStdWString();
        return PlaySoundW(path.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT)
                   ? success()
                   : failure(QCoreApplication::translate("Muxora", "Could not play the sound file."));
#else
        return failure(QCoreApplication::translate("Muxora", "Only the beep sound is supported on this platform."));
#endif
    }
    if (method.startsWith(QStringLiteral("storage.")))
        return d->storage.invoke(method, args);
    if (method.startsWith(QStringLiteral("clipboard.")))
        return invokeClipboardService(
            method, args, d->runtime ? d->runtime->limits().maximumStringBytes : lua_runtime::RuntimeLimits{}.maximumStringBytes);
    if (method.startsWith(QStringLiteral("files.")))
        return d->files.invoke(method, args, context);
    if (method.startsWith(QStringLiteral("http.")))
        return d->http.invoke(method, args);
    if (method == QStringLiteral("app.run"))
        return d->processes.invoke(args);
    return failure(QCoreApplication::translate("Muxora", "Unknown script service: %1").arg(method));
}
} // namespace muxora
#include "script_services.moc"
