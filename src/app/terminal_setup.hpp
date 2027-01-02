#pragma once
#include "common/system_notifications.hpp"

#include "terminal/profiles/profile_catalog.hpp"
#include "terminal/terminal_session.hpp"

#include <window_system/command_registry.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/settings_registry.hpp>

#include <QHash>
#include <QObject>
#include <QUuid>

namespace muxora {

class BackgroundJobs;
class FileSystem;
class TerminalAttention;
class TerminalAutocomplete;
class TerminalBackgrounds;
class TerminalPane;

// Terminals in the workspace: their content, commands, and the questions
// before pasting or closing.
class TerminalSetup final : public QObject {
    Q_OBJECT

public:
    using VisualStudioDetector = std::function<bool(QObject*, std::function<void(VisualStudioDetection)>)>;
    // Before anything is read or made that needs them.
    static void declareSettings(window_system::SettingsRegistry& settings);

    TerminalSetup(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace,
                  QList<TerminalProfile> detected, QString userDirectory, ShowNotification notify = {},
                  const VisualStudioDetector& detectVisualStudio = {});
    ~TerminalSetup() override;

    // Null for content that is not a terminal.
    [[nodiscard]] QQuickItem* create(const window_system::TabOptions& options, window_system::PaneId pane);
    // What a terminal is called, and the settings it has for itself.
    struct Description {
        QString name;
        QString host = {}; // Of a server.
        QJsonObject settings = {};
        bool remote = false; // Its text can have another form than that of this computer.
        QString symbol = {}; // Empty for that of the content type.
    };
    // Empty for a terminal that createPane() did not make.
    [[nodiscard]] Description descriptionOf(const TerminalPane& terminal) const;
    // Where the shell is, in the state of a pane.
    static inline const QString directoryKey = QStringLiteral("directory");
    // Shared per-content settings tab type and prefix for local profile targets.
    static inline const QString contentSettingsType = QStringLiteral("settings.content");
    static inline const QString localSettingsPrefix = QStringLiteral("local:");
    [[nodiscard]] static QString settingsTabTitle(const QString& name);
    static bool openContentSettingsTab(window_system::WindowManager& windows, window_system::WindowId window,
                                       window_system::GroupId group, const QString& title, const QString& target);
    [[nodiscard]] ProfileCatalog& profiles() { return profiles_; }
    bool openProfileSettings(window_system::WindowId window, const QString& id, window_system::GroupId group = {});
    void duplicateProfile(const QString& id);
    bool setProfileIcon(window_system::WindowId window, const QString& id, const QString& icon);
    void chooseProfileIcon(window_system::WindowId window, const QString& id);
    void openProfileFolder(window_system::WindowId window, const QString& id);
    // A terminal that pastes, copies and closes like all others. `describe`
    // is asked again with each viewSettingsChanged().
    [[nodiscard]] TerminalPane* createPane(terminal_core::Options options, TerminalSession::Connect connectTo,
                                           window_system::PaneId pane, const std::function<Description()>& describe,
                                           bool deferStart = false);
    // Whether shells are to report their directory, optionally including autocomplete shell injection.
    [[nodiscard]] bool integratesShells(const QJsonObject& own, bool withAutocomplete = true) const;
    // For servers, as in TERM; empty when nothing is chosen.
    [[nodiscard]] QString terminalType(const QJsonObject& own) const;
    // Tells the user which of the settings of one terminal cannot be used.
    void reportSettings(const QString& name, const QJsonObject& own);
    // What programs on this computer get besides the usual, as "name=value";
    // asked for each new one.
    void setEnvironment(std::function<QStringList()> environment) { environment_ = std::move(environment); }
    void setAutocomplete(TerminalAutocomplete* autocomplete);
    // With the profile of this name or ID, or the usual one. False when there is none.
    bool open(window_system::WindowId window, const QString& profile, const QString& directory);
    // True while asynchronous profile detection for `profile` (or default profile when empty) is still running.
    [[nodiscard]] bool isPendingProfile(const QString& profile) const;
    // One for each shell, in the order of menus; an empty one between groups.
    [[nodiscard]] QStringList creationMenu() const;
    [[nodiscard]] bool mayClose();

signals:
    // Nothing has been written to it yet.
    void terminalCreated(muxora::TerminalPane* terminal, window_system::PaneId pane);
    void creationCommandsChanged();
    void extraDetectionFinished();
    // A shell of this computer has files for the user, or a place for some.
    void transferRequested(const QStringList& files, const QString& folder, bool keepBoth);
    // Also to be emitted by those who describe terminals, when that changes.
    void viewSettingsChanged();

private:
    [[nodiscard]] QJsonValue setting(QLatin1StringView name, const QJsonObject& own = {}) const;
    void useSettings(const QStringList& changed);
    void offerColorSchemes();
    void registerCommands();
    void offerProfiles();
    void chooseProfile(const window_system::CommandContext& context);
    void chooseProfileIcon(window_system::WindowId window, const TerminalProfile& profile);
    bool open(const window_system::CommandContext& context, const QString& profile);
    bool openDefault(const window_system::CommandContext& context);
    void openPendingDefaults();
    // Asks for its parts, which start as those of the original.
    void addProfile(const TerminalProfile& original);
    // Fills in the pattern that the user has set.
    [[nodiscard]] QString tabTitle(const Description& description, const QString& title, const QString& directory) const;
    // Empty when the user wants none.
    void askForReceiveFolder(window_system::PaneId pane, TerminalPane* terminal, const QString& name, const QJsonObject& own,
                             std::function<void(const QString& folder)> done);
    void askToPaste(window_system::PaneId pane, const QString& text);
    void openLink(window_system::PaneId pane, const QString& address);
    [[nodiscard]] window_system::WindowId windowOf(window_system::PaneId pane) const;

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    TerminalAttention* attention_;
    TerminalBackgrounds* backgrounds_;
    TerminalAutocomplete* autocomplete_ = nullptr;
    std::shared_ptr<FileSystem> completionFiles_;
    std::shared_ptr<BackgroundJobs> completionJobs_;
    QHash<const QObject*, std::shared_ptr<const Description>> descriptions_; // By terminal.
    ProfileCatalog profiles_;
    const QString transferKey_ = QUuid::createUuid().toString(QUuid::Id128); // See ShellTransfer.
    std::function<QStringList()> environment_;
    QStringList creationCommands_;
    QVector<window_system::PaneId> closeApproved_;
    struct PendingDefaultOpen {
        window_system::WindowId window;
        window_system::GroupId group;
        QString directory;
    };
    QList<PendingDefaultOpen> pendingDefaultOpens_;
};

} // namespace muxora
