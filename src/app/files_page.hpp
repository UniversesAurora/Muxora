#pragma once

#include "files/directory_tree.hpp"
#include "files/file_browser.hpp"
#include "files/offered_files.hpp"
#include "files/transfer_queue.hpp"
#include "table_state.hpp"

#include <window_system/quick_workspace.hpp>
#include <window_system/window_manager.hpp>

#include <QUrl>
#include <QVariantMap>
#include <array>
#include <optional>

class QMimeData;

namespace muxora {

struct FileBookmark;

// What all views of files have in common.
struct FileServices {
    window_system::WindowManager& windows;
    window_system::QuickWorkspace& workspace;
    // As the settings say when the request asks what to do with files that exist.
    std::function<quint64(TransferQueue::Request)> copy;
    std::function<std::shared_ptr<FilePlace>(const QString& id)> place; // Null: not there any more.
    std::function<QVariantList()> places; // {text, value}, for the user to choose from.
    // `asText`: with the text editor in any case, or else as fits the file.
    std::function<void(const std::shared_ptr<FilePlace>&, const FilePath&, bool asText)> open;
    std::function<void(const std::shared_ptr<FilePlace>&, const FilePath&)> openTerminal;
    std::function<void(const FileBrowser& left, const FileBrowser& right)> compare;
    // Shared view and column choices, kept across pages and restarts.
    std::function<QString()> lastView;
    std::function<void(const QString& mode)> rememberView;
    std::function<QVariantList()> columns;
    std::function<void(const QVariantList& columns)> saveColumns;
    std::function<std::pair<QString, bool>()> lastSort;
    std::function<void(const QString& role, bool descending)> rememberSort;
    std::function<QStringList()> recentMasks;
    std::function<void(const QString& mask)> rememberMask;
    SharedTableState* searchTable = nullptr;
    // Enqueues a transfer with the exact options in the request.
    std::function<quint64(TransferQueue::Request)> transfer;
    // Opens a read-only copy in the editor without watching or uploading.
    std::function<void(const std::shared_ptr<FilePlace>&, const FilePath&)> view;
    // Opens a Find Files page starting at this folder.
    std::function<void(const FileBrowser& from)> search;
    // Opens or activates a Files page at `target`'s folder and selects it.
    std::function<void(const QString& placeId, const FilePath& target)> reveal;
    // Refreshes open file views showing `placeId`.
    std::function<void(const QString& placeId)> refreshPlace;
};

// One or two folders as a page in the workspace shows them, and what the user
// can do with what is selected there.
class FilesPage final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject* left READ left NOTIFY sidesChanged)
    Q_PROPERTY(QObject* right READ right NOTIFY sidesChanged) // Null: only one is shown.
    Q_PROPERTY(QVariantList places READ places NOTIFY placesChanged)
    Q_PROPERTY(int active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QString leftView READ leftView NOTIFY viewsChanged)
    Q_PROPERTY(QString rightView READ rightView NOTIFY viewsChanged)
    Q_PROPERTY(QVariantList columns READ columns NOTIFY columnsChanged)
    Q_PROPERTY(QString sizeFormat READ sizeFormat NOTIFY sizeFormatChanged)
    Q_PROPERTY(double splitRatio MEMBER splitRatio_ NOTIFY splitRatioChanged)
    Q_PROPERTY(double treeWidth MEMBER treeWidth_ NOTIFY treeWidthChanged)
    Q_PROPERTY(bool syncBrowsing READ syncBrowsing NOTIFY syncBrowsingChanged)
    Q_PROPERTY(bool treeVisible READ treeVisible NOTIFY treeChanged)
    Q_PROPERTY(QObject* tree READ tree CONSTANT)

