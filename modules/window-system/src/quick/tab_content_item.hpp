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

// One tab's page: its pane tree, each pane's content mounted in a frame
// that the content fills. Pane content belongs to the content host and
// keeps its identity when the tab moves between groups or windows.
class TabContentItem final : public QQuickItem {
    Q_OBJECT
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
    // Global rectangles of the visible panes.
    [[nodiscard]] QHash<PaneId, QRect> paneRects() const;

signals:
    void contextMenuRequested(TabId tab, PaneId pane, QPoint global, QQuickItem* source);

private:
    ContentColumnItem* frame(PaneId pane);

    WindowManager& manager_;
    ContentHost& host_;
    ContentBars& bars_;
    TabId tab_;
    ContentColumnItem* column_;
    SplitTreeItem* split_;
    QHash<PaneId, QPointer<ContentColumnItem>> frames_;
    bool released_ = false;
};

} // namespace window_system::quick
