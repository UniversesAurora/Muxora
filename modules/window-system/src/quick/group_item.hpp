// SPDX-License-Identifier: MIT
#pragma once

#include "tab_model.hpp"

#include <QColor>
#include <QImage>
#include <QMargins>
#include <QPointer>
#include <QQuickItem>
#include <QVariantList>
#include <functional>
#include <qqmlintegration.h>

namespace window_system::quick {

class PictureItem;

// How a group of tabs looks, as far as it does not follow from its tabs.
struct GroupLook {
    Q_GADGET
    QML_VALUE_TYPE(groupLook)
    Q_PROPERTY(bool shown MEMBER shown)
    Q_PROPERTY(bool upright MEMBER upright)
    Q_PROPERTY(bool atEnd MEMBER atEnd)
    Q_PROPERTY(bool rows MEMBER rows)
    Q_PROPERTY(bool allRows MEMBER allRows)
    Q_PROPERTY(bool overContent MEMBER overContent)
    Q_PROPERTY(bool wheelOpens MEMBER wheelOpens)
    Q_PROPERTY(bool pinnedApart MEMBER pinnedApart)
    Q_PROPERTY(bool plus MEMBER plus)
    Q_PROPERTY(bool panel MEMBER panel)
    Q_PROPERTY(bool strong MEMBER strong)
    Q_PROPERTY(bool folded MEMBER folded)
    Q_PROPERTY(double leastWidth MEMBER leastWidth)
    Q_PROPERTY(double greatestPinnedWidth MEMBER greatestPinnedWidth)
    Q_PROPERTY(double columnWidth MEMBER columnWidth)
    Q_PROPERTY(QString name MEMBER name)
    Q_PROPERTY(QColor ground MEMBER ground)
    Q_PROPERTY(QColor surface MEMBER surface)
public:
    bool shown = true;        // The bar.
    bool upright = false;     // It is at a side,
    bool atEnd = false;       // at the right one or at the bottom.
    bool rows = false;        // As many as the tabs need,
    bool allRows = true;      // or one until they are opened,
    bool overContent = true;  // which then lie over what is below.
    bool wheelOpens = false;
    bool pinnedApart = false; // In a row of their own.
    bool plus = true;
    bool panel = false;       // At a side of the window, from where its tabs can be put away.
    bool strong = true;       // What the window is about right now.
    bool folded = false;      // A column with only the symbols.
    double leastWidth = 120;
    double greatestPinnedWidth = 200;
    double columnWidth = 240;
    QString name;
    QColor ground;            // Of the window.
    QColor surface;           // Of the content.
    bool operator==(const GroupLook&) const = default;
};

// Where tabs go that are dropped into a bar: before a tab or folder, or to the
// end, and into a folder or none.
struct TabSpot {
    QUuid before;
    bool pinned = false;
    QUuid folder;
};

// A group of tabs: their bar and the page of the current one. What it looks
// like is in TabGroupView.qml. It changes nothing by itself, it asks.
class GroupItem final : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("")
    Q_PROPERTY(QAbstractItemModel* tabs READ tabs CONSTANT FINAL)
    Q_PROPERTY(int current READ currentNumber NOTIFY currentChanged FINAL)
    Q_PROPERTY(window_system::quick::GroupLook look READ look NOTIFY lookChanged FINAL)
    // Without the room to the window's edges and to other groups.
    Q_PROPERTY(QRectF frame READ frame NOTIFY frameChanged FINAL)
    // In the title bar of the window: the bar lies there if there is one.
    Q_PROPERTY(QQuickItem* titlePlace READ titlePlace NOTIFY titlePlaceChanged FINAL)
    // A menu of the bar is open.
    Q_PROPERTY(bool busy READ busy WRITE setBusy NOTIFY busyChanged FINAL)
    // What a new tab can be, each with an id, a title and whether it can be
    // now, and the separators between them. Up to date from the time it was
    // asked for until the bar is no longer busy.
    Q_PROPERTY(QVariantList kinds READ kinds NOTIFY kindsChanged FINAL)
public:
    enum Ask {
        Choose, Close, MiddleClick, Unpin, FoldFolder, NewInFolder, // a tab or folder
        Menu, // the same or none, at a place
        NewTab, Kinds, TabList, UnpinCurrent, UnpinAll, // from a button
        Detach // a tab or folder that is still held
    };
    Q_ENUM(Ask)

