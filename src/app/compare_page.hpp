#pragma once

#include "files/folder_sync.hpp"

#include <window_system/window_manager.hpp>

#include <QAbstractListModel>
#include <QVariantMap>

namespace muxora {

// Two folders compared, as the page in the workspace shows it: a row for each
// difference, and what is to be done about it.
class ComparePage final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString leftText READ leftText CONSTANT)
    Q_PROPERTY(QString rightText READ rightText CONSTANT)
    Q_PROPERTY(int direction READ direction WRITE setDirection NOTIFY optionsChanged)
    Q_PROPERTY(int by READ by WRITE setBy NOTIFY optionsChanged)
    Q_PROPERTY(bool removeExtra READ removeExtra WRITE setRemoveExtra NOTIFY optionsChanged)
    Q_PROPERTY(bool canKeep READ canKeep NOTIFY optionsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool keeping READ keeping NOTIFY stateChanged)
    Q_PROPERTY(QString message READ message NOTIFY stateChanged)
    Q_PROPERTY(int chosen READ chosen NOTIFY stateChanged)
    Q_PROPERTY(QString sortRole READ sortRole NOTIFY sortChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending NOTIFY sortChanged)
    Q_PROPERTY(QVariantList columns READ columns NOTIFY columnsChanged)

public:
    static inline const QString contentType = QStringLiteral("compare");

    ComparePage(window_system::WindowManager& windows, window_system::PaneId pane, std::unique_ptr<FolderSync> sync,
                QString leftText, QString rightText, QString runtimeFile = {});

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] QString leftText() const { return leftText_; }
    [[nodiscard]] QString rightText() const { return rightText_; }
    [[nodiscard]] int direction() const { return int(options_.direction); }
    void setDirection(int direction);
    [[nodiscard]] int by() const { return int(options_.by); }
    void setBy(int by);
    [[nodiscard]] bool removeExtra() const { return options_.removeExtra; }
    void setRemoveExtra(bool removes);
    // One side is to become like a folder of this computer.
    [[nodiscard]] bool canKeep() const;
    [[nodiscard]] bool busy() const { return busy_; }
    [[nodiscard]] bool keeping() const { return sync_->keeping(); }
    [[nodiscard]] QString message() const { return message_; }
    [[nodiscard]] int chosen() const; // Rows with something to do.
    [[nodiscard]] QString sortRole() const { return sortRole_; }
    [[nodiscard]] bool sortDescending() const { return sortDescending_; }
    [[nodiscard]] QVariantList columns() const { return columns_; }

    Q_INVOKABLE void compare();
    Q_INVOKABLE void stop() { sync_->stopComparing(); }
    Q_INVOKABLE void change(int row); // To the next that could be done there.
    Q_INVOKABLE void apply();         // Asks before it removes something.
    Q_INVOKABLE void setKeeping(bool keeps);
    Q_INVOKABLE void sortBy(const QString& role, bool descending);
    Q_INVOKABLE void setColumns(const QVariantList& columns);

signals:
    void optionsChanged();
    void stateChanged();
    void sortChanged();
    void columnsChanged();

private:
    struct Row {
        CompareStep step;
        bool wanted = true;
    };
    void setOptions(const CompareOptions& options);
    void clear();
    void sort();
    void tell(const QString& message);
    void ask(const QString& text, const QString& accept, std::function<void()> then);
    void applyNow();

    window_system::WindowManager& windows_;
    const window_system::PaneId pane_;
    const std::unique_ptr<FolderSync> sync_;
    const QString leftText_;
    const QString rightText_;
    const QString runtimeFile_;
    CompareOptions options_;
    QList<Row> rows_;
    bool busy_ = false;
    QString message_;
    QString sortRole_;
    bool sortDescending_ = false;
    QVariantList columns_;
};

} // namespace muxora
