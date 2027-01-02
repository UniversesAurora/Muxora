// SPDX-License-Identifier: MIT
#include <QCoreApplication>
#include "scripting_setup.hpp"
#include "common/save_file.hpp"
#include "script_services.hpp"
#include "script_services/sftp_api.hpp"
#include "user_preferences.hpp"
#include <window_system/window_manager.hpp>
#include <window_system_lua/script_host.hpp>
#include <QGuiApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>
#include <QTimer>
#include <QUrl>

namespace muxora {
namespace {

constexpr auto runningStatusId = "lua.running";
}

AppScriptingSetup::AppScriptingSetup(window_system::WindowManager *manager, UserPreferences &preferences,
                                     ShowNotification notify, QObject *parent)
    : QObject(parent), manager_(manager), preferences_(preferences),
      host_(new window_system_lua::ScriptHost(manager, this)),
      services_(new AppScriptServices(manager, std::move(notify), this)), saveTimer_(new QTimer(this)) {
    host_->setModuleDirectory(QDir(preferences_.directory()).filePath(QStringLiteral("lua")));
    services_->attach(host_->runtime(), preferences_.directory());
    const QPointer<AppScriptServices> services(services_);
    host_->setServiceHandler([services](const QString& method, QVariantList args, const QVariantMap& context) {
        return services
                   ? services->invoke(method, std::move(args), context)
                   : lua_runtime::ScriptResult{false, {}, QCoreApplication::translate("Muxora", "Application services were closed")};
    });
    connect(services_, &AppScriptServices::eventPublished, host_,
            [this](const QString &name, const QVariant &payload, const QVariantMap &context) {
                host_->publishEvent(name, payload, context);
            });
    connect(services_, &AppScriptServices::scriptError, this, &AppScriptingSetup::report);
    connect(host_, &window_system_lua::ScriptHost::scriptError, this, &AppScriptingSetup::report);
    connect(host_, &window_system_lua::ScriptHost::logMessage, this,
            [](const QString &message) { qInfo().noquote() << "Lua:" << message; });
    connect(host_->runtime(), &lua_runtime::ScriptRuntime::longRunningChanged, this,
            [this](bool running) {
                if (!manager_ || shuttingDown_)
                    return;
                manager_->setStatusItemText(QString::fromLatin1(runningStatusId),
                    running ? QCoreApplication::translate("Muxora", "Lua script running") : QString(),
                    QCoreApplication::translate("Muxora", "Click to stop running Lua scripts"));
                manager_->commandsChanged();
            });
    connect(host_->runtime(), &lua_runtime::ScriptRuntime::runningChanged, this, [this] {
        if (manager_ && !shuttingDown_)
            manager_->commandsChanged();
    });
    connect(host_->runtime(), &lua_runtime::ScriptRuntime::resetBlocked, this, [this] {
        report(QCoreApplication::translate("Muxora", "The script is still running. A stop has been requested."));
    });
    connect(host_, &window_system_lua::ScriptHost::initialized, this, &AppScriptingSetup::finishLoading);
    connect(host_, &window_system_lua::ScriptHost::subscribed, this, [this](const QString &event) {
        if (event == sftpProgressEvent)
            services_->sftp()->publishProgress();
    });
    saveTimer_->setSingleShot(true);
    saveTimer_->setInterval(300);
    connect(saveTimer_, &QTimer::timeout, this, [this] { flushKeybindings(); });
    connect(&keybindingsFile_, &WatchedFiles::changed, this, &AppScriptingSetup::reloadChangedKeybindings);
    if (manager_) {
        manager_->registerStatusItem({QString::fromLatin1(runningStatusId), {},
            QCoreApplication::translate("Muxora", "Click to stop running Lua scripts"),
            QStringLiteral("lua.stop")});
        const QPointer<AppScriptingSetup> self(this);
        const auto available = [self](const window_system::CommandContext &) {
            return self && !self->shuttingDown_;
        };
        manager_->commands().addMenu({{QStringLiteral("file"), QStringLiteral("lua")}, QStringLiteral("Lua"), 65});
        manager_->commands().add({.id = QStringLiteral("lua.run"),
                                  .title = QCoreApplication::translate("Muxora", "Run Lua script…"),
                                  .category = QStringLiteral("tools"),
                                  .enabled = [self](const window_system::CommandContext &) {
                                      return self && !self->loading_ &&
                                             !self->shuttingDown_;
                                  },
                                  .execute = [self](const window_system::CommandContext &context) {
                                      return self && self->runCommand(context);
                                  },
                                  .menuPath = {QStringLiteral("file"), QStringLiteral("lua")},
                                  .menuOrder = 10,
                                  .arguments = {{QStringLiteral("code"), window_system::CommandArgument::Type::Text,
                                                 QCoreApplication::translate("Muxora", "Lua source code to run; cannot be combined with file.")},
                                                {QStringLiteral("file"), window_system::CommandArgument::Type::Text,
                                                 QCoreApplication::translate("Muxora", "Path to a UTF-8 Lua script file; cannot be combined with code.")}}});
        manager_->commands().add(
            {QStringLiteral("lua.stop"),
             QCoreApplication::translate("Muxora", "Stop Lua scripts"),
             QStringLiteral("tools"),
             {},
             [self](const window_system::CommandContext &) {
                 return self && !self->shuttingDown_ &&
                        (self->host_->runtime()->isRunning() ||
                         self->host_->runtime()->suspendedJobs() > 0 ||
                         self->services_->hasActiveOperations());
             },
             [self](const window_system::CommandContext &) {
                 if (!self || self->shuttingDown_)
                     return false;
                 self->host_->runtime()->cancelAll();
                 self->services_->stop();
                 self->host_->endSubscriptions(sftpProgressEvent);
                 if (self->manager_)
                     self->manager_->commandsChanged();
                 return true;
             },
             {QStringLiteral("file"), QStringLiteral("lua")},
             15});
        manager_->commands().add(
            {QStringLiteral("lua.reload"),
             QCoreApplication::translate("Muxora", "Reload Lua configuration"),
             QStringLiteral("tools"),
             {},
             available,
             [self](const window_system::CommandContext &) { return self && self->reload(); },
             {QStringLiteral("file"), QStringLiteral("lua")},
             20});
        manager_->commands().add(
            {QStringLiteral("lua.openConfig"),
             QCoreApplication::translate("Muxora", "Open Lua configuration"),
             QStringLiteral("tools"),
             {},
             available,
             [self](const window_system::CommandContext &) {
                 if (!self || !self->createConfigurationFile())
                     return false;
                 if (QDesktopServices::openUrl(QUrl::fromLocalFile(self->configurationFilePath())))
                     return true;
                 self->report(QCoreApplication::translate("Muxora", "Could not open the Lua configuration file."));
                 return false;
             },
             {QStringLiteral("file"), QStringLiteral("lua")},
             30});
        // The shortcuts page offers it, too.
        manager_->commands().add(
            {QStringLiteral("preferences.openKeybindingsFile"),
             QCoreApplication::translate("Muxora", "Open keyboard shortcuts (JSON)"),
             QStringLiteral("tools"),
             {},
             {},
             [self](const window_system::CommandContext &) { return self && self->openKeybindingsFile(); }});
        connect(manager_, &window_system::WindowManager::commandsChanged, this,
                &AppScriptingSetup::stageBindings);
    }
    connect(qApp, &QCoreApplication::aboutToQuit, this, &AppScriptingSetup::shutdown);
}

AppScriptingSetup::~AppScriptingSetup() {
    shutdown();
    host_->setServiceHandler({});
    delete host_;
    host_ = nullptr;
}

void AppScriptingSetup::setWorkspace(window_system::QuickWorkspace *workspace) {
    services_->setWorkspace(workspace);
}

void AppScriptingSetup::setCompletionSink(std::function<void(CommandCompletion::QueryExternal)> sink) {
    services_->setCompletionSink(std::move(sink));
}

SessionsApi *AppScriptingSetup::sessions() const { return services_->sessions(); }
SftpApi *AppScriptingSetup::sftp() const { return services_->sftp(); }

void AppScriptingSetup::start() {
    if (started_)
        return;
    started_ = true;
    // Many commands get their bindings only after they were added.
    if (manager_)
        manager_->commands().captureDefaultBindings();
    reload();
}

bool AppScriptingSetup::reload() {
    if (!manager_ || shuttingDown_)
        return false;
    if (loading_) {
        if (host_->runtime()->isRunning()) {
            host_->runtime()->cancelAll();
            report(QCoreApplication::translate("Muxora", "The script is still running. A stop has been requested."));
        }
        return false;
    }
    if (started_ && !flushKeybindings())
        return false;
    saveTimer_->stop();
    loading_ = true;
    if (!manager_->commands().restoreDefaultBindings()) {
        loading_ = false;
        report(QCoreApplication::translate("Muxora", "Could not restore the default keybindings before loading scripts."));
        return false;
    }
    services_->reset();
    initializationError_.clear();
    const auto path = configurationFilePath();
    if (QFileInfo::exists(path)) {
        syncTypeDeclarations();
        QString source;
        readScript(path, source, initializationError_);
        host_->initialize(source, QStringLiteral("@") + path);
    } else { // Lua is loaded when something is to run.
        host_->unload();
        QMetaObject::invokeMethod(this, [this] { finishLoading(true, {}); }, Qt::QueuedConnection);
    }
    return true;
}

void AppScriptingSetup::finishLoading(bool ok, const QString &error) {
    if (shuttingDown_ || !manager_)
        return;
    if (!ok)
        services_->reset();
    manager_->commands().captureDefaultBindings();
    if (!preferences_.loadKeybindings(manager_->commands()))
        report(preferences_.diagnostic());
    keybindingsFile_.watch({preferences_.keybindingsPath()});
    loading_ = false;
    const auto diagnostic = initializationError_.isEmpty() ? error : initializationError_;
    if (!diagnostic.isEmpty())
        report(QCoreApplication::translate("Muxora", "Failed to load Lua configuration: %1").arg(diagnostic));
    manager_->commandsChanged();
    emit initialized(ok && initializationError_.isEmpty(), diagnostic);
}

QString AppScriptingSetup::configurationFilePath() const {
    return QDir(preferences_.directory()).filePath(QStringLiteral("init.lua"));
}

void AppScriptingSetup::syncTypeDeclarations() {
    const auto path = QDir(preferences_.directory()).filePath(QStringLiteral("types/muxora.d.lua"));
    const auto declarations = window_system_lua::luaTypeDeclarations();
    {
        QFile existing(path);
        if (existing.open(QIODevice::ReadOnly) && existing.readAll() == declarations)
            return;
    }
    if (const auto error = saveFile(path, declarations); !error.isEmpty())
        report(error);
}

bool AppScriptingSetup::readScript(QString path, QString &source, QString &error) const {
    if (QDir::isRelativePath(path))
        path = QDir(preferences_.directory()).filePath(path);
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return false;
    }
    const auto maximumScriptBytes = host_->runtime()->limits().maximumSourceBytes;
    const auto bytes = file.read(qint64(maximumScriptBytes) + 1);
    if (bytes.size() > maximumScriptBytes) {
        error = QCoreApplication::translate("Muxora", "Lua script exceeds the %1 MiB transport limit.")
                    .arg(maximumScriptBytes / (1024 * 1024));
        return false;
    }
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    source = decoder(bytes);
    if (decoder.hasError()) {
        source.clear();
        error = QCoreApplication::translate("Muxora", "Lua scripts must use UTF-8 encoding.");
        return false;
    }
    return true;
}

