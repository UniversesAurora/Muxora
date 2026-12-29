#pragma once

#include "common/background_jobs.hpp"
#include "file_masks.hpp"
#include "file_place.hpp"

#include <QAbstractListModel>
#include <QCollator>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <optional>
#include <vector>

namespace muxora {

// One folder as a view shows it: sorted, filtered, with a selection, and the
// way that led there. All work with files is done in the background, one
// thing after the other.
class FileBrowser final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString place READ placeId NOTIFY folderChanged)
    Q_PROPERTY(QString address READ address NOTIFY folderChanged)
    Q_PROPERTY(QStringList names READ names NOTIFY folderChanged) // Of the folder and those above, from the top.
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY folderChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY folderChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY stateChanged) // Why there is no list.
    Q_PROPERTY(int current READ current NOTIFY selectionChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(quint64 selectedSize READ selectedSize NOTIFY selectionChanged)
    Q_PROPERTY(bool canRestoreSelection READ canRestoreSelection NOTIFY selectionChanged)
    Q_PROPERTY(quint64 shownSize READ shownSize NOTIFY viewChanged)
    Q_PROPERTY(int filteredCount READ filteredCount NOTIFY viewChanged)
    Q_PROPERTY(int hiddenCount READ hiddenCount NOTIFY viewChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY viewChanged)
    Q_PROPERTY(QString filterProblem READ filterProblem NOTIFY viewChanged) // Why it is not one, when it looks like masks.
    Q_PROPERTY(bool showsHidden READ showsHidden WRITE setShowsHidden NOTIFY viewChanged)
    Q_PROPERTY(bool wantsLinkTargets READ wantsLinkTargets WRITE setWantsLinkTargets NOTIFY viewChanged)
    Q_PROPERTY(int sortedBy READ sortedBy NOTIFY viewChanged)
    Q_PROPERTY(bool descending READ descending NOTIFY viewChanged)

public:
    enum Column { Name, Size, Modified, Permissions, Owner, Extension, Group, Type, LinkTarget };
    Q_ENUM(Column)
    enum Role { NameRole = Qt::UserRole, FileNameRole, KindRole, IsFolderRole, LocalPathRole, SizeRole, ModifiedRole, PermissionsRole, OwnerRole, SelectedRole,
                ExtensionRole, GroupRole, TypeRole, LinkTargetRole };
    enum Select { Only, Toggle, Range };
    Q_ENUM(Select)

    // Without a folder it starts where the place does.
    FileBrowser(std::shared_ptr<FilePlace> place, const FilePath& folder, QObject* parent = nullptr);
    ~FileBrowser() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] const std::shared_ptr<FilePlace>& place() const { return place_; }
    [[nodiscard]] QString placeId() const { return place_->id(); }
    void setPlace(std::shared_ptr<FilePlace> place, const FilePath& folder = {}, const QByteArray& select = {}); // Without one, to where it starts.
    [[nodiscard]] const FilePath& folder() const { return folder_; }
    [[nodiscard]] QString address() const { return place_->text(folder_); }
    [[nodiscard]] QStringList names() const;
    [[nodiscard]] bool busy() const { return listing_ || changes_ > 0; }
    [[nodiscard]] const QString& problem() const { return problem_; }

    void open(const FilePath& folder, const QByteArray& select = {});
    // What the user has typed: also "~" and relative ones. Of a file it shows
    // the folder.
    Q_INVOKABLE void openAddress(const QString& text);
    // A folder; tells about a file with activated().
    Q_INVOKABLE void activate(int row);
    [[nodiscard]] Q_INVOKABLE bool isFolderAt(int row) const { return isFolder(entries_[size_t(shown_[size_t(row)])].info); }
    Q_INVOKABLE void back() { travel(-1); }
    Q_INVOKABLE void forward() { travel(1); }
    Q_INVOKABLE void up(int levels = 1);
    Q_INVOKABLE void refresh();
    // The folders beside the one so many levels up; besideFound() tells them.
    Q_INVOKABLE void findBeside(int levels);
    Q_INVOKABLE void openBeside(int index) { open(beside_.at(index)); }
    [[nodiscard]] bool canGoBack() const { return position_ > 0; }
    [[nodiscard]] bool canGoForward() const { return position_ + 1 < way_.size(); }

    [[nodiscard]] const QString& filter() const { return filter_; }
    void setFilter(const QString& filter);
    [[nodiscard]] const QString& filterProblem() const { return filterProblem_; }
    [[nodiscard]] bool showsHidden() const { return showsHidden_; }
    void setShowsHidden(bool shows);
    [[nodiscard]] bool wantsLinkTargets() const { return wantsLinkTargets_; }
    void setWantsLinkTargets(bool wants);
    [[nodiscard]] int sortedBy() const { return column_; }
    [[nodiscard]] bool descending() const { return descending_; }
    // The other way round when it is that one already. The largest and the newest come first.
    Q_INVOKABLE void sortBy(int column);
    void setSort(Column column, bool descending);

    [[nodiscard]] int current() const; // -1: none.
    [[nodiscard]] int rowOf(const QByteArray& name) const; // -1: not shown.
    [[nodiscard]] QByteArrayList allNames() const; // Also of those that are not shown.
    [[nodiscard]] int selectedCount() const { return int(selected_.size()); }
    [[nodiscard]] quint64 selectedSize() const;
    [[nodiscard]] quint64 shownSize() const { return shownSize_; }
    [[nodiscard]] int filteredCount() const { return int(entries_.size() - shown_.size()) - hiddenCount_; }
    [[nodiscard]] int hiddenCount() const { return hiddenCount_; }
    [[nodiscard]] bool canRestoreSelection() const { return !savedSelection_.isEmpty(); }
    // The single selected entry in O(1), or null unless exactly one item is selected.
    [[nodiscard]] const FileInfo* singleSelected() const;
    [[nodiscard]] QList<FileInfo> selected() const; // In the order shown.
    [[nodiscard]] QList<FilePath> selectedPaths() const;
    Q_INVOKABLE void select(int row, int how);
    // Applies a rubber-band selection; `ranges` has the first and the last row
    // of each part. `start` snapshots the selection before Shift (add) or
    // Ctrl (invert) adjustments; `current` is the row at the dragged end, or -1.
    Q_INVOKABLE void selectBand(const QList<int>& ranges, int modifiers, bool start, int current = -1);
    Q_INVOKABLE void cancelBand();
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void selectNone();
    void selectNames(const QSet<QByteArray>& names);
    // By masks for files, folders or both. Returns what is wrong with them.
    Q_INVOKABLE QString selectMatching(const QString& mask, bool select = true);
    Q_INVOKABLE void selectSameExtension(bool select = true); // As the current one.
    Q_INVOKABLE void invertSelection();
    // As it was before something was taken out of it, in the same folder.
    Q_INVOKABLE void restoreSelection();
    // To go through a list with one key.
    Q_INVOKABLE void toggleCurrentAndAdvance();
    // The first after the current one that starts with this.
    Q_INVOKABLE void find(const QString& start);

    // Changes files in the background, then shows the folder again with
    // `select` selected. `place` is where the files are that are meant: by the
    // time the user has answered a question this may show another computer.
    using Change = std::function<bool(FileSystem& files, const std::stop_token& stop, FileError* error)>;
    void change(const std::shared_ptr<FilePlace>& place, Change change, const QByteArray& select = {});

