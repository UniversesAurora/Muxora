#pragma once

#include <QString>
#include <QStringList>

namespace muxora {

// The servers that the user opened last, as references of SessionCatalog.
class RecentServers {
public:
    // `file` is that of the state that may get lost.
    explicit RecentServers(QString file);

    // The latest first.
    [[nodiscard]] const QStringList& references() const { return references_; }
    void add(const QString& reference);
    void clear();

private:
    void save() const;

    QString file_;
    QStringList references_;
};

} // namespace muxora
