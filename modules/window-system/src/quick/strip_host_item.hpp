// SPDX-License-Identifier: MIT
#pragma once

#include "chrome/strip_layout_state.hpp"
#include "chrome/toolbar_description.hpp"
#include "chrome/toolbar_editor.hpp"
#include "command_panel.hpp"
#include "strip_item.hpp"

#include <QPointer>
#include <QQuickItem>

#include <array>
#include <functional>
#include <optional>

namespace window_system::quick {

class CaptionButtons;
class EdgeBarItem;
class PopupMenu;
class StatusStripModel;
class ToolStripModel;
class WindowDragAreaItem;
class MainMenu;

// Everything around the content of a window: rows of strips above and below
// it, which the user arranges, and the window buttons, which stay in their
// corner. It covers the window; the content goes between the insets.
class StripHostItem final : public QQuickItem, public ToolbarEditor {
    Q_OBJECT
public:
    explicit StripHostItem(QQuickItem* parent);
    ~StripHostItem() override;

    // The menu has another ID in each kind of window, as its layout does.
    void setMenu(const QString& id, MainMenu& menu);
    void setTitle(const QString& title);
    void sync(const QVector<CommandToolbarDescription>& toolbars, const QJsonObject& saved);
    void setGround(const QColor& ground);
    // In the strip for the tabs, which takes the place of the title while
    // they are shown there.
    [[nodiscard]] QQuickItem* tabPlace() const;
    void setTabs(bool shown, ToolbarArea area);
    // Whether the row has room for them. Without, they stay with the content.
    [[nodiscard]] bool tabsFit() const { return tabsFit_; }
    // The panels put away at the top or bottom, which stay where the others
    // are not to be seen. Before the first sync().
    void setPanels(ToolbarArea side, EdgeBarItem& panels);
    void showOnlyPanels(bool only);
    // What the next sync() has a status strip for; null for none. It is shown
    // apart from the others.
    void setStatus(StatusStripModel* status) { status_ = status; }
    void showStatus(bool shown);
    // What the application adds, for the next sync() too.
    struct HostedStrip {
        QString id, title;
        ToolbarArea area;
        std::function<QQuickItem*()> create;
        bool shown = true; // until the user decides
    };
    void setHosted(const QVector<HostedStrip>& strips) { hosted_ = strips; }
    // Replaces and deletes the ones before.
    void setCaptionButtons(CaptionButtons* buttons);

    // What the rows take at the edges, without the gap to the content.
    [[nodiscard]] int topInset() const { return topInset_; }
    [[nodiscard]] int bottomInset() const { return bottomInset_; }
    [[nodiscard]] int minimumWidth() const { return minimumWidth_; }
    [[nodiscard]] bool dragging() const { return drag_.has_value(); }
    [[nodiscard]] QStringList excludedItems(const QString& id) const { return layout_.strips.value(id).excluded; }

    std::function<void(const QString& command, const QVariantMap& arguments)> triggered;
    std::function<void(const QJsonObject& before, const QJsonObject& after)> committed;
    // See WindowDragAreaItem, which is what lies between the strips.
    std::function<void()> maximizeRequested;
    std::function<bool()> carriesTabs;
    std::function<void(QPoint pressGlobal)> carryRequested;
    std::function<void(QPoint, QRect)> menuRequested;
    // The status items, with whether they show.
    std::function<QVector<MenuItemDescription>()> statusItems;
    // What a blank that the window is moved by has in its menu besides.
    std::function<QVector<MenuItemDescription>()> windowItems;

    // Where the panel of a command comes from: the strip whose button runs it,
    // otherwise the title.
    [[nodiscard]] PanelOrigin panelOrigin() const;
    // Where a secondary choice menu should anchor while a strip command runs.
    [[nodiscard]] QRectF commandAnchor() const;

