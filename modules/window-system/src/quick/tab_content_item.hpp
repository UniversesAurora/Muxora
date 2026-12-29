// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/layout_model.hpp>

#include <QHash>
#include <QPointer>
#include <QQuickItem>

namespace window_system {
class WindowManager;
}

namespace window_system::quick {

class ContentHost;
class ContentBars;
class ContentColumnItem;
class SplitTreeItem;

inline constexpr auto kBackgroundArea = "backgroundArea";

// One tab's page: its pane tree, each pane's content mounted in a frame
// that the content fills. Pane content belongs to the content host and
// keeps its identity when the tab moves between groups or windows.
class TabContentItem final : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QRectF backgroundArea WRITE setBackgroundArea)
public:
    TabContentItem(WindowManager& manager, ContentHost& host, ContentBars& bars, TabId tab, QQuickItem* parent = nullptr);
    ~TabContentItem() override;
    [[nodiscard]] TabId tab() const { return tab_; }
    // Rebuilds the pane tree from the model and mounts present content.
    void sync();
    // The workspace went while content resized in a sync: the rest of that
    // sync, and this page's teardown, leave the host and manager alone.
    void release() { released_ = true; }
    [[nodiscard]] QSize minimumSize() const;
    // Where the backgrounds go, in the page: below what floats beside it.
    // Content with a property of this name is told its own part of that.
    void setBackgroundArea(const QRectF& area);
    // Global rectangles of the visible panes.
    [[nodiscard]] QHash<PaneId, QRect> paneRects() const;

signals:
    void contextMenuRequested(TabId tab, PaneId pane, QPoint global, QQuickItem* source, QRect anchor = {});

private:
    ContentColumnItem* frame(PaneId pane);
    void spreadBackground(ContentColumnItem& frame);

    WindowManager& manager_;
    ContentHost& host_;
    ContentBars& bars_;
    TabId tab_;
    ContentColumnItem* column_;
    SplitTreeItem* split_;
    QHash<PaneId, QPointer<ContentColumnItem>> frames_;
    QRectF backgroundArea_;
    bool released_ = false;
};

} // namespace window_system::quick
