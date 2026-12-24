#pragma once

#include "keys/key_vault.hpp"
#include "sessions/app_session_store.hpp"
#include "sessions/ssh_hosts.hpp"
#include "ssh_config_writer.hpp"
#include <QJsonObject>
#include <QSet>

namespace muxora::ssh {

// What the ssh command can call a session by this name; not one of `taken`,
// which are in lower case.
[[nodiscard]] QString aliasFor(QString name, const QSet<QString>& taken);

// A line in the file, the first unless the user has put something above it, while Muxora keeps it up to date and once it
// does not any more.
inline constexpr QByteArrayView managedNotice = "# This file is managed by Muxora. Changes made here are synced back to Muxora.";
inline constexpr QByteArrayView stoppedNotice = "# Muxora no longer updates this file.";

// An empty object means the whole session is absent.
struct ManagedMerge {
    QJsonObject values;
    QStringList conflicts; // An empty key denotes deletion versus modification.
};

// Parameters by keyword, "Host" being the alias. What only one side has
// changed since `base` is taken.
ManagedMerge mergeManaged(const QJsonObject& base, const QJsonObject& app, const QJsonObject& file);

struct ManagedConflict {
    QString id;
    QString key;
    QJsonValue base, app, file;
    bool operator==(const ManagedConflict&) const = default;
};

// The public parts of keys that Muxora has put beside the file, and nothing
// else that is there.
[[nodiscard]] QStringList exportedKeys(const QString& path);

// How other programs get at the keys that Muxora keeps.
struct KeyAgent {
    QString pipe; // As IdentityAgent has it.
    bool enabled = false;
    QString program = {}; // Without spaces, to be started when it is needed. Empty when it runs anyway.

    bool operator==(const KeyAgent&) const = default;
};

// Keeps the sessions of the app and a file in the format of OpenSSH the same.
// Changes on either side are taken over in the next turn of the event loop.
class ManagedConfigSync final : public QObject {
    Q_OBJECT
public:
    enum class Use { App, File };
    // The names it gives to sessions are not those of `hosts`.
    ManagedConfigSync(AppSessionStore& store, const KeyVault& vault, const SshHosts& hosts, const QString& path,
                      const KeyAgent& agent, WriteOptions options, QObject* parent = nullptr);
    void setAgent(const KeyAgent& agent);
    void setOptions(const WriteOptions& options); // From the next write on.
    // Nothing is written on either side while there are some.
    const QList<ManagedConflict>& conflicts() const { return conflicts_; }
    void sync();
    // One choice for each conflict. Does nothing when they are others by now,
    // which conflictsChanged() tells.
    void resolve(const QList<Use>& choices);

signals:
    void conflictsChanged();
    void synced(); // Both sides are the same now.
    void failed(const QString& error);

private:
    QString apply(const QList<Use>& choices);
    AppSessionStore& store_;
    const KeyVault& vault_;
    const SshHosts& hosts_;
    KeyAgent agent_;
    QString path_;
    WriteOptions options_;
    WatchedFiles watched_;
    QTimer pending_;
    QList<ManagedConflict> conflicts_;
};

} // namespace muxora::ssh