public:
    static inline const QString contentType = QStringLiteral("files");
    static inline const QString dragType = QStringLiteral("application/x-muxora-files");

    FilesPage(const FileServices& services, window_system::PaneId pane);

    // For a tab that starts there. `follows`: the pane of a terminal.
    [[nodiscard]] static QVariantMap stateFor(const QString& place, const FilePath& folder, window_system::PaneId follows = {});
    [[nodiscard]] static bool isValidView(const QString& mode);
    [[nodiscard]] static bool isValidSortRole(const QString& role);
    [[nodiscard]] static QVariantList normalizeColumns(const QVariantList& columns);
    // Selection end when renaming: excludes the extension for ordinary files,
    // selects all for folders and leading-dot names like ".bashrc".
    [[nodiscard]] static int renameSelectionEnd(const QString& name, bool isFolder);
    // `at` finds the page that a command is about.
    static void addCommands(window_system::WindowManager& windows,
                            const std::function<FilesPage*(const window_system::CommandContext&)>& at);

    [[nodiscard]] FileBrowser* left() const { return sides_[0].get(); }
    [[nodiscard]] FileBrowser* right() const { return sides_[1].get(); }
    [[nodiscard]] int active() const { return active_; }
    void setActive(int side);
    [[nodiscard]] QString leftView() const { return views_[0]; }
    [[nodiscard]] QString rightView() const { return views_[1]; }
    Q_INVOKABLE void setView(int side, const QString& mode);
    [[nodiscard]] QVariantList columns() const;
    Q_INVOKABLE void setColumns(const QVariantList& columns);
    [[nodiscard]] Q_INVOKABLE QString sortRoleFor(int column) const;
    Q_INVOKABLE void sortByRole(int side, const QString& role);
    Q_INVOKABLE void setSortDescending(int side, bool descending);
    // Renames the one selected file in its place: {row, name, chosen}, the
    // length of what is selected of the name at first; empty if there is none.
    Q_INVOKABLE QVariantMap beginRename(int side);
    [[nodiscard]] Q_INVOKABLE int renamedRow(int side) const; // -1 once it is gone
    [[nodiscard]] Q_INVOKABLE QString renameProblem(int side, const QString& name) const;
    Q_INVOKABLE void finishRename(int side, const QString& name);

    [[nodiscard]] QVariantList places() const { return services_.places(); }
    Q_INVOKABLE void setPlace(int side, const QString& id) { setPlace(side, id, {}); }
    void setPlace(int side, const QString& id, const FilePath& folder, const QByteArray& select = {});
    [[nodiscard]] Q_INVOKABLE QString sizeText(qint64 bytes) const { return sizeText(bytes, services_.windows); }
    // As the user wants sizes of files.
    static QString sizeText(qint64 bytes, window_system::WindowManager& windows);
    [[nodiscard]] QString sizeFormat() const;
    [[nodiscard]] double splitRatio() const { return splitRatio_; }
    Q_INVOKABLE void save();
    [[nodiscard]] bool syncBrowsing() const { return synced_.has_value(); }
    [[nodiscard]] bool treeVisible() const { return treeVisible_; }
    [[nodiscard]] DirectoryTreeModel* tree() { return &tree_; }
    Q_INVOKABLE void setTreeShown(bool shown);
    Q_INVOKABLE void toggleTree();
    Q_INVOKABLE void openFromTree(int row);
    Q_INVOKABLE void dropOnTree(int row, const QList<QUrl>& urls, const QByteArray& ours);
    void pasteMime(const QMimeData* data);
    [[nodiscard]] Q_INVOKABLE QString timeText(qint64 seconds) const;
    [[nodiscard]] Q_INVOKABLE QString permissionsText(quint32 permissions) const;

    // What is selected there, for dragging and for the clipboard.
    [[nodiscard]] Q_INVOKABLE QVariantMap dragged(int side) const;
    // Lets other programs take them too, until the mouse button is let go. Only
    // needed for those of a server: returns whether they are.
    Q_INVOKABLE bool dragFromServer(int side) const;
    // Onto a folder in the list, or with -1 into the one that is shown.
    Q_INVOKABLE void drop(int side, int row, const QList<QUrl>& urls, const QByteArray& ours);
    Q_INVOKABLE void uploadFiles(const QList<QUrl>& files);
    Q_INVOKABLE void downloadTo(const QUrl& folder);
    Q_INVOKABLE void toggleOther();

    // Views of a folder; without one, of any folder there.
    void refreshWhere(const QString& place, const std::optional<FilePath>& folder, const FileBrowser* except = nullptr);
    // Opens `target`'s parent folder in the active side and selects `target`.
    void reveal(const QString& placeId, const FilePath& target);

signals:
    void changed(const QString& place, const muxora::FileBrowser* from); // Files, by the user.
    void sidesChanged();
    void placesChanged();
    void activeChanged();
    void viewsChanged();
    void columnsChanged();
    void sizeFormatChanged();
    void splitRatioChanged();
    void treeWidthChanged();
    void syncBrowsingChanged();
    void treeChanged();
    void filesWanted();  // The page asks which to upload,
    void folderWanted(); // and into which one to download,
    void addressWanted(); // and for the path of a folder in the active view,
    void renameWanted();  // and to rename the single selected item in place.

