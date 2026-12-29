#pragma once

#include "common/background_jobs.hpp"
#include "files/file_masks.hpp"
#include "files_page.hpp"

#include <QAbstractListModel>
#include <QUrl>
#include <memory>
#include <vector>

namespace muxora {

// Recursive file search in a folder of this computer or of a server. Results
// stream in batches so hundreds of thousands of matches stay responsive.
class FileSearchPage final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QVariantList places READ places NOTIFY placesChanged)
    Q_PROPERTY(QString place READ placeId NOTIFY criteriaChanged)
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY criteriaChanged)
    Q_PROPERTY(QString mask READ mask WRITE setMask NOTIFY criteriaChanged)
    Q_PROPERTY(QString maskProblem READ maskProblem NOTIFY criteriaChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(int foundCount READ foundCount NOTIFY stateChanged)
    Q_PROPERTY(quint64 skippedFolders READ skippedFolders NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(bool searched READ searched NOTIFY stateChanged)
    Q_PROPERTY(bool stopped READ stopped NOTIFY stateChanged)
    Q_PROPERTY(int current READ current NOTIFY selectionChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(bool hasSelectedFile READ hasSelectedFile NOTIFY selectionChanged)
    Q_PROPERTY(bool elsewhere READ elsewhere NOTIFY criteriaChanged)
    Q_PROPERTY(QString sortRole READ sortRole NOTIFY sortChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending NOTIFY sortChanged)
    Q_PROPERTY(QVariantList columns READ columns NOTIFY columnsChanged)

public:
    static inline const QString contentType = QStringLiteral("fileSearch");

    enum Role { NameRole = Qt::UserRole,
                FolderRole,
                KindRole,
                IsFolderRole,
                LocalPathRole,
                SizeRole,
                ModifiedRole,
                SelectedRole };

    FileSearchPage(const FileServices& services, window_system::PaneId pane);
    ~FileSearchPage() override = default;

    [[nodiscard]] static QVariantMap stateFor(const QString& place, const FilePath& folder);
    // Default "*" matches all; plain text without mask syntax becomes "*text*; *text*/".
    [[nodiscard]] static std::optional<FileMasks> parseMask(const QString& text, QString* error);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] QVariantList places() const { return services_.places(); }
    [[nodiscard]] QString placeId() const { return placeId_; }
    Q_INVOKABLE void setPlace(const QString& id);
    [[nodiscard]] QString folder() const { return folderText_; }
    void setFolder(const QString& folder);
    [[nodiscard]] QString mask() const { return mask_; }
    void setMask(const QString& mask);
    [[nodiscard]] QString maskProblem() const { return maskProblem_; }

    [[nodiscard]] bool busy() const { return searchJob_ != nullptr; }
    [[nodiscard]] int foundCount() const { return int(entries_.size()); }
    [[nodiscard]] quint64 skippedFolders() const { return skippedFolders_; }
    [[nodiscard]] QString error() const { return error_; }
    [[nodiscard]] bool searched() const { return searched_; }
    [[nodiscard]] bool stopped() const { return stopped_; }
    [[nodiscard]] int current() const { return current_; }
    [[nodiscard]] int selectedCount() const { return selectedCount_; }
    [[nodiscard]] bool hasSelectedFile() const;
    [[nodiscard]] bool elsewhere() const;
    [[nodiscard]] QString sortRole() const { return tableState_.sortRole(); }
    [[nodiscard]] bool sortDescending() const { return tableState_.sortDescending(); }
    [[nodiscard]] QVariantList columns() const { return tableState_.columns(); }
    Q_INVOKABLE void setColumns(const QVariantList& columns);

    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void sortBy(const QString& role);
    Q_INVOKABLE void select(int row, int how);
    Q_INVOKABLE void selectBand(const QList<int>& ranges, int modifiers, bool start, int current = -1);
    Q_INVOKABLE void cancelBand();
    Q_INVOKABLE void selectAll() { setAllSelected(true); }
    Q_INVOKABLE void selectNone() { setAllSelected(false); }

    Q_INVOKABLE void activate(int row);
    Q_INVOKABLE void open();
    Q_INVOKABLE void locate();
    Q_INVOKABLE void edit();
    Q_INVOKABLE void download();
    Q_INVOKABLE void chooseDownload() { emit folderWanted(); }
    Q_INVOKABLE void downloadTo(const QUrl& folder);
    Q_INVOKABLE void copyPath();
    Q_INVOKABLE void remove() { askToRemove(!elsewhere()); }
    Q_INVOKABLE void removeForGood() { askToRemove(false); }

    [[nodiscard]] Q_INVOKABLE QString sizeText(qint64 bytes) const;
    [[nodiscard]] Q_INVOKABLE QString timeText(qint64 seconds) const;

signals:
    void placesChanged();
    void criteriaChanged();
    void stateChanged();
    void selectionChanged();
    void sortChanged();
    void columnsChanged();
    void folderWanted();

private:
    struct Entry {
        QByteArray relative;
        qsizetype nameAt = 0; // Start of name after last '/', or 0.
        quint64 size = 0;
        std::optional<qint64> modified;
        FileInfo::Kind kind = FileInfo::Kind::File;
        bool leadsToDirectory = false;
        bool selected = false;

        [[nodiscard]] QByteArray name() const { return relative.sliced(nameAt); }
        [[nodiscard]] QByteArray folder() const { return nameAt > 0 ? relative.first(nameAt - 1) : QByteArray(); }
        [[nodiscard]] bool isFolder() const { return kind == FileInfo::Kind::Directory || leadsToDirectory; }
    };

    [[nodiscard]] window_system::WindowId window() const;
    [[nodiscard]] FilePath fullPath(const Entry& entry) const { return root_.child(entry.relative); }
    [[nodiscard]] int singleSelectedRow() const;
    [[nodiscard]] QList<FilePath> selectedPaths() const;
    void save();
    void clearResults();
    void finish(bool stopped);
    void sort();
    void setAllSelected(bool selected);
    void tellSelection();
    void askToRemove(bool trash);
    void removeDeleted(const QSet<FilePath>& removed);

    const FileServices services_;
    const window_system::PaneId pane_;
    QString placeId_;
    std::shared_ptr<FilePlace> place_;
    FilePath root_;
    QString rootText_;
    QString folderText_;
    quint64 folderEdits_ = 0;
    QString mask_ = QStringLiteral("*");
    QString maskProblem_;

    std::vector<Entry> entries_;
    std::vector<uint8_t> bandBase_;
    int bandCurrent_ = -1;
    int bandAnchor_ = -1;
    int current_ = -1;
    int anchor_ = -1;
    int selectedCount_ = 0;

    bool searched_ = false;
    bool stopped_ = false;
    quint64 skippedFolders_ = 0;
    QString error_;
    std::unique_ptr<SharedTableState> ownedTable_;
    SharedTableState& tableState_;

    std::shared_ptr<BackgroundJobs> searchJob_;
    BackgroundJobs deleteJobs_;
};

} // namespace muxora