    [[nodiscard]] QStringList toolbarIds() const override;
    [[nodiscard]] QString toolbarTitle(const QString& id) const override;
    [[nodiscard]] std::optional<ToolbarState> toolbarState(const QString& id) const override;
    [[nodiscard]] QVector<QStringList> toolbarRows(ToolbarArea area) const override;
    bool setToolbarVisible(const QString& id, bool visible) override;
    bool setToolbarWidth(const QString& id, int width) override;
    bool resetToolbarWidth(const QString& id) override;
    bool addToolbarBlank(const QString& after) override;
    bool removeToolbarBlank(const QString& id) override;
    bool setToolbarItemVisible(const QString& id, const QString& item, bool visible) override;
    bool moveToolbar(const QString& id, ToolbarArea area, int row, int index) override;
    void setToolbarsLocked(bool locked) override;
    [[nodiscard]] bool toolbarsLocked() const override { return layout_.locked; }

signals:
    void insetsChanged();
    void tabsFitChanged();

protected:
    void geometryChange(const QRectF& now, const QRectF& previous) override;
    void updatePolish() override { relayout(false); }
    // While a strip is dragged, Esc puts it back.
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    friend class StripItem;
    void lift(StripItem& strip, QPointF press, QPointF at);
    void carry(QPointF at);
    void endDrag(bool keep);
    void pull(const QString& id, double width);
    void endPull(bool keep);
    void commit();
    void showMenu(StripItem& strip, QQuickItem* button, QQuickItem* face);
    void showContextMenu(StripItem& strip, QPointF globalPos, QRectF anchorRect, bool byKeyboard);
    void run(const QString& strip, const QString& command, const QVariantMap& arguments = {});
    std::pair<PopupMenu*, QVector<MenuItemDescription>> prepareStripMenu(StripItem& strip);

    [[nodiscard]] StripLayoutSnapshot defaultLayout() const;
    void restoreLayout(const QJsonObject& saved);
    void syncStrips();
    StripItem* createStrip(const QString& id);
    [[nodiscard]] const HostedStrip* hosted(const QString& id) const;
    [[nodiscard]] StripItem::Kind kindOf(const QString& id) const;
    [[nodiscard]] bool isShown(const QString& id) const;
    // A row without any strip but blanks takes no room.
    [[nodiscard]] bool isBare(const StripRow& row) const;
    [[nodiscard]] int rowOf(const QString& id) const;
    [[nodiscard]] QVector<MenuItemDescription> itemsOf(const QString& id) const;
    [[nodiscard]] QString newBlank() const;
    // Takes a strip out, and says where it was. What is left of its row goes
    // with dropBareRows(), which keeps the first `untouched` rows but that one.
    int take(const QString& id);
    void dropBareRows(int left, int untouched);
    void placeTabs();
    void showItself();
    void relayout(bool leaps);
    [[nodiscard]] QJsonObject currentLayout() const;

    struct ShownRow {
        int index = 0;
        QRectF area;
    };
    struct Drag {
        QString id;
        StripLayoutSnapshot original;
        QPointF grip;
        int row = -1; // Where it came from.
    };

    WindowDragAreaItem* topGround_;
    WindowDragAreaItem* bottomGround_;
    CaptionButtons* captionButtons_ = nullptr;
    MainMenu* menu_ = nullptr;
    QString menuId_;
    QString title_;
    QColor ground_;
    std::array<QPointer<EdgeBarItem>, 2> panels_;
    QVector<HostedStrip> hosted_;
    StatusStripModel* status_ = nullptr;
    bool statusShown_ = false;
    bool onlyPanels_ = false;
    bool tabsShown_ = false, tabsFit_ = true;
    ToolbarArea tabsArea_ = ToolbarArea::Top;
    QVector<CommandToolbarDescription> toolbars_;
    QHash<QString, StripItem*> strips_;
    StripLayoutSnapshot layout_;
    // The saved layout last decoded or committed, the strips it was decoded
    // for, and the complete layout an edit starts from.
    QJsonObject applied_;
    QVector<StripRow> defaultRows_;
    QJsonObject committed_;
    QVector<ShownRow> shownRows_;
    std::optional<Drag> drag_;
    std::optional<StripLayoutSnapshot> pullOriginal_;
    QPointer<PopupMenu> popup_;
    QString popupStrip_;
    QString asking_; // the strip that runs a command right now
    QRectF commandAnchor_;
    int topInset_ = 0, bottomInset_ = 0, minimumWidth_ = 0;
    bool arranging_ = false;
};

} // namespace window_system::quick
