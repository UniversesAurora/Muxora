#pragma once

#include "sessions/session_catalog.hpp"
#include "sessions/session_import.hpp"
#include "sessions/session_tree.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QAbstractListModel>
#include <QVariantMap>
#include <thread>

namespace muxora {

class ConfigEditor;

// The sessions as the page in the workspace shows them, line by line, and
// what the user can do with the one that is selected.
class SessionsPage final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY currentChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)

public:
    enum class Kind { Group, Folder, Session, Host };
    using Open = std::function<void(const QString& reference, bool window)>;

    SessionsPage(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, SessionCatalog& catalog,
                 ConfigEditor& hosts, Open open, QObject* parent = nullptr);

    // For the page to show.
    [[nodiscard]] static QVariantMap texts();
    // `at` finds the page that a command is about.
    static void addCommands(window_system::WindowManager& windows, SessionCatalog& catalog, ConfigEditor& hosts, const QString& contentType,
                            const std::function<SessionsPage*(const window_system::CommandContext&)>& at);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int current() const { return current_; } // -1: none.
    void setCurrent(int row);
    [[nodiscard]] QString filter() const { return filter_; }
    void setFilter(const QString& filter);
    [[nodiscard]] QString problem() const { return catalog_.problems().join(u'\n'); }

    // Of the current line. Opens a session or host, and opens or closes a folder.
    Q_INVOKABLE void activate();
    Q_INVOKABLE void connectQuickly();
    void openAll(); // In a folder.
    void openInWindow();
    Q_INVOKABLE void create();
    void edit();
    void copy();
    void addFolder();
    void rename();
    void renameHost();
    void move();
    Q_INVOKABLE void remove(); // A host only once that is allowed.
    void restore();

signals:
    void currentChanged();
    void filterChanged();
    void problemChanged();

private:
    struct Row {
        Kind kind;
        QString name;
        QString reference; // Of a session or host.
        QString address;
        session_tree::Path path; // Of a session or folder.
        QString key; // Tells it from others while names stay.
        bool open = true;
    };

    void read();
    void addRows(const QList<session_tree::Node>& nodes, const session_tree::Path& path);
    [[nodiscard]] const Row* row() const { return current_ < 0 ? nullptr : &rows_[current_]; }
    [[nodiscard]] bool is(std::initializer_list<Kind> kinds) const;
    [[nodiscard]] session_tree::Path folder() const; // The one that the current line is in or is.
    // Not when `tree` is not what is there any more.
    void change(QList<session_tree::Node> tree, const std::function<void(QList<session_tree::Node>&)>& change);
    void nameFolder(const QString& title, const QString& name, const std::function<void(const QString&)>& named);
    // A new one without an ID.
    static void edit(window_system::WindowManager& windows, SessionCatalog& catalog, const AppSessionStore::Session& session,
                     const session_tree::Path& folder = {});
    void chooseImport();
    void importFrom(const QString& program);
    void import(const QString& program, const session_import::Result& found);
    static void tell(window_system::WindowManager& windows, const QString& problem);

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    SessionCatalog& catalog_;
    ConfigEditor& hosts_; // Changes those of the OpenSSH configuration.
    Open open_;
    QList<Row> rows_;
    int current_ = -1;
    QString filter_;
    QSet<QString> closed_; // Keys of folders.
    std::jthread copying_;
};

} // namespace muxora
