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
namespace {

QRect globalRect(const QQuickItem* item)
{
    return QRectF(item->mapToGlobal(QPointF()), item->size()).toRect();
}

} // namespace

GroupItem::GroupItem(QQuickItem* parent)
    : QQuickItem(parent), accessibility_(attachAccessibility(this, QAccessible::Grouping))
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

void GroupItem::setCurrent(QUuid tab)
{
    if (current_ == tab) return;
    current_ = tab;
    emit currentChanged();
}

int GroupItem::currentNumber() const
{
    const auto& guest = tabs_->guest();
    return tabs_->number(guest && !guest->head ? guest->id : current_);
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

void GroupItem::setBusy(bool busy)
{
    if (std::exchange(busy_, busy) != busy) emit busyChanged();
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

void GroupItem::carryGuest(const TabRow& guest, QPoint global)
{
    if (tabs_->guest()) {
        emit guestMoved(global);
        return;
    }
    const int number = tabs_->welcome(guest);
    emit guestCame(number, global);
    emit currentChanged();
}

TabSpot GroupItem::dropGuest(QUuid now)
{
    spot_.reset();
    emit guestDropped();
    if (!tabs_->guest()->head) current_ = now;
    tabs_->adoptGuest(now);
    return spot_.value_or(TabSpot{});
}

void GroupItem::dismissGuest()
{
    if (!tabs_->guest()) return;
    emit guestLeft();
    tabs_->dismissGuest();
    emit currentChanged();
}

bool GroupItem::startNaming(QUuid id)
{
    const int number = tabs_->number(id);
    if (!look_.shown || number == 0) return false;
    emit namingWanted(number);
    return true;
}

bool GroupItem::scrollBar(QPoint global, qreal distance, bool smooth)
{
    if (!barRectGlobal().contains(global)) return false;
    emit scrolled(global, distance, smooth);
    return true;
}

void GroupItem::ask(Ask what, int tab, QRectF where) { emit asked(what, tabs_->id(tab), where.toAlignedRect()); }

void GroupItem::drop(int tab, int before, bool pinned, int folder)
{
    const TabSpot spot{tabs_->id(before), pinned, tabs_->id(folder)};
    const auto id = tabs_->id(tab);
    if (tabs_->guest() && tabs_->rows().last().id == id) spot_ = spot;
    else emit dropped(id, spot);
}

void GroupItem::changeColumn(double width, bool folded) { emit columnChanged(qRound(width), folded); }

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
