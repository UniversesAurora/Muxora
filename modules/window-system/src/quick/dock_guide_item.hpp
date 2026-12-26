// SPDX-License-Identifier: MIT
#pragma once

#include "docking/drop_target.hpp"

#include <QQuickItem>
#include <QVariantList>
#include <qqmlintegration.h>

namespace window_system::quick {

// Where a drag can put tabs in one window, over its groups: the squares to
// drop on, and what the one under the pointer does. DockGuides.qml draws it.
class DockGuideItem final : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("")
    // {area, side, atEdge, slim}, `side` an Edge or -1 for the middle.
    Q_PROPERTY(QVariantList squares READ squares NOTIFY squaresChanged FINAL)
    Q_PROPERTY(int selected READ selected NOTIFY selectionChanged FINAL) // -1 for none
    // Empty while nothing would happen.
    Q_PROPERTY(QRectF preview READ preview NOTIFY selectionChanged FINAL)
    Q_PROPERTY(QString caption READ caption NOTIFY selectionChanged FINAL)
public:
    explicit DockGuideItem(QQuickItem* parent = nullptr);
    ~DockGuideItem() override;
    // Global coordinates; a target without a window hides everything.
    void setTarget(const DropTarget& target, int count, bool whole);
    void clear() { setTarget({}, 0, false); }
    // What it shows: the guides and preview in global coordinates of when
    // they were set.
    [[nodiscard]] const DropTarget& target() const { return target_; }

    [[nodiscard]] QVariantList squares() const { return squares_; }
    [[nodiscard]] int selected() const { return selected_; }
    [[nodiscard]] QRectF preview() const { return preview_; }
    [[nodiscard]] QString caption() const { return caption_; }

signals:
    void squaresChanged();
    void selectionChanged();

private:
    DropTarget target_;
    QVariantList squares_;
    int selected_ = -1;
    QRectF preview_;
    QString caption_;
    QQuickItem* view_ = nullptr; // from the first drag on
};

} // namespace window_system::quick
