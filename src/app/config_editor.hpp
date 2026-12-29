#pragma once

#include "sessions/ssh_config/ssh_config_writer.hpp"

#include <window_system/window_manager.hpp>

#include <QObject>

namespace muxora {

class SessionCatalog;

// Changes hosts in the OpenSSH configuration of the user, once that is
// allowed, and asks what only the user can say about it. Before a file is
// written the user sees what will change in it.
class ConfigEditor final : public QObject {
    Q_OBJECT

public:
    // Before it writes to a file it puts what was in it into `backupDirectory`.
    ConfigEditor(window_system::WindowManager& windows, SessionCatalog& catalog, const QString& backupDirectory, QObject* parent = nullptr);

    static void declareSettings(window_system::SettingsRegistry& settings);
    [[nodiscard]] static bool allowed(const window_system::SettingsRegistry& settings);
    // How to write to the files of the user.
    [[nodiscard]] static ssh::WriteOptions options(const window_system::SettingsRegistry& settings, const QString& backupDirectory);
    // Hosts defined in a protected file, mapped to that file.
    [[nodiscard]] QHash<QString, QString> protectedHosts() const;

    void create();
    void edit(const QString& host);
    void rename(const QString& host);
    void remove(const QString& host);
    void undo(); // What was written last, also by ConfigSync.

signals:
    void renamed(const QString& from, const QString& to);

private:
    struct Change {
        ssh::Documents before; // As the user knows it.
        QList<ssh::Operation> operations;
        bool together = false; // The other names in the same blocks change too.
        bool shown = false; // Before it is written, whatever the settings say.
        std::function<void()> written = {};
    };

    [[nodiscard]] ssh::Documents read() const;
    [[nodiscard]] ssh::WriteOptions options() const;
    // Asks until it is clear what to write.
    void propose(const Change& change);
    void askAboutOthers(const Change& change, const ssh::Plan& plan);
    void askToMove(const Change& change, const ssh::Plan& plan);
    void askWhereToRename(const Change& change, const ssh::Plan& plan);
    void confirm(const ssh::Documents& before, const ssh::Plan& plan, bool ask, const std::function<ssh::Result()>& write, const std::function<void()>& written);
    void open(window_system::DialogRequest request);
    void tell(const QString& problem);

    window_system::WindowManager& windows_;
    SessionCatalog& catalog_;
    QString backups_;
};

} // namespace muxora
