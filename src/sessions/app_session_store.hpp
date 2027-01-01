#pragma once

#include "common/watched_files.hpp"
#include "session_target.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <optional>

namespace muxora {

// The sessions that the user made here, each in a file of its own, and the
// folders they are in. Kept up to date with the files, which the user may
// edit. What fails leaves the files as they were and says why in `error`.
class AppSessionStore final : public QObject {
    Q_OBJECT

public:
    struct Session {
        QString id;
        QString name;
        SessionTarget target;
        QByteArray bytes; // Of its file, to notice that someone else changed it.
        QString alias = {}; // What the ssh command calls it.
        bool synced = true; // Whether ManagedConfigSync looks after it. Never, unless it is for SSH.
        QJsonObject options = {}; // Further directives, as session_options has them.
        QJsonObject settings = {}; // Those that its terminals have for themselves, by ID.
        // Kept by ManagedConfigSync: what both sides had last, and what they
        // disagree on.
        QJsonObject syncSnapshot = {};
        QJsonObject syncConflict = {};
        QString icon = {}; // What the user chose: built-in name, "os/...", or local picture path.
        QString color = {}; // ID from tabs.colors; empty for none.
        bool favorite = false;

        bool operator==(const Session&) const = default;
    };
    // A session, or a folder, which has no ID.
    struct Node {
        QString id;
        QString name;
        QString color = {}; // Folder tag color ID from tabs.colors; empty for none.
        QList<Node> children;

        bool operator==(const Node& other) const
        {
            return id == other.id && name == other.name && color == other.color && children == other.children;
        }
    };
    struct Deleted {
        QString file;
        QDateTime at;
        Session session;

        bool operator==(const Deleted&) const = default;
    };

    // Forgets those that were deleted long ago.
    explicit AppSessionStore(const QString& userDirectory, QObject* parent = nullptr);

    // Those whose file is broken stay as they were last.
    [[nodiscard]] const QMap<QString, Session>& sessions() const { return sessions_; }
    // Has every session once; those that the user has not placed come last.
    [[nodiscard]] const QList<Node>& tree() const { return tree_; }
    [[nodiscard]] const QList<Deleted>& deleted() const { return deleted_; } // The latest first.
    [[nodiscard]] const QMap<QString, QString>& problems() const { return problems_; } // By file.

    // The new ID; empty when it fails.
    QString add(const QString& name, const SessionTarget& target, QString* error);
    // Fails when the file is not as it was in `before` any more.
    bool update(const Session& before, const QString& name, const SessionTarget& target, QString* error);
    bool update(const Session& before, const Session& after, QString* error);
    bool updateDeleted(const Deleted& before, const Session& after, QString* error);
    // With IDs that are new. None of them, unless all are valid().
    bool insert(const QList<Session>& sessions, QString* error);
    static bool valid(const QString& name, const SessionTarget& target);
    bool remove(const QString& id, QString* error);
    bool restore(const Deleted& deleted, QString* error);
    bool setTree(const QList<Node>& tree, QString* error);

signals:
    void changed();

private:
    bool save(const QString& path, const Session& before, const Session& after, QString* error);
    void refresh();
    [[nodiscard]] QStringList read(); // The files to watch.
    [[nodiscard]] std::optional<Session> readSession(const QString& path, const QString& id);
    [[nodiscard]] QString itemPath(const QString& id) const;
    bool move(const QString& from, const QString& to, QString* error);

    QString items_;
    QString deletedItems_;
    QString catalog_;
    QByteArray catalogBytes_;
    QMap<QString, Session> sessions_;
    QList<Node> tree_;
    QList<Deleted> deleted_;
    QMap<QString, QString> problems_;
    WatchedFiles watched_;
};

} // namespace muxora
