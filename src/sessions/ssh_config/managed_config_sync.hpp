#pragma once

#include "sessions/app_session_store.hpp"
#include "ssh_config_writer.hpp"
#include <QJsonObject>

namespace muxora::ssh {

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

// Keeps the sessions of the app and a file in the format of OpenSSH the same.
// Changes on either side are taken over in the next turn of the event loop.
class ManagedConfigSync final : public QObject {
    Q_OBJECT
public:
    enum class Use { App, File };
    ManagedConfigSync(AppSessionStore& store, const QString& path, WriteOptions options, QObject* parent = nullptr);
    // Nothing is written on either side while there are some.
    const QList<ManagedConflict>& conflicts() const { return conflicts_; }
    void sync();
    // One choice for each conflict. Does nothing when they are others by now,
    // which conflictsChanged() tells.
    void resolve(const QList<Use>& choices);

signals:
    void conflictsChanged();
    void failed(const QString& error);

private:
    QString apply(const QList<Use>& choices);
    AppSessionStore& store_;
    QString path_;
    WriteOptions options_;
    WatchedFiles watched_;
    QTimer pending_;
    QList<ManagedConflict> conflicts_;
};

} // namespace muxora::ssh
