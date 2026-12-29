// SPDX-License-Identifier: MIT
#pragma once

#include "tab_model.hpp"

#include <QQuickItem>
#include <qqmlintegration.h>

#include <optional>

namespace window_system::quick {

// Where tabs go that are dropped into a bar: before a tab or folder, or to the
// end, and into a folder or none.
struct TabSpot {
    QUuid before;
    bool pinned = false;
    QUuid folder;
};

// Has the tabs that a bar shows, and hears what the bar asks for: TabAnswers.qml
// binds the two. It changes nothing by itself, it asks in turn.
class TabBarOwner : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("")
    Q_PROPERTY(QAbstractItemModel* tabs READ tabs CONSTANT FINAL)
    Q_PROPERTY(int current READ currentNumber NOTIFY currentChanged FINAL)
    // A menu of the bar is open.
    Q_PROPERTY(bool busy READ busy WRITE setBusy NOTIFY busyChanged FINAL)
public:
    enum Ask {
        Choose, Close, CloseByKey, MiddleClick, DoubleClick, Unpin, FoldFolder, NewInFolder, // a tab or folder
        Menu, // the same or none, at a place
        NewTab, Kinds, TabList, UnpinCurrent, UnpinAll, // from a button
        Detach // a tab or folder that is still held
    };
    Q_ENUM(Ask)

    using QQuickItem::QQuickItem;

    [[nodiscard]] TabModel* tabs() const { return tabs_; }
    [[nodiscard]] QUuid current() const { return current_; }
    void setCurrent(QUuid tab);
    [[nodiscard]] bool busy() const { return busy_; }
    void setBusy(bool busy);

    // Empty while no bar is shown.
    [[nodiscard]] virtual QRect barRectGlobal() const = 0;

    // Tabs carried over the bar by the pointer: they have a place in it at
    // once, as the current one unless they are a folder. dropGuest() tells
    // which, and from then on they are the tab or folder `now`, until the next
    // show() of the model.
    void carryGuest(const TabRow& guest, QPoint global);
    [[nodiscard]] TabSpot dropGuest(QUuid now);
    void dismissGuest();
    // False where there is nothing to scroll.
    bool scrollBar(QPoint global, qreal distance, bool smooth);

    // From the view.
    Q_INVOKABLE void ask(window_system::quick::TabBarOwner::Ask what, int tab = 0, QRectF where = {});
    Q_INVOKABLE void drop(int tab, int before, bool pinned, int folder);
    Q_INVOKABLE void name(int tab, const QString& name) { emit named(tabs_->id(tab), name); }
    Q_INVOKABLE void markScrolled() { scrolled_ = true; }

signals:
    void currentChanged();
    void busyChanged();

    void asked(window_system::quick::TabBarOwner::Ask what, QUuid id, QRect where); // in global coordinates
    void dropped(QUuid id, const window_system::quick::TabSpot& spot);
    void named(QUuid id, const QString& name);

    // To the view.
    void namingWanted(int tab);
    void guestCame(int tab, QPointF global);
    void guestMoved(QPointF global);
    void guestDropped();
    void guestLeft();
    void scrolled(QPointF global, qreal distance, bool smooth);

protected:
    [[nodiscard]] static QRect globalRect(const QQuickItem* item);

private:
    [[nodiscard]] int currentNumber() const;

    TabModel* const tabs_ = new TabModel(this);
    QUuid current_;
    bool busy_ = false;
    bool scrolled_ = false;
    std::optional<TabSpot> spot_; // of a guest just dropped
};

} // namespace window_system::quick
