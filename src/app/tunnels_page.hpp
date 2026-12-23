#pragma once

#include "sessions/session_catalog.hpp"
#include "sessions/tunnels.hpp"

#include <window_system/window_manager.hpp>

#include <QAbstractListModel>
#include <QDeadlineTimer>
#include <QTimer>
#include <QVariantMap>

namespace muxora {

// The tunnels as the page in the workspace shows and edits them. Settings of
// one go back and forth as a map with the names of the fields of the page.
class TunnelsPage final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged) // Of the states, for runs().

public:
    TunnelsPage(window_system::WindowManager& windows, Tunnels& tunnels, SessionCatalog& catalog, QObject* parent = nullptr);

    // For the page to show.
    [[nodiscard]] static QVariantMap texts();

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int revision() const { return revision_; }
    [[nodiscard]] Q_INVOKABLE bool has(const QString& id) const { return ids_.contains(id); }
    [[nodiscard]] Q_INVOKABLE int rowOf(const QString& id) const { return int(ids_.indexOf(id)); }
    [[nodiscard]] Q_INVOKABLE QString idOf(int row) const { return ids_.value(row); }
    [[nodiscard]] Q_INVOKABLE bool runs(const QString& id) const;
    Q_INVOKABLE void toggle(const QString& id);
    Q_INVOKABLE void startAll();
    Q_INVOKABLE void stopAll();
    // The list counts seconds and traffic only while somebody looks.
    Q_INVOKABLE void watch(bool shown);

    [[nodiscard]] Q_INVOKABLE QStringList servers() const; // By name.
    // Of a new one of a kind without an ID.
    [[nodiscard]] Q_INVOKABLE QVariantMap settings(const QString& id) const;
    // Returns the ID, or nothing after telling why not.
    Q_INVOKABLE QString save(const QVariantMap& settings);
    Q_INVOKABLE void remove(const QString& id); // Asks first.

    [[nodiscard]] Q_INVOKABLE QString password(const QString& id);
    Q_INVOKABLE void setPassword(const QString& id, const QString& password); // Empty: a new one.
    Q_INVOKABLE void copy(const QString& text) const;
    // Where programs reach it, and what makes those in a shell use it.
    [[nodiscard]] Q_INVOKABLE QString address(const QString& id) const;
    [[nodiscard]] Q_INVOKABLE QString command(const QString& id, bool hidePassword) const;
    Q_INVOKABLE void openInBrowser(const QString& id) const;

signals:
    void tunnelChanged(const QString& id);
    void revisionChanged();
    void failed(const QString& problem);

private:
    void readStore();
    void refresh(const QString& id);
    [[nodiscard]] QString status(const QString& id) const;
    [[nodiscard]] QString serverName(const Tunnel& tunnel) const;

    window_system::WindowManager& windows_;
    Tunnels& tunnels_;
    SessionCatalog& catalog_;
    QStringList ids_; // By name.
    QHash<QString, QDeadlineTimer> retries_;
    QTimer clock_;
    int revision_ = 0;
};

} // namespace muxora