bool AppScriptingSetup::runCommand(const window_system::CommandContext &context) {
    if (!manager_ || loading_)
        return false;
    const auto &args = context.args;
    if (args.contains(QStringLiteral("code")) || args.contains(QStringLiteral("file"))) {
        if (args.contains(QStringLiteral("code")) && args.contains(QStringLiteral("file"))) {
            report(QCoreApplication::translate("Muxora", "Provide either code or file when running a script, not both."));
            return false;
        }
        QString source = args.value(QStringLiteral("code")).toString();
        QString name = QStringLiteral("@user-command");
        if (args.contains(QStringLiteral("file"))) {
            const QString file = args.value(QStringLiteral("file")).toString();
            QString error;
            if (!readScript(file, source, error)) {
                report(error);
                return false;
            }
            name = QStringLiteral("@") + file;
        }
        return host_->run(source, name, context) != 0;
    }
    if (input_ && manager_->raiseDialog(input_))
        return true;
    window_system::DialogRequest request;
    request.name = QStringLiteral("LuaScriptInput");
    request.title = QCoreApplication::translate("Muxora", "Run Lua script");
    request.fields = {{QStringLiteral("source"), QCoreApplication::translate("Muxora", "Enter Lua script:"),
                       window_system::DialogField::Kind::Lines, QString()}};
    request.acceptText = QCoreApplication::translate("Muxora", "Run");
    request.cancelText = QCoreApplication::translate("Muxora", "Cancel");
    request.minimumSize = QSize(640, 360);
    const QPointer<AppScriptingSetup> self(this);
    request.accepted = [self, context](const QVariantMap &values) {
        if (self && self->host_ && !self->shuttingDown_)
            self->host_->run(values.value(QStringLiteral("source")).toString(), QStringLiteral("@interactive"), context);
    };
    input_ = manager_->openDialog(context.window, std::move(request));
    return input_ != 0;
}

