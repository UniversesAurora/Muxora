// SPDX-License-Identifier: MIT
#include "group_item.hpp"
#include "accessibility.hpp"
#include "picture_item.hpp"
#include "qml_scene_component.hpp"

#include <QCoreApplication>
#include <QQmlProperty>
#include <QQuickWindow>
#include <QtMath>

#include <utility>

namespace window_system::quick {

GroupItem::GroupItem(QQuickItem* parent)
    : TabBarOwner(parent), accessibility_(attachAccessibility(this, QAccessible::Grouping))
{
    view_ = createSceneItem(SceneComponent::TabGroup, *this, {{QStringLiteral("group"), QVariant::fromValue(this)}});
    place_ = view_->property("place").value<QQuickItem*>();
    QQmlProperty(view_, QStringLiteral("pageFit")).connectNotifySignal(this, SLOT(fitPage()));
    QQmlProperty(view_, QStringLiteral("backgroundArea")).connectNotifySignal(this, SLOT(fitBackground()));
    QQmlProperty(view_, QStringLiteral("around")).connectNotifySignal(this, SIGNAL(minimumChanged()));
}

GroupItem::~GroupItem()
{
    if (page_ && page_->parentItem() == place_) setPage(nullptr);
    delete view_; // While what it is bound to is still there.
}

void GroupItem::setLook(const GroupLook& look)
{
    if (look_ == look) return;
    look_ = look;
    accessibility_->setProperty("name", look.name.isEmpty() ? QCoreApplication::translate("WindowSystem", "Tab group") : look.name);
    emit lookChanged();
}

void GroupItem::setMargins(QMargins margins)
{
    if (margins_ == margins) return;
    margins_ = margins;
    emit frameChanged();
}

void GroupItem::setTitlePlace(QQuickItem* place)
{
    if (titlePlace_ == place) return;
    titlePlace_ = place;
    emit titlePlaceChanged();
}

void GroupItem::setKinds(const QVariantList& kinds)
{
    if (kinds_ == kinds) return;
    kinds_ = kinds;
    emit kindsChanged();
}

void GroupItem::setPage(QQuickItem* page)
{
    if (page_ == page && (!page || page->parentItem() == place_)) return;
    // Another group may have taken it over already.
    if (page_ && page_ != page && page_->parentItem() == place_) {
        page_->setVisible(false);
        page_->setParentItem(nullptr);
    }
    page_ = page;
    if (!page) return;
    page->setParentItem(place_);
    page->setPosition({});
    fitPage();
    fitBackground();
    page->setVisible(true);
}

void GroupItem::setPageMinimum(QSize minimum)
{
    const qreal width = std::max(0, minimum.width());
    if (pageMinimumWidth_ == width) return;
    pageMinimumWidth_ = width;
    emit pageMinimumWidthChanged();
}

void GroupItem::fitBackground()
{
    if (page_) page_->setProperty("backgroundArea", view_->property("backgroundArea"));
}

void GroupItem::fitPage()
{
    const auto fit = view_->property("pageFit").toRectF();
    if (fit.isEmpty()) return; // Not laid out yet.
    if (page_) page_->setSize(fit.x() == 0 ? fit.size() : fit.size().expandedTo(page_->size()));
    if (preview_) preview_->setSize(place_->size());
}

QSize GroupItem::minimumSize(QSize ofPage) const
{
    const auto around = view_->property("around").toSizeF();
    return ofPage + QSize(qCeil(around.width()), qCeil(around.height()));
}

QRect GroupItem::pageRectGlobal() const { return globalRect(place_); }

QRect GroupItem::barRectGlobal() const
{
    const auto* bar = view_->property("barArea").value<QQuickItem*>();
    return bar && bar->isVisible() ? globalRect(bar) : QRect{};
}

bool GroupItem::rowsOpen() const { return view_->property("rowsOpen").toBool(); }

bool GroupItem::startNaming(QUuid id)
{
    const int number = tabs()->number(id);
    if (!look_.shown || number == 0) return false;
    emit namingWanted(number);
    return true;
}

void GroupItem::changeColumn(double width, bool folded, bool restoreWidth)
{
    emit columnChanged(qRound(width), folded, restoreWidth);
}
void GroupItem::beginColumnDrag() { emit columnDragStarted(); }
void GroupItem::endColumnDrag(bool commit) { emit columnDragEnded(commit); }
void GroupItem::setColumnFolded(bool folded) { emit columnFoldedChanged(folded); }

QImage GroupItem::pagePicture() const
{
    if (!page_ || !page_->isVisible() || !window()) return {};
    const auto ratio = window()->effectiveDevicePixelRatio();
    const auto area = place_->mapRectToScene(place_->boundingRect());
    auto picture = window()->grabWindow().copy(QRectF(area.topLeft() * ratio, area.size() * ratio).toRect());
    picture.setDevicePixelRatio(ratio);
    return picture;
}

void GroupItem::takePagePicture(std::function<void(QImage)> taken) const
{
    if (!page_ || !page_->isVisible() || !window() || !window()->isVisible()) return;
    takePicture(*place_, {}, place_, std::move(taken));
}

void GroupItem::setPagePreview(QImage picture)
{
    // The page is not drawn below it: it may be partly transparent.
    if (page_) page_->setOpacity(picture.isNull() ? 1 : 0);
    if (picture.isNull()) {
        if (preview_) preview_->setVisible(false);
        return;
    }
    // Comes with every move; the same one is uploaded once.
    if (preview_ && preview_->isVisible() && preview_->picture().cacheKey() == picture.cacheKey()) return;
    if (!preview_) preview_ = new PictureItem(place_);
    preview_->setPicture(std::move(picture));
    preview_->setSize(place_->size());
    preview_->setVisible(true);
}

void GroupItem::geometryChange(const QRectF& now, const QRectF& previous)
{
    QQuickItem::geometryChange(now, previous);
    if (now.size() != previous.size()) emit frameChanged();
}

} // namespace window_system::quick