signals:
    void folderChanged();
    void stateChanged();
    void selectionChanged();
    void viewChanged();
    void activated(const muxora::FilePath& file);
    void changed(const QString& place); // By change(), at least in part.
    void changeFailed(const QString& text);
    void besideFound(const QStringList& names, int current); // For openBeside().

private:
    struct Entry {
        FileInfo info;
        QString name;
        QCollatorSortKey key;
        QString linkTarget;
    };
    struct Listing;

    void travel(int by);
    void go(const FilePath& folder, const QByteArray& select = {}); // Without a place in the way.
    void list(const FilePath& folder, bool keepsOld);
    void take(std::vector<Entry> entries, bool replaces);
    void found();
    void sortEntries();
    void filterEntries();
    void arrange() { sortEntries(); filterEntries(); }
    void rearrange(bool resort = true); // For what is shown and in which order; the files are the same.
    void keepShownSelected();
    void selectWhere(const std::function<bool(const Entry&)>& meant, bool select);
    void setSelected(QSet<QByteArray> names);
    void tellSelection();
    [[nodiscard]] bool isFolder(const FileInfo& info) const;
    [[nodiscard]] const QByteArray& nameAt(int row) const;
    [[nodiscard]] QStringView extensionOf(const Entry& entry) const;
    [[nodiscard]] QString typeOf(const Entry& entry) const;
    void fetchLinkTargets();
    void inBackground(const std::shared_ptr<FilePlace>& place, std::function<void(FileSystem* files, const std::stop_token& stop, FileError error)> work);

    std::shared_ptr<FilePlace> place_;
    std::shared_ptr<FileSystem> files_; // Holds the connection for as long as this is shown.
    FilePath folder_;
    QList<FilePath> way_;
    int position_ = -1;
    int wayChanges_ = 0; // How often the user went somewhere.

    std::vector<Entry> entries_; // Sorted.
    std::vector<int> shown_;     // Of those.
    QHash<QByteArray, int> rows_; // Of those shown.
    quint64 shownSize_ = 0;
    int hiddenCount_ = 0;
    std::shared_ptr<Listing> listing_; // While there is one.
    int changes_ = 0; // Under way.
    QString problem_;

    QString filter_;
    std::optional<FileMasks> masks_; // When it is some.
    QString filterProblem_;
    bool showsHidden_ = false;
    bool wantsLinkTargets_ = false;
    bool linkTargetsLoaded_ = false;
    mutable QHash<QString, QString> typeCache_;
    Column column_ = Name;
    bool descending_ = false;

    QSet<QByteArray> selected_;
    QSet<QByteArray> savedSelection_;
    QSet<QByteArray> bandBase_;
    QByteArray bandCurrent_;
    QByteArray bandAnchor_;
    QByteArray current_;
    QByteArray anchor_; // Where a range starts.
    QByteArray selectNext_; // Once the list is there.

    QList<FilePath> beside_;
    quint64 besideRequest_ = 0;

    QTimer idle_;
    BackgroundJobs jobs_;
};

} // namespace muxora
