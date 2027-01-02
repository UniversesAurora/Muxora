#pragma once

#include "common/system_notifications.hpp"
#include "files/remote_edits.hpp"
#include "files_page.hpp"

#include <QPointer>

class QQmlEngine;

namespace muxora {

class SshSetup;

// Files of this computer and of servers in the workspace: the pages that show
// them, the transfers, and the files of servers that are being edited.
class FilesSetup final : public QObject {
    Q_OBJECT

public:
    // Which transfers were not over is kept in the given directory.
    FilesSetup(window_system::WindowManager& windows, window_system::QuickWorkspace& workspace, SshSetup& ssh, QQmlEngine& engine,
               const QString& stateDirectory, ShowNotification notify = {});

    static void declareSettings(window_system::SettingsRegistry& settings);

    // Null for content that has nothing to do with files.
    [[nodiscard]] QQuickItem* create(const window_system::TabOptions& options, window_system::PaneId pane);
    [[nodiscard]] TransferQueue& transfers() { return transfers_; }
    [[nodiscard]] std::shared_ptr<FilePlace> place(const QString& id);
    [[nodiscard]] QString placeName(const QString& id) const; // For the user.
    // What the user is asked now before it can be reached; empty when nothing.
    [[nodiscard]] QString questionAbout(const QString& place) const;
    void refresh(const QString& place, const std::optional<FilePath>& folder = {}, const FileBrowser* except = nullptr);

    // Those of this computer, as Windows names them.
    void copyHere(const QStringList& files, const QString& folder, bool keepBoth);

    // For the end of the program. Transfers can go on after the next start.
    void stop();

signals:
    void placeAsks(const QString& place);

private:
    [[nodiscard]] QVariantList places() const;
    void useSettings();
    [[nodiscard]] QQuickItem* createComparison(const QVariantMap& state, window_system::PaneId pane);
    void openFrom(const window_system::CommandContext& context);
    void openTerminal(const std::shared_ptr<FilePlace>& place, const FilePath& folder);
    void restoreTransfers();
    void loadViewState();
    void saveViewState() const;
    void rememberView(const QString& mode);
    void setColumns(const QVariantList& columns);
    void rememberSort(const QString& role, bool descending);
    void rememberMask(const QString& mask);
    void showProgress();
    void askAboutExisting();
    void transferFinished(quint64 id);
    void notifyBatchDone();
    void openSearch(const FileBrowser& from);
    void reveal(const QString& placeId, const FilePath& target);

    void open(const std::shared_ptr<FilePlace>& place, const FilePath& file, bool asText);
    void view(const std::shared_ptr<FilePlace>& place, const FilePath& file);
    void show(const QString& file, bool asText);
    void editChanged(quint64 id);
    void ask(quint64 id, window_system::DialogRequest request);

    window_system::WindowManager& windows_;
    window_system::QuickWorkspace& workspace_;
    SshSetup& ssh_;
    QQmlEngine& engine_;
    ShowNotification notify_;
    const QString transfersFile_;
    const QString runtimeFile_;
    SharedTableState compareTable_;
    SharedTableState searchTable_;
    QString lastView_ = QStringLiteral("details");
    QVariantList columns_;
    QString sortRole_ = QStringLiteral("name");
    bool sortDescending_ = false;
    QStringList recentMasks_;
    const std::shared_ptr<FilePlace> local_;
    TransferQueue transfers_;
    RemoteEdits edits_;
    FileServices services_;
    QList<QPointer<FilesPage>> pages_;
    QHash<quint64, bool> asText_; // Of those that are being edited.
    QSet<quint64> asked_; // Which of them a dialog is about.
    bool asking_ = false; // What to do with a file that exists.
    QHash<window_system::PaneId, QByteArray> pendingSelect_; // For a files page opened by Locate.
    int batchDone_ = 0;
    int batchFailed_ = 0;
};

} // namespace muxora