    explicit GroupItem(QQuickItem* parent = nullptr);
    ~GroupItem() override;

    [[nodiscard]] TabModel* tabs() const { return tabs_; }
    [[nodiscard]] QUuid current() const { return current_; }
    void setCurrent(QUuid tab);
    [[nodiscard]] const GroupLook& look() const { return look_; }
    void setLook(const GroupLook& look);
    void setMargins(QMargins margins);
    [[nodiscard]] QRectF frame() const { return QRectF(QPointF(), size()).marginsRemoved(margins_); }
    [[nodiscard]] QQuickItem* titlePlace() const { return titlePlace_; }
    void setTitlePlace(QQuickItem* place);
    [[nodiscard]] bool busy() const { return busy_; }
    void setBusy(bool busy);
    [[nodiscard]] QVariantList kinds() const { return kinds_; }
    void setKinds(const QVariantList& kinds);

    // The page of the current tab, which belongs to the host.
    void setPage(QQuickItem* page);
    [[nodiscard]] QQuickItem* page() const { return page_; }
    // With what the bar takes.
    [[nodiscard]] QSize minimumSize(QSize ofPage) const;

    [[nodiscard]] QRect pageRectGlobal() const;
    // Empty while no bar is shown.
    [[nodiscard]] QRect barRectGlobal() const;

    // Tabs carried over the bar by the pointer: they have a place in it at
    // once, as the current one unless they are a folder. dropGuest() tells
    // which, and from then on they are the tab or folder `now`, until the next
    // show() of the model.
    void carryGuest(const TabRow& guest, QPoint global);
    [[nodiscard]] TabSpot dropGuest(QUuid now);
    void dismissGuest();
    // Lets the name of a tab or folder be changed in its place. False where
    // the bar does not show it.
    bool startNaming(QUuid id);
    // False where there is nothing to scroll.
    bool scrollBar(QPoint global, qreal distance, bool smooth);

    // A picture of the page now, or as it is next drawn, and one in its place.
    [[nodiscard]] QImage pagePicture() const;
    void takePagePicture(std::function<void(QImage)> taken) const;
    void setPagePreview(QImage picture);

    // From the view.
    Q_INVOKABLE void ask(window_system::quick::GroupItem::Ask what, int tab = 0, QRectF where = {});
    Q_INVOKABLE void drop(int tab, int before, bool pinned, int folder);
    Q_INVOKABLE void name(int tab, const QString& name) { emit named(tabs_->id(tab), name); }
    Q_INVOKABLE void newTab(const QString& kind) { emit kindChosen(kind); }
    Q_INVOKABLE void changeColumn(double width, bool folded);

signals:
    void currentChanged();
    void lookChanged();
    void frameChanged();
    void titlePlaceChanged();
    void busyChanged();
    void kindsChanged();
    void minimumChanged(); // of what lies around the page

    void asked(window_system::quick::GroupItem::Ask what, QUuid id, QRect where); // in global coordinates
    void dropped(QUuid id, const window_system::quick::TabSpot& spot);
    void kindChosen(const QString& kind);
    void named(QUuid id, const QString& name);
    void columnChanged(int width, bool folded);

    // To the view.
    void namingWanted(int tab);
    void guestCame(int tab, QPointF global);
    void guestMoved(QPointF global);
    void guestDropped();
    void guestLeft();
    void scrolled(QPointF global, qreal distance, bool smooth);

protected:
    void geometryChange(const QRectF& now, const QRectF& previous) override;

private slots:
    void fitPage();
    void fitBackground();

private:
    [[nodiscard]] int currentNumber() const;

    TabModel* const tabs_ = new TabModel(this);
    QUuid current_;
    GroupLook look_;
    QMargins margins_;
    QPointer<QQuickItem> titlePlace_;
    bool busy_ = false;
    QVariantList kinds_;
    QQuickItem* view_ = nullptr;
    QQuickItem* place_ = nullptr; // of the page, in the view
    QPointer<QQuickItem> page_;
    PictureItem* preview_ = nullptr;
    std::optional<TabSpot> spot_; // of a guest just dropped
    QObject* accessibility_ = nullptr;
};

} // namespace window_system::quick
