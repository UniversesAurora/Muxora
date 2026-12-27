#pragma once

#include <QMap>
#include <QString>
#include <functional>

namespace muxora {

// Which system each server ran when it was last asked, to show it before
// connecting. By the references of SessionCatalog; may get lost.
class RemoteSystems {
public:
    explicit RemoteSystems(QString file);

    [[nodiscard]] QString of(const QString& reference) const { return systems_.value(reference); }
    // Whether it was another one, or not known.
    bool set(const QString& reference, const QString& system);
    // Gives every reference another one; empty drops it. Returns those that
    // have another system now.
    QStringList change(const std::function<QString(const QString& reference)>& changed);

private:
    void save() const;

    QString file_;
    QMap<QString, QString> systems_;
};

} // namespace muxora
