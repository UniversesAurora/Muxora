#pragma once

#include "sessions/ssh_config/managed_config_file.hpp"
#include "sessions/ssh_config/managed_config_sync.hpp"

#include <window_system/window_manager.hpp>

#include <QObject>

namespace muxora {

class AgentControl;
class SessionCatalog;

// Keeps the sessions made here in a file that ssh and others read too, while
// the user wants that, and asks what only the user can say about it.
class ConfigSync final : public QObject {
    Q_OBJECT

public:
    // Before it writes to a file it puts what was in it into `backupDirectory`.
    ConfigSync(window_system::WindowManager& windows, SessionCatalog& catalog, const AgentControl& agent, const QString& backupDirectory);

    static void declareSettings(window_system::SettingsRegistry& settings);
    [[nodiscard]] static bool wanted(const window_system::SettingsRegistry& settings);

private:
    // Brings what is done in line with the setting.
    void follow();
    void start();
    void include();
    void askToStart();
    void askToHideHosts(const QList<std::pair<ssh::NameClash, ssh::ClashChoice>>& choices, bool include);
    void begin(const QList<std::pair<ssh::NameClash, ssh::ClashChoice>>& choices, bool include);
    void askHowToStop();
    void askAboutConflicts();
    void open(window_system::DialogRequest request, const std::function<void()>& cancelled = {});
    void set(bool wanted);
    void report(const QString& problem);
    [[nodiscard]] ssh::WriteOptions options() const;
    [[nodiscard]] ssh::WriteOptions syncOptions() const;

    window_system::WindowManager& windows_;
    SessionCatalog& catalog_;
    const AgentControl& agent_;
    QString backups_;
    std::unique_ptr<ssh::ManagedConfigSync> sync_;
    quint64 dialog_ = 0; // One at a time.
    bool askedWhen_ = false; // The setting at that time.
    bool includes_ = false; // Once there is something to include.
    QList<ssh::ManagedConflict> shown_; // Those that the dialog shows,
    QVariantMap picked_; // and what is chosen for them so far.
};

} // namespace muxora
