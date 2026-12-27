// SPDX-License-Identifier: MIT
#include "peek_item.hpp"

#include "qml_scene_component.hpp"

namespace window_system::quick {

PeekItem::PeekItem(QSizeF least, QQuickItem* parent) : QQuickItem(parent), least_(least)
{
    view_ = createSceneItem(SceneComponent::Peek, *this, {{QStringLiteral("panel"), QVariant::fromValue(this)}});
    pagePlace_ = view_->property("pagePlace").value<QQuickItem*>();
    connect(pagePlace_, &QQuickItem::widthChanged, this, &PeekItem::fitPage);
    connect(pagePlace_, &QQuickItem::heightChanged, this, &PeekItem::fitPage);
}

PeekItem::~PeekItem()
{
    park();
    delete view_; // While what it is bound to is still there.
}

void PeekItem::park()
{
    const QPointer<QQuickItem> own(page());
    page_ = nullptr;
    if (own) own->setVisible(false);
    if (own) own->setParentItem(nullptr);
}

void PeekItem::setTitle(const QString& title, const QString& symbol)
{
    if (title_ == title && symbol_ == symbol) return;
    title_ = title;
    symbol_ = symbol;
    emit titleChanged();
}

void PeekItem::setPage(QQuickItem* page)
{
    page_ = page;
    page->setProperty("backgroundArea", QRectF{});
    page->setPosition({});
    page->setParentItem(pagePlace_);
    page->setVisible(true);
    fitPage();
}

QQuickItem* PeekItem::page() const { return page_ && page_->parentItem() == pagePlace_ ? page_.data() : nullptr; }

void PeekItem::fitPage()
{
    if (auto* own = page(); own && !pagePlace_->size().isEmpty()) own->setSize(pagePlace_->size());
}

void PeekItem::setPlace(const QRectF& entry, const QRectF& place, bool leaps)
{
    entry_ = entry;
    place_ = place;
    leaps_ = leaps;
    emit placed();
}

void PeekItem::open()
{
    setEnabled(true);
    way_ = Open;
    emit wayChanged();
}

void PeekItem::fold(const QRectF& entry) { leave(Folding, entry); }
void PeekItem::land(const QRectF& where) { leave(Landing, where); }

void PeekItem::leave(Way way, const QRectF& where)
{
    entry_ = where;
    emit placed();
    way_ = way;
    emit wayChanged();
    setEnabled(false); // What had the keys in it gives them up.
}

} // namespace window_system::quick
