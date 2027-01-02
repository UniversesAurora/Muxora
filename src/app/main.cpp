#include "agent_control.hpp"
#include "ai_access.hpp"
#include "ai_connection.hpp"
#include "ai_file_tools.hpp"
#include "ai_network.hpp"
#include "ai_script_tools.hpp"
#include "ai_session_tools.hpp"
#include "ai_setting_tools.hpp"
#include "ai_terminal_tools.hpp"
#include "ai_ui_tools.hpp"
#include "ai_window_tools.hpp"
#include "app_commands.hpp"
#include "app_lock.hpp"
#include "common/secret_store.hpp"
#include "common/state_paths.hpp"
#include "common/system_verification.hpp"
#include "common/user_directory.hpp"
#include "compose_strip.hpp"
#include "config_sync.hpp"
#include "dropdown_terminal.hpp"
#include "files_setup.hpp"
#include "layout_store.hpp"
#include "platform/windows/system_probe.hpp"
#include "running_instance.hpp"
#include "script_services/sessions_api.hpp"
#include "script_services/sftp_api.hpp"
#include "scripting_setup.hpp"
#include "session_restore.hpp"
#include "ssh_setup.hpp"
#include "startup_options.hpp"
#include "startup_requests.hpp"
#include "common/system_notifications.hpp"
#include "terminal_autocomplete.hpp"
#include "terminal_find.hpp"
#include "terminal_macros.hpp"
#include "terminal_marks.hpp"
#include "terminal_hints.hpp"
#include "terminal_histories.hpp"
#include "terminal_scroll_bar.hpp"
#include "terminal_setup.hpp"
#include "terminal_snippets.hpp"
#include "user_preferences.hpp"
#include "workspace_host/quick_placeholder.hpp"
#include <glass_ui/glass_ui.hpp>
#include <lua_runtime/script_runtime.hpp>
#include <window_system/localization.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/system_theme.hpp>
#include <window_system/window_manager.hpp>

#include <QCommandLineParser>
#include <QDebug>
#include <QDir>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QSignalBlocker>
#include <QTimer>
#include <functional>
#include <utility>

