#pragma once

#include "common/background_jobs.hpp"
#include "sessions/session_catalog.hpp"
#include "sessions/session_keys.hpp"

#include <glass_ui/list_model.hpp>
#include <window_system/window_manager.hpp>

#include <QVariantMap>
#include <memory>

namespace muxora {

// The private keys as the page in the workspace shows and manages them.
class KeysPage final : public glass_ui::ListModel {
    Q_OBJECT
    Q_PROPERTY(bool generating READ generating NOTIFY generatingChanged)
    Q_PROPERTY(QString sortRole READ sortRole NOTIFY sortChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending NOTIFY sortChanged)
    Q_PROPERTY(QVariantList columns READ columns NOTIFY columnsChanged)

public:
    KeysPage(window_system::WindowManager& windows, SessionCatalog& catalog, QString runtimeFile = {}, QObject* parent = nullptr);

    static const QString storage; // The setting for the place of new keys.

    static void declareSettings(window_system::SettingsRegistry& settings);
    // Where new keys go.
    [[nodiscard]] static SessionKeys::Place place(const window_system::SettingsRegistry& settings);
    // Asks whether the keys that sessions use should go to where new ones go now.
    static void offerToMove(window_system::WindowManager& windows, SessionCatalog& catalog);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] bool generating() const { return generateJob_ != nullptr; }
    [[nodiscard]] QString sortRole() const { return sortRole_; }
    [[nodiscard]] bool sortDescending() const { return sortDescending_; }
    [[nodiscard]] QVariantList columns() const { return columns_; }
    Q_INVOKABLE void sortBy(const QString& role, bool descending);
    Q_INVOKABLE void setColumns(const QVariantList& columns);
    Q_INVOKABLE void read(); // The files may have changed since.
    [[nodiscard]] Q_INVOKABLE int rowOf(const QString& reference) const; // -1: not there.
    // Those that ask do so in a dialog. For a key by its reference.
    Q_INVOKABLE void create();
    Q_INVOKABLE void import();
    Q_INVOKABLE void copyPublicKey(const QString& reference);
    Q_INVOKABLE void move(const QString& reference);
    Q_INVOKABLE void rename(const QString& reference);
    Q_INVOKABLE void remove(const QString& reference);

signals:
    void generatingChanged();
    void sortChanged();
    void columnsChanged();

private:
    [[nodiscard]] const SessionKeys::Key* find(const QString& reference) const;
    [[nodiscard]] QString sessionNames(const SessionKeys::Key& key) const;
    [[nodiscard]] QString whereText(const SessionKeys::Key& key) const;
    void sortKeys(QList<SessionKeys::Key>& keys) const;
    // For a new key: its name and where it goes.
    [[nodiscard]] QVector<window_system::DialogField> placeFields(const QString& name) const;
    void add(const QVariantMap& values, const SshKey& key);
    // Shows what is there now, or what went wrong.
    void done(bool worked, const QString& error);

    window_system::WindowManager& windows_;
    SessionCatalog& catalog_;
    const QString runtimeFile_;
    QList<SessionKeys::Key> keys_;
    QHash<QUuid, KeyVault::Use> uses_; // By other programs.
    std::shared_ptr<BackgroundJobs> generateJob_;
    QString sortRole_ = QStringLiteral("name");
    bool sortDescending_ = false;
    QVariantList columns_;
};

} // namespace muxora
