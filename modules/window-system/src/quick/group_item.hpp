// SPDX-License-Identifier: MIT
#pragma once

#include "tab_bar_owner.hpp"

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
    Q_PROPERTY(bool plain MEMBER plain)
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
    bool plain = false;       // Titles without symbols.
    bool folded = false;      // A column with only the symbols.
    double leastWidth = 120;
    double greatestPinnedWidth = 200;
    double columnWidth = 240;
    QString name;
    QColor ground;            // Of the window.
    QColor surface;           // Of the content.
    bool operator==(const GroupLook&) const = default;
};

// A group of tabs: their bar and the page of the current one. What it looks
// like is in TabGroupView.qml.
class GroupItem final : public TabBarOwner {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("")
    Q_PROPERTY(window_system::quick::GroupLook look READ look NOTIFY lookChanged FINAL)
    // Without the room to the window's edges and to other groups.
    Q_PROPERTY(QRectF frame READ frame NOTIFY frameChanged FINAL)
    // In the title bar of the window: the bar lies there if there is one.
    Q_PROPERTY(QQuickItem* titlePlace READ titlePlace NOTIFY titlePlaceChanged FINAL)
    // What a new tab can be, each with an id, a title and whether it can be
    // now, and the separators between them. Up to date from the time it was
    // asked for until the bar is no longer busy.
    Q_PROPERTY(QVariantList kinds READ kinds NOTIFY kindsChanged FINAL)
    // Minimum width the active page content needs, so a vertical tab strip can
    // fold to icons before squeezing the page below it.
    Q_PROPERTY(qreal pageMinimumWidth READ pageMinimumWidth NOTIFY pageMinimumWidthChanged FINAL)
public:
    explicit GroupItem(QQuickItem* parent = nullptr);
    ~GroupItem() override;

    [[nodiscard]] const GroupLook& look() const { return look_; }
    void setLook(const GroupLook& look);
    void setMargins(QMargins margins);
    [[nodiscard]] QRectF frame() const { return QRectF(QPointF(), size()).marginsRemoved(margins_); }
    [[nodiscard]] QQuickItem* titlePlace() const { return titlePlace_; }
    void setTitlePlace(QQuickItem* place);
    [[nodiscard]] QVariantList kinds() const { return kinds_; }
    void setKinds(const QVariantList& kinds);

    // The page of the current tab, which belongs to the host.
    void setPage(QQuickItem* page);
    [[nodiscard]] QQuickItem* page() const { return page_; }
    void setPageMinimum(QSize minimum);
    [[nodiscard]] qreal pageMinimumWidth() const { return pageMinimumWidth_; }
    // With what the bar takes.
    [[nodiscard]] QSize minimumSize(QSize ofPage) const;

    [[nodiscard]] QRect pageRectGlobal() const;
    [[nodiscard]] QRect barRectGlobal() const override;
    [[nodiscard]] bool rowsOpen() const;

    // Lets the name of a tab or folder be changed in its place. False where
    // the bar does not show it.
    bool startNaming(QUuid id);

    // A picture of the page now, or as it is next drawn, and one in its place.
    [[nodiscard]] QImage pagePicture() const;
    void takePagePicture(std::function<void(QImage)> taken) const;
    void setPagePreview(QImage picture);

    // From the view.
    Q_INVOKABLE void newTab(const QString& kind) { emit kindChosen(kind); }
    Q_INVOKABLE void changeColumn(double width, bool folded, bool restoreWidth = false);
    Q_INVOKABLE void beginColumnDrag();
    Q_INVOKABLE void endColumnDrag(bool commit);
    Q_INVOKABLE void setColumnFolded(bool folded);

signals:
    void lookChanged();
    void frameChanged();
    void titlePlaceChanged();
    void kindsChanged();
    void pageMinimumWidthChanged();
    void minimumChanged(); // of what lies around the page

    void kindChosen(const QString& kind);
    void columnChanged(int width, bool folded, bool restoreWidth);
    void columnDragStarted();
    void columnDragEnded(bool commit);
    void columnFoldedChanged(bool folded);

protected:
    void geometryChange(const QRectF& now, const QRectF& previous) override;

private slots:
    void fitPage();
    void fitBackground();

private:
    GroupLook look_;
    QMargins margins_;
    QPointer<QQuickItem> titlePlace_;
    QVariantList kinds_;
    QQuickItem* view_ = nullptr;
    QQuickItem* place_ = nullptr; // of the page, in the view
    QPointer<QQuickItem> page_;
    qreal pageMinimumWidth_ = 0;
    PictureItem* preview_ = nullptr;
    QObject* accessibility_ = nullptr;
};

} // namespace window_system::quick