int main(int argc, char* argv[])
{
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QGuiApplication app(argc, argv);
    app.setApplicationName("Muxora"); app.setOrganizationName("Muxora"); app.setApplicationVersion(MUXORA_VERSION);
    app.setQuitOnLastWindowClosed(false);
    // Locate user preferences before constructing localized CLI/UI descriptions.
    // The parser still performs validation once all translated options exist.
    const auto explicitStateDirectory = muxora::stateDirectoryArgument(app.arguments());
    const auto stateRoot = muxora::resolveStateDirectory(explicitStateDirectory, QCoreApplication::applicationDirPath());
    const auto userDirectory = muxora::resolveUserDirectory(explicitStateDirectory, QCoreApplication::applicationDirPath());
    const auto requestedLanguage = window_system::uiLanguageFromId(muxora::UserPreferences(userDirectory).language());
    window_system::TranslationManager translations(&app);
    translations.addCatalog(lua_runtime::translationCatalog());
    translations.addCatalog(glass_ui::translationCatalog());
    translations.addCatalog(QStringLiteral(":/muxora/i18n/muxora"));
    if (!translations.installLanguage(requestedLanguage)) return 5;
    // Load the owned preferences after translation installation so any cached
    // configuration diagnostics use the selected display language as well.
    muxora::UserPreferences preferences(userDirectory);
    window_system::InterfaceAppearanceController interfaceAppearance(&app);
    interfaceAppearance.setAppearance(preferences.interfaceAppearance());
    const auto options = muxora::parseStartupOptions(app);
    // The programs that check a build start one of their own.
    const bool trial = options.smoke || !options.screenshot.isEmpty();
    muxora::RunningInstance instance(stateRoot);
    if (!trial) {
        switch (instance.start(app.arguments())) {
        case muxora::RunningInstance::Start::First:
            break;
        case muxora::RunningInstance::Start::HandedOver:
            return 0;
        case muxora::RunningInstance::Start::NoAnswer:
            QCommandLineParser::showMessageAndExit(QCommandLineParser::MessageType::Error,
                QCoreApplication::translate("Muxora", "Muxora is running already but does not answer.") + '\n', 6);
        }
    }
    window_system::WindowManager windows;
    window_system::followSystemTheme(windows);
    window_system::QuickWorkspace workspace(windows);
    QQmlEngine& qml = workspace.engine();
    muxora::TerminalSetup::declareSettings(windows.settings());
    muxora::TerminalAutocomplete::declareSettings(windows.settings());
    muxora::TerminalSnippets::declareSettings(windows.settings());
    muxora::DropdownTerminal::declareSettings(windows.settings());
    muxora::SessionRestore::declareSettings(windows.settings());
    muxora::StartupRequests::declareSettings(windows.settings());
    muxora::TerminalHistories::declareSettings(windows.settings());
    muxora::SshSetup::declareSettings(windows.settings());
    muxora::FilesSetup::declareSettings(windows.settings());
    muxora::AiAccess::declareSettings(windows.settings());
    muxora::AiNetwork::declareSettings(windows.settings());
    muxora::AppLock::declareSettings(windows.settings());
    preferences.keep(windows.settings());
    QObject::connect(&windows, &window_system::WindowManager::paneActivitySeen, &windows, muxora::removeSystemNotification);
    muxora::AppLock lock(windows, std::make_unique<muxora::SystemSecretStore>(), muxora::systemVerification());
    const auto notify = [&windows, &lock](const muxora::SystemNotification& notice) {
        return muxora::showSystemNotification(lock.shown(notice), [&windows, window = notice.window, pane = notice.pane] {
            if (!windows.goToPane(pane))
                windows.activateWindow(windows.model().window(window) ? window : windows.context().window);
        });
    };
    muxora::TerminalSetup terminals(windows, workspace, muxora::detectProfiles(muxora::SystemProbe()), userDirectory, notify,
                                    muxora::detectVisualStudioProfiles);
    muxora::TerminalHistories histories(windows, stateRoot + "/sessions-history");
    QObject::connect(&terminals, &muxora::TerminalSetup::terminalCreated, &histories, &muxora::TerminalHistories::follow);
    muxora::TerminalFind::addCommands(windows, workspace, qml);
    muxora::TerminalMarks::addCommands(windows, workspace, qml);
    QObject::connect(&terminals, &muxora::TerminalSetup::terminalCreated, &qml,
                     [&](muxora::TerminalPane* terminal) { muxora::addScrolling(*terminal, windows.settings(), qml); });
    muxora::TerminalHints hints(windows, qml);
    QObject::connect(&terminals, &muxora::TerminalSetup::terminalCreated, &hints, &muxora::TerminalHints::follow);
    muxora::AgentControl agent(windows, QCoreApplication::applicationDirPath() + "/muxora-agent.exe",
        explicitStateDirectory.isEmpty() ? QStringList() : QStringList{"--user-directory", userDirectory}, // Else it finds it by itself.
        muxora::agentPipeName(userDirectory));
    muxora::SshSetup ssh(windows, workspace, terminals, qml, userDirectory, stateRoot, {}, &agent);
    muxora::TerminalAutocomplete autocomplete(windows, workspace, qml, stateRoot + "/command-history");
    terminals.setAutocomplete(&autocomplete);
    ssh.setAutocomplete(&autocomplete);
    const muxora::ComposeStrip compose(windows, workspace, qml);
    muxora::TerminalSnippets snippets(windows, workspace, qml, userDirectory, [&terminals](const muxora::TerminalPane& terminal) {
        const auto description = terminals.descriptionOf(terminal);
        QStringList names{description.name, description.host};
        names.removeAll(QString());
        names.removeDuplicates();
        return muxora::TerminalSnippets::Place{names, description.host.isEmpty() ? QSysInfo::machineHostName() : description.host};
    });
    autocomplete.setSnippets({
        .list = [&snippets](const muxora::TerminalPane& terminal) { return snippets.snippetsFor(terminal); },
        .insert = [&snippets](window_system::PaneId pane, const muxora::Snippet& snippet, qsizetype replaced) {
            return snippets.send(pane, snippet, false, replaced);
        },
    });
    const muxora::TerminalMacros macros(windows, workspace, snippets);
    muxora::ConfigSync configSync(windows, ssh.catalog(), agent, ssh.configBackups());
    muxora::SessionRestore sessions(windows, workspace);
    QObject::connect(&terminals, &muxora::TerminalSetup::terminalCreated, &sessions, &muxora::SessionRestore::follow); // Below what was there before.
    QObject::connect(&ssh, &muxora::SshSetup::loginWaits, &sessions, &muxora::SessionRestore::loginWaits);
    muxora::FilesSetup files(windows, workspace, ssh, qml, stateRoot, notify);
    QObject::connect(&terminals, &muxora::TerminalSetup::transferRequested, &files, &muxora::FilesSetup::copyHere);
    workspace.setContentFactory([&terminals, &ssh, &files, placeholder = muxora::quickPlaceholderFactory(windows, qml)](
        const window_system::TabOptions& tab, window_system::PaneId pane) {
        if (auto* terminal = terminals.create(tab, pane)) return terminal;
        if (auto* session = ssh.create(tab, pane)) return session;
        if (auto* page = files.create(tab, pane)) return page;
        return placeholder(tab, pane);
    });
    QObject::connect(&interfaceAppearance, &window_system::InterfaceAppearanceController::appearanceChanged, &app, [&] {
        if (!preferences.saveInterfaceAppearance(interfaceAppearance.appearance())) {
            qWarning().noquote() << preferences.diagnostic();
            windows.setStatus(windows.context().window, preferences.diagnostic());
        }
    });
    bool settingsWrong = !preferences.diagnostic().isEmpty();
    QObject::connect(&preferences, &muxora::UserPreferences::settingsRead, &app, [&] {
        interfaceAppearance.setAppearance(preferences.interfaceAppearance());
        translations.setRequestedLanguage(window_system::uiLanguageFromId(preferences.language()));
        // Also that all is well again, but not over what others say.
        if (const bool wrong = !preferences.diagnostic().isEmpty(); wrong || std::exchange(settingsWrong, wrong)) {
            settingsWrong = wrong;
            windows.setStatus(windows.context().window, preferences.diagnostic());
        }
    });
    QObject::connect(&windows, &window_system::WindowManager::allWindowsClosed, &app, [&] {
        QTimer::singleShot(0, &app, [&] { if (windows.model().windows().isEmpty()) app.quit(); });
    });
    new muxora::DropdownTerminal(windows, workspace, terminals); // Belongs to the workspace.
    muxora::LayoutStore layout(windows, stateRoot + "/window-layout.json");
    muxora::registerApplicationCommands(windows, layout, terminals, ssh);
    // Persist provider layouts before script owners unregister their chrome.
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [&] { if (!options.smoke) layout.save(); files.stop(); });
    muxora::AppScriptingSetup scripting(&windows, preferences, notify);
    scripting.setWorkspace(&workspace);
    scripting.sessions()->setSources({
        .catalog = &ssh.catalog(),
        .profiles = &terminals.profiles(),
        .saveHost = [&ssh](const QString& existing, const muxora::AppSessionStore::Session& session) {
            return ssh.configEditor().saveHost(existing, session);
        },
        .removeHost = [&ssh](const QString& host) { return ssh.configEditor().removeHost(host); },
        .rememberServer = [&ssh](const QString& reference) { ssh.remember(reference); },
    });
    QObject::connect(&terminals, &muxora::TerminalSetup::terminalCreated, scripting.sessions(), &muxora::SessionsApi::terminalCreated);
    QObject::connect(&ssh, &muxora::SshSetup::loginWaits, scripting.sessions(), &muxora::SessionsApi::loginWaits);
    scripting.sftp()->setSources({
        .transfers = &files.transfers(),
        .place = [&files](const QString& id) { return files.place(id); },
        .questionAbout = [&files](const QString& id) { return files.questionAbout(id); },
        .refresh = [&files](const QString& id, const std::optional<muxora::FilePath>& folder) { files.refresh(id, folder); },
    });
    QObject::connect(&files, &muxora::FilesSetup::placeAsks, scripting.sftp(), &muxora::SftpApi::placeAsks);
    scripting.setCompletionSink([&autocomplete](muxora::CommandCompletion::QueryExternal query) {
        autocomplete.setLuaCompletionQuery(std::move(query));
    });
    QObject::connect(&translations, &window_system::TranslationManager::requestedLanguageChanged, &app,
        [&](window_system::UiLanguage language) {
            const auto previous = window_system::uiLanguageFromId(preferences.language());
            if (preferences.saveLanguage(window_system::uiLanguageId(language))) return;
            const QSignalBlocker rollback(&translations);
            translations.setRequestedLanguage(previous);
            qWarning().noquote() << preferences.diagnostic();
            windows.setStatus(windows.context().window, preferences.diagnostic());
        });
    QObject::connect(&windows, &window_system::WindowManager::commandFailed, &windows, [&windows](const QString& text) { windows.setStatus(windows.context().window, text); });
    muxora::LayoutFileRestore restore;
    muxora::StartupRequests requests(windows, terminals, ssh, sessions);
    if (requests.restores(options)) sessions.during([&] { restore = layout.restore(); });
    if (!restore.restored || windows.model().windows().isEmpty() || options.opens() || options.newWindow) requests.open(options);
    if (settingsWrong) windows.setStatus(windows.context().window, preferences.diagnostic());
    if (!restore.message.isEmpty()) {
        qWarning().noquote() << restore.message;
        windows.setStatus(windows.context().window, restore.message);
    }
    QObject::connect(&scripting, &muxora::AppScriptingSetup::initialized, &app, [&](bool ok, const QString&) {
        if ((!ok && !options.command.isEmpty()) || !requests.run(options)) app.exit(4);
        // Only now, so that both see what the command did.
        if (!options.screenshot.isEmpty()) QTimer::singleShot(700, &app, [&] {
            auto* quickWindow = workspace.window(windows.context().window);
            if (quickWindow && !quickWindow->grabWindow().save(options.screenshot)) app.exit(2);
        });
        if (options.smoke) QTimer::singleShot(1300, &app, [&] {
            const auto valid = windows.model().validate(); app.exit(valid.ok && !windows.model().windows().isEmpty() ? 0 : 3);
        });
        instance.serve([&](const QStringList& arguments, const QString& workingDirectory) {
            QString error;
            if (const auto later = muxora::readStartupOptions(arguments, workingDirectory, &error)) {
                if (lock.isLocked())
                    windows.activateWindow(windows.context().window);
                lock.whenUnlocked([&requests, options = *later] {
                    requests.open(options);
                    requests.run(options);
                });
            } else {
                windows.setStatus(windows.context().window, error); // Another version understood it.
            }
        });
    }, Qt::SingleShotConnection); // Also emitted when the scripts are loaded again.
    scripting.start();
    layout.start();
    muxora::AiAccess ai(windows, workspace);
    muxora::addWindowTools(ai, windows, workspace);
    muxora::addTerminalTools(ai, windows, workspace, std::bind_front(&muxora::SshSetup::terminalQuestion, &ssh));
    muxora::addSessionTools(ai, windows, workspace, terminals, ssh);
    muxora::addFileTools(ai, windows, workspace, files);
    muxora::addSettingTools(ai, windows);
    muxora::addScriptTools(ai, windows, *scripting.host());
    muxora::addUiTools(ai, windows, workspace);
    QStringList aiCommand{QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + "/muxora-mcp.exe")};
    muxora::AiNetwork aiNetwork(windows.settings(), std::make_unique<muxora::SystemSecretStore>(), aiCommand.first());
    muxora::addAiConnections(windows, aiNetwork);
    if (!explicitStateDirectory.isEmpty())
        aiCommand << "--state-dir" << QDir::toNativeSeparators(QDir(stateRoot).absolutePath());
    muxora::addAiConnections(windows, aiCommand);
    QObject::connect(&lock, &muxora::AppLock::changed, &ai, &muxora::AiAccess::setLocked);
    lock.started();
    return app.exec();
}