void AppScriptingSetup::stageBindings() {
    if (!started_ || loading_ || shuttingDown_ || !manager_)
        return;
    if (!preferences_.stageKeybindings(manager_->commands()))
        return;
    if (preferences_.hasPendingKeybindingChanges())
        saveTimer_->start();
    else
        saveTimer_->stop();
}

// What is in the file wins over an edit that is not saved yet.
void AppScriptingSetup::reloadChangedKeybindings() {
    keybindingsFile_.watch({preferences_.keybindingsPath()});
    if (loading_ || shuttingDown_ || !manager_ || !preferences_.keybindingsFileChanged())
        return;
    saveTimer_->stop();
    loading_ = true;
    if (!preferences_.loadKeybindings(manager_->commands()))
        report(preferences_.diagnostic());
    loading_ = false;
}

bool AppScriptingSetup::flushKeybindings() {
    saveTimer_->stop();
    if (!manager_ || loading_ || !preferences_.hasPendingKeybindingChanges())
        return true;
    if (preferences_.saveKeybindings(manager_->commands())) {
        keybindingsFile_.watch({preferences_.keybindingsPath()}); // It may be new.
        return true;
    }
    report(preferences_.diagnostic());
    return false;
}

bool AppScriptingSetup::openKeybindingsFile() {
    if (!flushKeybindings())
        return false;
    const auto path = preferences_.keybindingsPath();
    // A new one explains itself.
    if (!QFileInfo::exists(path) && !preferences_.saveKeybindings(manager_->commands())) {
        report(preferences_.diagnostic());
        return false;
    }
    keybindingsFile_.watch({path});
    if (QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        return true;
    report(QCoreApplication::translate("Muxora", "Could not open %1.").arg(QDir::toNativeSeparators(path)));
    return false;
}

bool AppScriptingSetup::createConfigurationFile() {
    const auto path = configurationFilePath();
    if (QFileInfo::exists(path)) {
        syncTypeDeclarations();
        return true;
    }
    if (!QDir().mkpath(preferences_.directory())) {
        report(QCoreApplication::translate("Muxora", "Could not create the Lua configuration directory."));
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        report(file.errorString());
        return false;
    }
    const QByteArray source = QCoreApplication::translate("Muxora",
        "-- User/init.lua runs after the workspace has been restored.\n"
        "-- Put pure Lua modules in User/lua, then use require('module_name').\n"
        "-- Reload from File > Lua after saving this file.\n\n"
        "muxora.keymap.set('ctrl+alt+l', function(context)\n"
        "  muxora.ui.notify({ title = 'Muxora', text = 'Lua is ready.' })\n"
        "end, { id = 'user.hello', title = 'Lua: Hello' })\n").toUtf8();
    if (file.write(source) == source.size()) {
        syncTypeDeclarations();
        return true;
    }
    report(file.errorString());
    return false;
}

void AppScriptingSetup::report(const QString &message) {
    if (message.isEmpty() || shuttingDown_)
        return;
    qWarning().noquote() << message;
    if (manager_)
        manager_->setStatus(manager_->context().window, message);
    emit diagnostic(message);
}

void AppScriptingSetup::shutdown() {
    if (shuttingDown_)
        return;
    if (started_ && !loading_)
        flushKeybindings();
    shuttingDown_ = true;
    saveTimer_->stop();
    if (input_ && manager_)
        manager_->closeDialog(std::exchange(input_, 0));
    services_->reset();
    if (manager_)
        manager_->removeStatusItem(QString::fromLatin1(runningStatusId));
    host_->unload();
}
} // namespace muxora
