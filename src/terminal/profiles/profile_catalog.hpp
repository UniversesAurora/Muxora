#pragma once

#include "common/overrides_file.hpp"
#include "common/watched_files.hpp"
#include "local_profiles.hpp"

#include <QHash>
#include <QJsonValue>
#include <QObject>

namespace muxora {

// Every way to open a terminal on this computer: the shells found, the
// profiles of Windows Terminal, and the user's own. Files are read again when
// they change; those of Windows Terminal are never written.
class ProfileCatalog final : public QObject {
    Q_OBJECT

public:
    struct Sources {
        QList<TerminalProfile> detected;
        QStringList windowsTerminalFiles;
        QString userDirectory; // Empty: neither own profiles nor changes to others.
        QString preferred;     // The profile to use without a choice; empty for the first.
        QStringList order;     // IDs of those that come first.
        // Overrides with these ID prefixes are kept until setExtraDetected() finishes.
        QStringList pendingDetectedPrefixes = {};
    };
    // Where Windows Terminal keeps its settings, in each way to install it.
    [[nodiscard]] static QStringList windowsTerminalFiles();

    explicit ProfileCatalog(Sources sources, QObject* parent = nullptr);

    void useWindowsTerminal(bool use);
    void setOrder(const QStringList& order);
    void setPreferred(const QString& id) { sources_.preferred = id; }
    // Appends asynchronously detected profiles. Clears pending override protection
    // only when `complete` is true; on detection failure (`complete == false`),
    // existing user overrides for those prefixes are preserved.
    void setExtraDetected(QList<TerminalProfile> profiles, bool complete = true);
    // True while asynchronous detection for `id`'s prefix is still running.
    [[nodiscard]] bool isPending(const QString& id) const;

    // Those to offer, in the order of menus.
    [[nodiscard]] const QList<TerminalProfile>& profiles() const { return profiles_; }
    // How many of them stand where the user has put them.
    [[nodiscard]] int ordered() const { return ordered_; }
    // Null when there is none.
    [[nodiscard]] const TerminalProfile* preferred() const;
    // Also one that is hidden or the same as another, for tabs that have it.
    [[nodiscard]] const TerminalProfile* find(const QString& id) const;
    // What is wrong with the files, for the user to read. Of such a file, what
    // it had before stays.
    [[nodiscard]] const QString& problem() const { return problem_; }

    // Adds a profile of the user's own; its id is chosen here.
    bool add(const TerminalProfile& profile, QString* error);
    // Saves the user's chosen icon (empty for automatic): in the profile's own
    // file for own profiles, or in terminal-profile-overrides.json for others.
    bool setIcon(const QString& id, const QString& icon, QString* error);
    bool setColor(const QString& id, const QString& color, QString* error);
    // Undefined removes the override for `key`.
    bool setSetting(const QString& id, const QString& key, const QJsonValue& value, QString* error);
    bool setHidden(const QString& id, bool hidden, QString* error);

signals:
    void changed();
    // Emitted once after setExtraDetected() finishes (whether detection succeeded or failed).
    void extraDetectionFinished();

private:
    bool setField(const QString& id, const QString& field, const QJsonValue& value, QString* error);
    void read();
    [[nodiscard]] QString ownDirectory() const;
    void forgetOverrides();
    [[nodiscard]] QJsonValue readFile(const QString& path);
    void addProblem(const QString& path, const QString& error);

    Sources sources_;
    bool pendingDetection_ = false;
    QList<TerminalProfile> extraDetected_;
    OverridesFile overrides_;
    QList<TerminalProfile> profiles_;
    int ordered_ = 0;
    QList<TerminalProfile> all_;
    QHash<QString, QJsonValue> lastValid_; // By file.
    QString problem_;
    WatchedFiles watched_;
};

} // namespace muxora
