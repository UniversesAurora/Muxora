#pragma once

#include "files/transfer_queue.hpp"

#include <glass_ui/list_model.hpp>
#include <window_system/window_manager.hpp>

#include <functional>


namespace muxora {

// The transfers as the page in the workspace shows them, and what the user can
// do with the one that is selected.
class TransfersPage final : public glass_ui::ListModel {
    Q_OBJECT
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY currentChanged)
    Q_PROPERTY(bool allPaused READ allPaused NOTIFY refreshed)

public:
    static inline const QString contentType = QStringLiteral("transfers");

    using PlaceName = std::function<QString(const QString& id)>;

    TransfersPage(window_system::WindowManager& windows, TransferQueue& transfers, PlaceName placeName);

    static void addCommands(window_system::WindowManager& windows,
                            const std::function<TransfersPage*(const window_system::CommandContext&)>& at);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int current() const; // -1: none.
    void setCurrent(int row);
    [[nodiscard]] bool allPaused() const { return transfers_.allPaused(); }

    Q_INVOKABLE void toggle(); // Pauses it, or goes on.
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void pauseAll() { transfers_.pauseAll(!allPaused()); }
    Q_INVOKABLE void removeDone() { transfers_.removeDone(); }
    void moveFirst() { transfers_.moveTo(current_, 0); }
    void moveLast() { transfers_.moveTo(current_, rowCount()); }
    void showFailures();
    void refresh();

signals:
    void currentChanged();
    void refreshed();

private:
    [[nodiscard]] const TransferQueue::Status* selected() const;

    window_system::WindowManager& windows_;
    TransferQueue& transfers_;
    PlaceName placeName_;
    QList<TransferQueue::Status> shown_;
    quint64 current_ = 0;
};

} // namespace muxora
