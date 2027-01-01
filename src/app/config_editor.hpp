#pragma once

#include "sessions/app_session_store.hpp"
#include "sessions/ssh_config/ssh_config_writer.hpp"

#include <window_system/window_manager.hpp>

#include <QObject>
#include <chrono>
#include <memory>

namespace muxora {

class SessionCatalog;

// Changes hosts in the OpenSSH configuration of the user, once that is
// allowed, and asks what only the user can say about it. Before a file is
// written the user sees what will change in it.
class ConfigEditor final : public QObject {
    Q_OBJECT

public:
    // Before it writes to a file it puts what was in it into `backupDirectory`.
    ConfigEditor(window_system::WindowManager& windows, SessionCatalog& catalog, const QString& backupDirectory,
                 QObject* parent = nullptr, QString sshProgram = QStringLiteral("ssh"),
                 std::chrono::milliseconds sshTimeout = std::chrono::seconds(10),
                 QString systemConfigFile = {});
    ~ConfigEditor() override;

    static void declareSettings(window_system::SettingsRegistry& settings);
    [[nodiscard]] static bool allowed(const window_system::SettingsRegistry& settings);
    // How to write to the files of the user.
    [[nodiscard]] static ssh::WriteOptions options(const window_system::SettingsRegistry& settings, const QString& backupDirectory);
    // Hosts defined in a protected file, mapped to that file.
    [[nodiscard]] QHash<QString, QString> protectedHosts() const;

    void create();
    void details(const QString& host);
    void openInEditor(const QString& host);
    void edit(const QString& host);
    void rename(const QString& host);
    void remove(const QString& host);
    void undo(); // What was written last, also by ConfigSync.

    enum class Outcome : quint8 { Written, AskingUser, Failed };
    struct SaveResult {
        Outcome outcome = Outcome::Failed;
        QString error = {};
    };
    // Empty `existingHost` adds a new host; otherwise writes only what changed.
    SaveResult saveHost(const QString& existingHost, const AppSessionStore::Session& session);
    SaveResult removeHost(const QString& host);

signals:
    void renamed(const QString& from, const QString& to);

private:
    struct SshGProcess;
    struct Change {
        ssh::Documents before; // As the user knows it.
        QList<ssh::Operation> operations;
        bool together = false; // The other names in the same blocks change too.
        bool shown = false; // Before it is written, whatever the settings say.
        std::function<void()> written = {};
    };

    [[nodiscard]] ssh::Documents read() const;
    [[nodiscard]] ssh::HostInspection inspect(const QString& host, const ssh::Documents& docs) const;
    [[nodiscard]] bool stillX11WithoutOwn(const QString& host, const ssh::Documents& docs) const;
    [[nodiscard]] ssh::WriteOptions options() const;
    void openFileAtLine(const QString& file, int line);
    // Asks until it is clear what to write.
    SaveResult propose(const Change& change);
    SaveResult askAboutOthers(const Change& change, const ssh::Plan& plan);
    SaveResult askToMove(const Change& change, const ssh::Plan& plan);
    SaveResult askWhereToRename(const Change& change, const ssh::Plan& plan);
    SaveResult confirm(const ssh::Documents& before, const ssh::Plan& plan, bool ask, const std::function<ssh::Result()>& write,
                       const std::function<void()>& written);
    SaveResult writeNow(const std::function<ssh::Result()>& write, const std::function<void()>& written);
    SaveResult askDialog(window_system::DialogRequest request);
    quint64 open(window_system::DialogRequest request);
    void tell(const QString& problem);
    void tellIfFailed(const SaveResult& result);

    window_system::WindowManager& windows_;
    SessionCatalog& catalog_;
    QString backups_;
    QString sshProgram_;
    std::chrono::milliseconds sshTimeout_;
    QString systemConfigFile_;
    QList<std::weak_ptr<SshGProcess>> activeQueries_;
};

} // namespace muxora
