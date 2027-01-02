#pragma once

#include "sessions/recent_servers.hpp"
#include "sessions/session_catalog.hpp"
#include "sessions/session_import.hpp"
#include "sessions/session_tree.hpp"

#include <glass_ui/list_model.hpp>
#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QPointer>
#include <QVariantMap>
#include <optional>
#include <thread>

namespace muxora {

class AgentControl;
class ConfigEditor;
class TerminalSetup;

// The sessions as the page in the workspace shows them, line by line, and
// what the user can do with the one that is selected.
class SessionsPage final : public glass_ui::ListModel {
    Q_OBJECT
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY currentChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(QString sortOrder READ sortOrder WRITE setSortOrder NOTIFY sortOrderChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)

public:
    enum class Kind { Group, Folder, Session, Host, Local };
    using Open = std::function<void(const QString& reference, bool window)>;
    using SystemOf = std::function<QString(const QString& reference)>; // Empty when it is not known.
    using OpenSettings = std::function<void(const QString& reference)>;
    using SortChanged = std::function<void(const QString& order)>;

    SessionsPage(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, SessionCatalog& catalog,
                 ConfigEditor& hosts, TerminalSetup& terminals, const RecentServers& recent, Open open, SystemOf systemOf,
                 OpenSettings openSettings, const QString& sortOrder = {}, SortChanged onSortChanged = {},
                 AgentControl* agent = nullptr, QObject* parent = nullptr);

    // Also to be called when the system of a server is another one.
    void read();

    // `at` finds the page that a command is about.
    static void addCommands(window_system::WindowManager& windows, SessionCatalog& catalog, ConfigEditor& hosts, const QString& contentType,
                            const std::function<SessionsPage*(const window_system::CommandContext&)>& at,
                            AgentControl* agent = nullptr);

    // For what is there, in lists and tabs.
    [[nodiscard]] static QString symbol(const SessionTarget& target);
    // With the icon that the user chose, or else that of its system.
    [[nodiscard]] static QString symbol(const SessionTarget& target, const QString& icon, const QString& system);
    // Asks for the icon of a session or host.
    static void chooseIcon(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, SessionCatalog& catalog,
                           const QString& reference, const QString& system);
    static bool applyIcon(window_system::WindowManager& windows, SessionCatalog& catalog, const QString& reference, const QString& icon);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int current() const { return current_; } // -1: none.
    void setCurrent(int row);
    [[nodiscard]] QString filter() const { return filter_; }
    void setFilter(const QString& filter);
    [[nodiscard]] QString sortOrder() const { return sortOrder_; }
    void setSortOrder(const QString& order);
    [[nodiscard]] static QString normalizedSortOrder(const QString& order);
    [[nodiscard]] QString problem() const { return catalog_.problems().join(u'\n'); }

    // Of the current line. Opens a session or host, and opens or closes a folder.
    Q_INVOKABLE void activate();
    Q_INVOKABLE void connectQuickly();
    Q_INVOKABLE bool canDrag(int row) const;
    Q_INVOKABLE bool canDrop(int fromRow, int targetRow) const;
    Q_INVOKABLE void dropRow(int fromRow, int targetRow);
    void openAll(); // In a folder.
    void openInWindow();
    Q_INVOKABLE void create();
    Q_INVOKABLE void runNewSession();
    void hostDetails();
    void openHostInEditor();
    void edit();
    void openSettings();
    void toggleFavorite();
    void chooseSort();
    void chooseColor();
    bool applyColor(const QString& colorId);
    void chooseIcon();
    bool applyIcon(const QString& icon);
    void copy();
    void setDefaultLocal();
    void openLocalFolder();
    void hideLocal();
    void addFolder();
    void rename();
    void renameHost();
    void move();
    bool moveToFolder(const QString& folder);
    Q_INVOKABLE void remove(); // A host only once that is allowed.
    void restore();
    bool restoreSession(const QString& id);
    bool startImport(const QString& program, const std::optional<QString>& path = {});

signals:
    void currentChanged();
    void filterChanged();
    void sortOrderChanged();
    void problemChanged();

private:
    struct Row {
        Kind kind;
        QString name;
        QString reference; // Of a session or host.
        QString address;
        QString symbol;
        session_tree::Path path; // Of a session or folder.
        QString key; // Tells it from others while names stay.
        QString colorId;
        QColor color = Qt::transparent;
        bool open = true;
        bool readOnly = false;
        bool favorite = false;
    };

    [[nodiscard]] QColor resolveColor(const QString& colorId) const;
    [[nodiscard]] static QString folderKey(const QList<session_tree::Node>& tree, const session_tree::Path& path);
    void remapClosedFolders(const QList<session_tree::Node>& before, const QList<session_tree::Node>& after,
                            const std::function<std::optional<session_tree::Path>(const session_tree::Path&)>& mapPath);
    bool applyColorTo(const Row& target, const QList<session_tree::Node>& treeBefore, const QString& colorId);

    void addRows(QList<Row>& rows, const QList<session_tree::Node>& nodes, const session_tree::Path& path,
                 const QHash<QString, int>& recentRanks);
    [[nodiscard]] int recentRank(const session_tree::Node& node, const QHash<QString, int>& recentRanks) const;
    [[nodiscard]] std::optional<session_tree::Path> dropDestination(int fromRow, int targetRow) const;
    [[nodiscard]] const Row* row() const { return current_ < 0 ? nullptr : &rows_[current_]; }
    [[nodiscard]] bool is(std::initializer_list<Kind> kinds) const;
    [[nodiscard]] session_tree::Path folder() const; // The one that the current line is in or is.
    // Not when `tree` is not what is there any more.
    // Copies, as both are read again on the way.
    bool moveRow(const QList<session_tree::Node>& before, Row moved, const session_tree::Path& destination);
    bool restoreDeleted(const AppSessionStore::Deleted& item);
    bool change(QList<session_tree::Node> tree, const std::function<void(QList<session_tree::Node>&)>& change);
    void nameFolder(const QString& title, const QString& name, const std::function<void(const QString&)>& named);
    void chooseImport();
    void importFrom(const QString& program);
    bool importFromPath(const QString& program, const QString& path);
    void import(const QString& program, const session_import::Result& found);
    static void tell(window_system::WindowManager& windows, const QString& problem);

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    SessionCatalog& catalog_;
    ConfigEditor& hosts_; // Changes those of the OpenSSH configuration.
    TerminalSetup& terminals_;
    const RecentServers& recent_;
    QPointer<AgentControl> agent_;
    Open open_;
    SystemOf systemOf_;
    OpenSettings openSettings_;
    SortChanged onSortChanged_;
    QList<Row> rows_;
    int current_ = -1;
    QString filter_;
    QString sortOrder_;
    QSet<QString> closed_; // Keys of folders.
    std::optional<std::pair<Kind, QString>> pendingSelection_;
    std::jthread copying_;
};

} // namespace muxora
