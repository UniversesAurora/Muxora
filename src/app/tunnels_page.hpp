#pragma once

#include "sessions/session_catalog.hpp"
#include "sessions/tunnels.hpp"
#include "table_state.hpp"

#include <glass_ui/list_model.hpp>
#include <window_system/window_manager.hpp>

#include <QDeadlineTimer>
#include <QTimer>
#include <QVariantMap>
#include <functional>

namespace muxora {

// The tunnels as the page in the workspace shows and edits them. Edits change a
// draft that takes effect only when applied.
class TunnelsPage final : public glass_ui::ListModel {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged) // Of the states, for runs() and command().
    Q_PROPERTY(bool editing READ editing NOTIFY draftChanged)
    Q_PROPERTY(QString selected READ selected NOTIFY draftChanged)
    Q_PROPERTY(QVariantMap draft READ draft NOTIFY draftChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY draftChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    Q_PROPERTY(QString problemField READ problemField NOTIFY problemChanged)
    Q_PROPERTY(bool appliedProxy READ appliedProxy NOTIFY revisionChanged)
    Q_PROPERTY(QString sortRole READ sortRole NOTIFY sortChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending NOTIFY sortChanged)
    Q_PROPERTY(QVariantList columns READ columns NOTIFY columnsChanged)

public:
    TunnelsPage(window_system::WindowManager& windows, Tunnels& tunnels, SessionCatalog& catalog,
                SharedTableState& tableState, window_system::PaneId pane = {}, QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int revision() const { return revision_; }
    [[nodiscard]] bool editing() const { return editing_; }
    [[nodiscard]] const QString& selected() const { return selected_; }
    [[nodiscard]] const QVariantMap& draft() const { return draft_; }
    [[nodiscard]] bool dirty() const { return dirty_; }
    [[nodiscard]] const QString& problem() const { return problem_; }
    [[nodiscard]] const QString& problemField() const { return problemField_; }
    [[nodiscard]] bool appliedProxy() const;
    [[nodiscard]] QString sortRole() const { return tableState_.sortRole(); }
    [[nodiscard]] bool sortDescending() const { return tableState_.sortDescending(); }
    [[nodiscard]] QVariantList columns() const { return tableState_.columns(); }
    Q_INVOKABLE void sortBy(const QString& role, bool descending);
    Q_INVOKABLE void setColumns(const QVariantList& columns);

    [[nodiscard]] Q_INVOKABLE bool has(const QString& id) const { return ids_.contains(id); }
    [[nodiscard]] Q_INVOKABLE int rowOf(const QString& id) const { return int(ids_.indexOf(id)); }
    [[nodiscard]] Q_INVOKABLE QString idOf(int row) const { return ids_.value(row); }
    [[nodiscard]] Q_INVOKABLE QString savedName(const QString& id) const;
    [[nodiscard]] Q_INVOKABLE bool runs(const QString& id) const;
    Q_INVOKABLE void toggle(const QString& id);
    Q_INVOKABLE void startAll();
    Q_INVOKABLE void stopAll();
    // The list counts seconds and traffic only while somebody looks.
    Q_INVOKABLE void watch(bool shown);

    [[nodiscard]] Q_INVOKABLE QStringList servers() const; // By name.
    Q_INVOKABLE void edit(const QString& id);
    Q_INVOKABLE void create();
    Q_INVOKABLE void leave();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void revert();
    Q_INVOKABLE void change(const QString& field, const QVariant& value);
    Q_INVOKABLE void regeneratePassword();
    Q_INVOKABLE bool apply();
    Q_INVOKABLE void remove(const QString& id); // Asks first.

    // Asks Apply / Don't save / Cancel for an unapplied draft; true when a dialog is shown.
    bool askToLeave(const std::function<void()>& proceed, const std::function<void()>& onInvalid = {});

    Q_INVOKABLE void copy(const QString& text) const;
    // Where programs reach it, and what makes those in a shell use it.
    [[nodiscard]] Q_INVOKABLE QString address(const QString& id) const;
    [[nodiscard]] Q_INVOKABLE QString command(const QString& id, bool hidePassword) const;
    Q_INVOKABLE void openInBrowser(const QString& id) const;

signals:
    void revisionChanged();
    void draftChanged();
    void draftReset();
    void problemChanged();
    void focusField(const QString& field);
    void sortChanged();
    void columnsChanged();

private:
    void readStore();
    void resort();
    void sortIds(QStringList& ids) const;
    void refresh(const QString& id);
    void load(const QString& id);
    void loadNew();
    void closeEditor();
    void discardDraft();
    void confirmLeave(const std::function<void()>& proceed);
    void askToApplyBeforeStart(const std::function<void()>& start);
    void clearProblem();
    bool fail(const QString& field, const QString& message);
    void ensureDraftPassword();
    [[nodiscard]] QVariantMap settingsMap(const QString& id, const Tunnel& tunnel, const QString& secret) const;
    [[nodiscard]] QString listenText(const Tunnel& tunnel) const;
    [[nodiscard]] QString toText(const Tunnel& tunnel) const;
    [[nodiscard]] QString status(const QString& id) const;
    [[nodiscard]] QString serverName(const Tunnel& tunnel) const;
    [[nodiscard]] window_system::WindowId window() const;

    window_system::WindowManager& windows_;
    Tunnels& tunnels_;
    SessionCatalog& catalog_;
    SharedTableState& tableState_;
    window_system::PaneId pane_;
    QStringList ids_; // In the order of the table.
    QHash<QString, QDeadlineTimer> retries_;
    QTimer clock_;
    int revision_ = 0;

    bool editing_ = false;
    QString selected_; // Empty while creating a new tunnel or closed.
    QVariantMap baseline_;
    QByteArray savedBytes_;
    QVariantMap draft_;
    bool dirty_ = false;
    QString problem_;
    QString problemField_;
    quint64 askingDialog_ = 0;
};

} // namespace muxora
