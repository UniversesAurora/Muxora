#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QUuid>

namespace muxora {

// What the user has allowed other programs to do with the keys in Muxora. Only
// the memory of the agent holds that, so it is over when the agent ends.
class KeyApprovals {
public:
    static constexpr QLatin1StringView askSetting{"ssh.agent.approval"}, durationSetting{"ssh.agent.approvalDuration"};
    static constexpr QLatin1StringView forApplication{"application"}, forKey{"key"}, always{"always"}, never{"never"};
    static constexpr QLatin1StringView untilLock{"lock"}, hours8{"8h"}, hours24{"24h"}, untilLogout{"logout"};

    struct Use {
        QUuid key;
        QString application; // Its path; empty when that is not known.
        QByteArray server;   // The session of one that asks through ssh; empty for a program here.
    };

    // Whether the rules are others now. What was allowed before does not count
    // under them.
    bool follow(const QJsonObject& settings);
    // Without locked(), nothing can be allowed until then.
    void setKnowsLock(bool knows) { knowsLock_ = knows; }
    [[nodiscard]] bool asks() const { return ask_ != never; }
    [[nodiscard]] bool allows(const Use& use, const QDateTime& now) const;
    void allow(const Use& use, const QDateTime& now, bool allPrograms = false);
    void locked();
    // What the user agrees to besides this one time.
    [[nodiscard]] QString meaning(const Use& use) const;
    // What else to offer: the same for all programs. Empty where that is so
    // already, or the user wants to be asked each time.
    [[nodiscard]] QString offer(const Use& use) const;

private:
    [[nodiscard]] bool remembers() const { return ask_ != always && (duration_ != untilLock || knowsLock_); }
    // Empty when it is to be asked again each time.
    [[nodiscard]] QString nameOf(const Use& use) const;
    [[nodiscard]] bool offersAllPrograms(const Use& use) const { return ask_ == forApplication && remembers() && use.server.isEmpty(); }
    [[nodiscard]] QString duration() const;

    QString ask_ = forApplication, duration_ = untilLock;
    bool knowsLock_ = true;
    QHash<QString, QDateTime> until_; // An invalid time: no such end.
};

} // namespace muxora
