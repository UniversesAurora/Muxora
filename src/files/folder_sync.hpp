#pragma once

#include "common/background_jobs.hpp"
#include "directory_compare.hpp"
#include "transfer_queue.hpp"
#include "watched_tree.hpp"

#include <QSet>

namespace muxora {

// Two folders that are to have the same in them: finds out what differs, does
// what the user has chosen of it, and keeps one like the other.
class FolderSync final : public QObject {
    Q_OBJECT

public:
    struct Side {
        std::shared_ptr<FilePlace> place;
        FilePath folder;
    };
    using Copy = std::function<quint64(const TransferQueue::Request&)>; // Adds it to the queue.

    FolderSync(Side left, Side right, TransferQueue& queue, Copy copy, QObject* parent = nullptr);

    void compare(const CompareOptions& options);
    void stopComparing() { comparing_.request_stop(); }

    // The steps as they are to be done; those with a conflict are left out.
    // Copies are for the queue. What is removed here goes to the recycle bin.
    void apply(const QList<CompareStep>& steps, const QString& exclude = {});

    [[nodiscard]] const Side& left() const { return left_; }
    [[nodiscard]] const Side& right() const { return right_; }
    // Has to be of this computer.
    [[nodiscard]] const Side& source(const CompareOptions& options) const { return options.direction == CompareOptions::Direction::ToLeft ? right_ : left_; }
    // Does now what a comparison finds, and again whenever something changes
    // in the source. Returns whether that can be watched.
    bool keep(const CompareOptions& options);
    void stopKeeping();
    [[nodiscard]] bool keeping() const { return tree_ != nullptr; }

signals:
    void reading(const QString& folder);
    void compared(const QList<muxora::CompareStep>& steps);
    void failed(const QString& text); // To compare or to remove. Empty: stopped.
    void removed();
    void keepingStopped(); // The folder is gone.

private:
    void keepUp();

    const Side left_;
    const Side right_;
    TransferQueue& queue_;
    const Copy copy_;
    std::stop_source comparing_;

    std::unique_ptr<WatchedTree> tree_;
    CompareOptions options_;
    QTimer settle_;
    QSet<FilePath> changed_; // Folders of the source, without those in them,
    bool all_ = false;       // or everything.
    QSet<quint64> copying_;
    std::shared_ptr<BackgroundJobs> looking_;

    BackgroundJobs jobs_; // The last one, to go first.
};

} // namespace muxora