private:
    // Some files of a place, on their way from one view to another.
    struct Files {
        std::shared_ptr<FilePlace> place;
        QList<FilePath> paths;
        bool cut = false;
    };
    using Method = void (FilesPage::*)();
    struct Action;

    [[nodiscard]] FileBrowser& browser() const { return *sides_[size_t(active_)]; }
    [[nodiscard]] QVariantMap state() const;
    void addSide(int side, const QString& place, const FilePath& folder);
    void follow(const window_system::PaneId& changed);
    void tell(const QString& text) const;
    [[nodiscard]] window_system::WindowId window() const;
    [[nodiscard]] Files filesFrom(const QList<QUrl>& urls, const QByteArray& ours) const;
    void dropIntoFolder(int side, const FilePath& folder, const QList<QUrl>& urls, const QByteArray& ours);
    // `target` does it, and shows the folder; `place` is where that is.
    void put(const Files& files, FileBrowser& target, const std::shared_ptr<FilePlace>& place, const FilePath& folder);
    void moveInPlace(FileBrowser& target, const std::shared_ptr<FilePlace>& place, const QList<FilePath>& paths, const FilePath& folder);
    static bool moveEntries(FileSystem& files, const std::shared_ptr<FilePlace>& place, const QList<FilePath>& paths,
                            const FilePath& folder, const std::function<quint64(TransferQueue::Request)>& copy,
                            const std::stop_token& stop, FileError* error);
    void copy(const Files& files, const std::shared_ptr<FilePlace>& target, const FilePath& folder);
    [[nodiscard]] OfferedFiles offered(int side) const;
    void toClipboard(bool cut) const;
    // Asks for a name and gives it to `make`, which works in the background.
    void askForName(const QString& title, const QString& name,
                    std::function<bool(FileSystem&, const FilePath&, FileError*)> make);

    void goBack() { browser().back(); }
    void goForward() { browser().forward(); }
    void goUp() { browser().up(); }
    void goTo() { emit addressWanted(); }
    void refresh() { browser().refresh(); }
    void open();
    void edit();
    void makeFolder();
    void makeFile();
    void makeLink();
    void rename();
    void remove() { askToRemove(!elsewhere()); } // There is no recycle bin then.
    void removeForGood() { askToRemove(false); }
    void askToRemove(bool trash);
    void changeProperties();
    void copyFiles() { toClipboard(false); }
    void cutFiles() { toClipboard(true); }
    void paste();
    void copyPath();
    void selectAll() { browser().selectAll(); }
    void showHidden();
    // On a server or a share, such as the files of WSL.
    [[nodiscard]] bool elsewhere() const;
    void upload() { emit filesWanted(); }
    void download();
    void chooseDownload() { emit folderWanted(); }
    void copyToOther();
    void compare() { services_.compare(*left(), *right()); }
    void toggleFollowing();
    void openTerminal();
    void addBookmark();
    void goToBookmark();
    void openBookmark(const FileBookmark& chosen);
    bool openBookmark(const QString& name);
    bool openBookmarkCommand(const window_system::CommandContext& context);
    void viewLargeIcons();
    void viewSmallIcons();
    void viewList();
    void viewDetails();
    void viewThumbnails();
    void nextView();
    // Defined in files_panes.cpp.
    void show(int side, const QString& place, const FilePath& folder);
    void stopSync();
    void syncTree();
    void onFolderChanged(int side);
    bool applyMask(FileBrowser& side, const QString& raw, bool select);
    void askMask(bool select);
    bool matchCommand(const window_system::CommandContext& context, bool select);
    bool selectMatchingCommand(const window_system::CommandContext& context);
    bool unselectMatchingCommand(const window_system::CommandContext& context);
    void invertSelection() { browser().invertSelection(); }
    void restoreSelection() { browser().restoreSelection(); }
    void selectSameExtension() { browser().selectSameExtension(true); }
    void unselectSameExtension() { browser().selectSameExtension(false); }
    void toggleCurrentAndAdvance() { browser().toggleCurrentAndAdvance(); }
    void selectNone() { browser().selectNone(); }
    void swapSides();
    void openOtherFolder();
    void openInOther();
    void toggleSyncBrowsing();
    void selectDifferent();
    void goHome();
    void goRoot();
    void openInExplorer();
    void view();
    void duplicate();
    void moveTo();
    void moveToOther();
    void downloadAndDelete();
    void editLink();
    void search() { services_.search(browser()); }
    void transferWith();

    const FileServices services_;
    const window_system::PaneId pane_;
    std::array<std::unique_ptr<FileBrowser>, 2> sides_;
    std::array<QString, 2> views_;
    std::array<FilePath, 2> renaming_;
    int active_ = 0;
    window_system::PaneId follows_; // A terminal.
    bool following_ = false;
    double splitRatio_ = 0.5;
    double treeWidth_ = 200;
    std::optional<std::array<FilePath, 2>> synced_;
    bool treeVisible_ = false;
    DirectoryTreeModel tree_;
    BackgroundJobs compareJobs_;
    BackgroundJobs jobs_;
};

} // namespace muxora
