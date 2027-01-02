// SPDX-License-Identifier: MIT
#include "tab_flow.hpp"

#include <QHash>
#include <QJSValue>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQuickWindow>
#include <QWheelEvent>
#include <QtQmlModels/private/qqmlchangeset_p.h>
#include <QtQmlModels/private/qqmldelegatemodel_p.h>

#include <algorithm>
#include <cmath>
#include <ranges>

namespace glass_ui {

namespace {

constexpr double kLiftedGrowth = 0.05;
// How far from the bar a dragged tab comes off, as in Chrome. NSTabBar keeps it
// for 76, but what is beside the bar are places to drop it at here.
constexpr double kDetachDistance = 15;
constexpr double kScrollZone = 24; // at the ends, during a drag
constexpr double kScrollSpeed = 700;
constexpr double kSettled = 0.05;

double distanceTo(double low, double high, double x) { return std::max({0.0, low - x, x - high}); }

double distanceTo(const QRectF& rect, QPointF at)
{
    return std::hypot(distanceTo(rect.left(), rect.right(), at.x()), distanceTo(rect.top(), rect.bottom(), at.y()));
}

} // namespace

TabFlow::TabFlow(QQuickItem* parent)
    : QQuickItem(parent)
    , scroller_(new QQuickItem(this))
    , below_(new QQuickItem(scroller_))
    , ticker_(this, [this](double seconds) { step(seconds); })
{
    height_ = {};
    pillShift_.jump({});
    pinnedLine_.jump({});
    view_.jump({});
    pinnedTrough_.leave();
    openTrough_.leave();
}

TabFlow::~TabFlow()
{
    unwatchDragWindow();
    for (const auto& tab : all_)
        tabsModel_->release(tab->item);
}

// The tabs and the model

void TabFlow::setModel(const QVariant& model)
{
    source_ = model.metaType() == QMetaType::fromType<QJSValue>() ? model.value<QJSValue>().toVariant() : model;
    rebuild();
    emit modelChanged();
}

void TabFlow::setDelegate(QQmlComponent* delegate)
{
    if (delegate_ == delegate)
        return;
    delegate_ = delegate;
    rebuild();
    emit delegateChanged();
}

void TabFlow::componentComplete()
{
    QQuickItem::componentComplete();
    rebuild();
}

void TabFlow::rebuild()
{
    if (!isComponentComplete())
        return;
    unwatchDragWindow();
    held_ = lifted_ = nullptr;
    pillOwner_ = nullptr;
    while (!all_.empty())
        destroy(all_.back().get());
    order_.clear();
    leaving_.clear();
    laidOut_.clear();
    ready_ = false;
    tabsModel_.reset();
    if (!source_.isValid() || !delegate_)
        return;
    tabsModel_ = std::make_unique<QQmlDelegateModel>(qmlContext(this));
    tabsModel_->setDelegate(delegate_);
    tabsModel_->setModel(source_);
    tabsModel_->componentComplete();
    connect(tabsModel_.get(), &QQmlInstanceModel::modelUpdated, this, &TabFlow::applyChanges);
    for (int i = 0; i < tabsModel_->count(); ++i)
        order_.push_back(create(i));
    disturb();
}

void TabFlow::applyChanges(const QQmlChangeSet& changes, bool reset)
{
    if (reset) {
        QMetaObject::invokeMethod(this, &TabFlow::rebuild, Qt::QueuedConnection);
        return;
    }
    QHash<QQmlChangeSet::MoveKey, Tab*> onTheMove;
    for (const QQmlChangeSet::Change& change : changes.removes()) {
        const auto from = order_.begin() + change.start();
        const auto to = order_.begin() + change.end();
        for (auto tab = from; tab != to; ++tab) {
            if (change.isMove())
                onTheMove.insert(change.moveKey(change.start() + int(tab - from)), *tab);
            else
                letGo(*tab);
        }
        order_.erase(from, to);
    }
    for (const QQmlChangeSet::Change& change : changes.inserts()) {
        for (int i = change.start(); i < change.end(); ++i)
            order_.insert(order_.begin() + i, change.isMove() ? onTheMove.value(change.moveKey(i)) : create(i));
    }
    disturb();
}

TabFlow::Tab* TabFlow::create(int index)
{
    auto* item = qobject_cast<TabItem*>(tabsModel_->object(index, QQmlIncubator::Synchronous));
    Q_ASSERT(item); // what the delegate has to be
    auto tab = std::make_unique<Tab>();
    tab->item = item;
    tab->pinned = item->pinned();
    item->setParentItem(this);
    item->setVisible(false); // until it has a place
    connect(item, &TabItem::told, this, [this, tab = tab.get()] {
        if (tab == held_ || tab->pinned == tab->item->pinned()) {
            tellStates();
            return;
        }
        tab->pinned = tab->item->pinned();
        disturb();
    });
    connect(item, &TabItem::ownWidthChanged, this, &TabFlow::disturb);
    all_.push_back(std::move(tab));
    return all_.back().get();
}

// The tab is not in the model any more. It fades out where it is, below the
// others, which move over it.
void TabFlow::letGo(Tab* tab)
{
    std::erase(laidOut_, tab);
    const bool taken = tab == held_;
    if (taken)
        endDrag();
    if (taken || !tab->placed) {
        destroy(tab);
        return;
    }
    tab->leaving = true;
    tab->item->setEnabled(false);
    tab->motion.leave();
    leaving_.push_back(tab);
}

void TabFlow::destroy(Tab* tab)
{
    if (tab == lifted_)
        lifted_ = nullptr;
    if (tab->item == pillOwner_)
        pillOwner_ = nullptr;
    tab->item->disconnect(this);
    if (tabsModel_->release(tab->item) & QQmlInstanceModel::Destroyed)
        tab->item->setParentItem(nullptr);
    std::erase_if(all_, [&](const auto& one) { return one.get() == tab; });
}

TabFlow::Tab* TabFlow::find(const QQuickItem* item) const
{
    const auto found = std::ranges::find_if(order_, [&](const Tab* tab) { return tab->item == item; });
    return found == order_.end() ? nullptr : *found;
}

TabFlow::Tab* TabFlow::currentTab() const
{
    const auto found = std::ranges::find_if(order_, [&](const Tab* tab) { return tab->item->tabId() == current_; });
    return found == order_.end() ? nullptr : *found;
}

void TabFlow::setCurrent(int tab)
{
    if (current_ == tab)
        return;
    current_ = tab;
    slides_ = std::exchange(chosen_, 0) != tab;
    // One that is carried over the bar is only passing by: the tabs stay where
    // they are for it, and when the one from before is the current one again.
    if (!guest_ || held_->item->tabId() != tab) {
        reveals_ = reveals_ || stayed_ != tab;
        stayed_ = tab;
    }
    disturb();
    emit currentChanged();
}

void TabFlow::choose(TabItem* tab)
{
    chosen_ = tab->tabId() == current_ ? 0 : tab->tabId();
    emit chosen(tab->tabId());
}

int TabFlow::tabBeside(int tab, int by) const
{
    const auto found = std::ranges::find_if(order_, [&](const Tab* one) { return one->item->tabId() == tab; });
    int at = found == order_.end() && by > 0 ? -1 : int(found - order_.begin()); // Of none, the first or the last.
    do
        at += by;
    while (at >= 0 && at < int(order_.size()) && order_[at]->item->head());
    return at >= 0 && at < int(order_.size()) ? order_[at]->item->tabId() : 0;
}

QRectF TabFlow::placeOf(int id) const
{
    const auto found = std::ranges::find_if(laidOut_, [&](const Tab* tab) { return tab->item->tabId() == id; });
    return found == laidOut_.end() ? QRectF() : layout_.places[found - laidOut_.begin()].rect;
}

QRectF TabFlow::revealPlace(int id)
{
    if (id != 0 && id == current_) {
        reveals_ = true;
        arrange();
    }
    QRectF rect = placeOf(id);
    if (rect.isEmpty())
        return {};
    if (shape_.arrangement == TabArrangement::Column)
        rect = inColumn(rect);
    if (!layout_.view.isEmpty() && (shape_.arrangement != TabArrangement::Row || layout_.range > 0)) {
        const QRectF clipped = rect.intersected(layout_.view);
        if (!clipped.isEmpty())
            rect = clipped;
    }
    return rect;
}

void TabFlow::setPill(QQuickItem* pill)
{
    if (pill_ == pill)
        return;
    pill_ = pill;
    if (pill)
        pill->setParentItem(this);
    disturb();
    emit pillChanged();
}

// Places

void TabFlow::setSlim(bool slim)
{
    if (shape_.slim == slim)
        return;
    shape_.slim = slim;
    polish(); // The tabs go with the edge of the bar, which gets narrow or wide now.
    emit shapeChanged();
}

void TabFlow::setFolded(bool folded)
{
    if (folded_ == folded)
        return;
    folded_ = folded;
    reveals_ = reveals_ || folded;
    disturb();
    emit shapeChanged();
}

void TabFlow::disturb()
{
    glides_ = true;
    polish();
}

void TabFlow::geometryChange(const QRectF& now, const QRectF& before)
{
    QQuickItem::geometryChange(now, before);
    if (now.width() != before.width() || (shape_.arrangement == TabArrangement::Column && now.height() != before.height()))
        polish();
}

void TabFlow::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged)
        polish();
    else if (change == ItemSceneChange && held_ && !guest_ && data.window != dragWindow_)
        cancel();
}

void TabFlow::wheelEvent(QWheelEvent* event)
{
    const QPoint pixels = event->pixelDelta();
    const bool fine = !pixels.isNull();
    const QPoint delta = fine ? pixels : event->angleDelta();
    const int along = std::abs(delta.y()) >= std::abs(delta.x()) ? delta.y() : delta.x();
    if (along == 0) {
        event->ignore();
        return;
    }
    const double by = fine ? double(along) : double(along) / double(QWheelEvent::DefaultDeltasPerStep) * 80.0 * shape_.unit;
    if (scrollBy(-by, event->position(), !fine)) {
        event->accept();
        emit wheeled();
    } else {
        event->ignore();
    }
}

bool TabFlow::eventFilter(QObject* watched, QEvent* event)
{
    // Window deactivation releases DragHandler grabs as UngrabExclusive, so
    // cancel local drags before Qt turns that into a drop.
    if (held_ && !guest_ && watched == dragWindow_
        && (event->type() == QEvent::WindowDeactivate || event->type() == QEvent::Hide))
        cancel();
    return QQuickItem::eventFilter(watched, event);
}

void TabFlow::updatePolish() { arrange(); }

TabFlow::Tabs TabFlow::shownOrder() const
{
    Tabs shown = order_;
    if (!held_)
        return shown;
    std::erase_if(shown, [&](const Tab* tab) {
        return tab == held_ || (held_->item->head() && tab->item->folder() == held_->item->tabId());
    });
    shown.insert(shown.begin() + std::clamp(slot_, 0, int(shown.size())), held_);
    return shown;
}

// Edges between the pixels of the screen look blurred.
QRectF TabFlow::onPixels(const QRectF& rect) const
{
    const double density = window() ? window()->effectiveDevicePixelRatio() : 1;
    const auto snapped = [&](double x) { return std::round(x * density) / density; };
    return QRectF(QPointF(snapped(rect.left()), snapped(rect.top())), QPointF(snapped(rect.right()), snapped(rect.bottom())));
}

void TabFlow::arrange()
{
    const bool column = shape_.arrangement == TabArrangement::Column;
    if (!tabsModel_ || width() <= 0 || (column && height() <= 0))
        return;
    const Tabs shown = shownOrder();
    const int pinned = int(std::ranges::count_if(shown, &Tab::pinned));
    const auto chosen = std::ranges::find(shown, currentTab());
    const int current = chosen == shown.end() ? -1 : int(chosen - shown.begin());
    shape_.width = width();
    shape_.height = column ? height() : folded_ ? 1 : greatestHeight_; // One line there is always.

    std::vector<TabTraits> traits(shown.size());
    for (int i = 0; i < int(shown.size()); ++i) {
        const TabItem& item = *shown[i]->item;
        if (shape_.snug)
            traits[i].width = item.ownWidth();
        else if (item.head())
            traits[i] = {item.ownWidth(), i};
        else if (const int head = i > 0 ? traits[i - 1].head : -1; head >= 0) {
            const int folder = shown[i] == held_ ? folderAt(shown, i) : item.folder();
            traits[i].head = folder == shown[head]->item->folder() ? head : -1;
        }
    }
    TabLayout next = arrangeTabs(shape_, int(shown.size()), pinned, current, traits);
    const auto scrollTo = [&](double& scroll, double wanted) {
        if (scroll == wanted)
            return;
        scroll = wanted;
        next = arrangeTabs(shape_, int(shown.size()), pinned, current, traits);
    };
    scrollTo(shape_.scroll, std::clamp(shape_.scroll, 0.0, next.range));
    scrollTo(shape_.pinnedScroll, std::clamp(shape_.pinnedScroll, 0.0, next.pinnedRange));
    if (reveals_ && !held_ && current >= 0) {
        wheel_.stop();
        scrollTo(current < pinned && shape_.pinnedApart && !column ? shape_.pinnedScroll : shape_.scroll, scrollToTab(shape_, next, pinned, current, traits));
    }

    // Tabs keep to the edge of the bar while only its size changes.
    bool glides = glides_ || shown != laidOut_;
    for (int i = 0; !glides && i < next.count(); ++i)
        glides = shown[i]->line != next.places[i].line || (!column && shown[i]->compact != next.places[i].compact);
    glides = glides && ready_ && !still_;
    glides_ = false;

    placeTroughs(next, glides);
    for (int i = 0; i < next.count(); ++i)
        place(*shown[i], next.places[i], glides);
    for (Tab* tab : order_) {
        if (!tab->hidden && std::ranges::find(shown, tab) == shown.end()) {
            tab->hidden = true;
            tab->motion.leave();
        }
    }
    // Those that leave go up with the lines that are not needed any more.
    for (Tab* tab : leaving_) {
        QRectF rect = tab->motion.end();
        const double over = rect.bottom() - next.area.bottom();
        if (!column && over > 0)
            tab->motion.aim(rect.translated(0, -over));
    }
    laidOut_ = shown;
    layout_ = std::move(next);
    ready_ = true;
    movePill();
    tellStates();
    start();
    showNow();
    emit arranged();
}

void TabFlow::placeTroughs(const TabLayout& next, bool glides)
{
    const auto put = [&](TabMotion& trough, const QRectF& wanted) {
        const QRectF rect = onPixels(wanted);
        if (rect.isEmpty())
            ready_ ? trough.leave() : trough.vanish();
        else if (trough.leaves())
            trough.appear(rect, ready_);
        else
            glides ? trough.aim(rect) : trough.shift(rect);
    };
    put(pinnedTrough_, next.pinnedTrough);
    put(openTrough_, next.openTrough);
    // It is as wide as the bar at any time, also when that makes for another
    // number of tabs in a line.
    RectMotion& open = openTrough_.way();
    open.width = {open.width.target, 0, open.width.target};

    const auto follow = [&](RectMotion& motion, const QRectF& wanted) {
        const QRectF rect = onPixels(wanted);
        if (!ready_ || still_ || rect.isEmpty() || motion.end().isEmpty())
            motion.jump(rect);
        else
            glides ? motion.aim(rect) : motion.shift(rect);
    };
    follow(pinnedLine_, next.pinnedLine);
    follow(view_, next.view);

    if (!glides)
        height_.value += next.height - height_.target;
    height_.target = next.height;
}

void TabFlow::place(Tab& tab, const TabPlace& place, bool glides)
{
    const QRectF rect = onPixels(place.rect);
    const int line = std::exchange(tab.line, place.line);
    tab.compact = place.compact;
    tab.stuck = place.stuck;
    if (!std::exchange(tab.placed, true) || std::exchange(tab.hidden, false)) {
        // In a new line it comes along with the edge of the bar.
        const bool below = shape_.arrangement != TabArrangement::Column && place.line > (laidOut_.empty() ? 0 : laidOut_.back()->line);
        const double behind = below && glides ? height_.value - height_.target : 0;
        tab.motion.appear(rect.translated(0, behind), ready_);
        tab.motion.aim(rect);
    } else if (&tab == held_) {
        // Only its size: it is where the pointer is.
        tab.motion.way().width.target = rect.width();
        tab.motion.way().height.target = rect.height();
    } else if (!glides) {
        tab.motion.shift(rect);
    } else if (line != place.line && shape_.arrangement != TabArrangement::Column && &tab != currentTab()) {
        tab.motion.hop(rect);
    } else {
        tab.motion.aim(rect);
    }
}

void TabFlow::movePill()
{
    const Tab* tab = currentTab();
    if (!tab) {
        pillOwner_ = nullptr;
    } else if (tab->item != pillOwner_) {
        const Tab* before = find(pillOwner_);
        pillShift_.finish();
        if (before && slides_ && !still_ && !tab->motion.appearing()) {
            const QRectF from = before->motion.rect();
            const QRectF to = tab->motion.rect();
            pillShift_.jump(QRectF(from.topLeft() - to.topLeft(), from.size() - to.size()));
            pillShift_.aim({});
        }
        pillOwner_ = tab->item;
    }
    slides_ = false;
}

void TabFlow::tellStates()
{
    const auto quiet = [&](const Tab* tab) { return tab->item->tabId() != current_ && !tab->item->hovered() && tab != held_; };
    // Not at slot_: when others have closed during the drag, that may be past the end.
    const auto held = std::ranges::find(laidOut_, held_);
    const int heldFolder = held == laidOut_.end() ? 0 : folderAt(laidOut_, int(held - laidOut_.begin()));
    const auto folderOf = [&](const Tab* tab) { return tab == held_ ? heldFolder : tab->item->folder(); };
    for (const auto& one : all_) {
        const Tab* tab = one.get();
        TabItem::State state;
        state.current = tab->item->tabId() == current_ && !tab->leaving;
        state.amongPinned = tab->pinned;
        state.compact = tab->compact;
        state.held = tab == held_;
        state.leaving = tab->leaving;
        state.restWidth = tab->motion.end().width();
        state.buried = !tab->compact && shape_.arrangement != TabArrangement::Column && state.restWidth < 30 * shape_.unit;
        const auto place = std::ranges::find(laidOut_, tab);
        if (place != laidOut_.end() && place != laidOut_.begin() && shape_.arrangement != TabArrangement::Column) {
            const Tab* before = *(place - 1);
            // Not where tabs are pressed together so far that lines crowd.
            const auto bare = [&](const Tab* tab) {
                return quiet(tab) && !tab->pinned && tab->item->tint().alpha() == 0 && tab->motion.end().width() > 8 * shape_.unit;
            };
            state.parted = before->line == tab->line && folderOf(before) == folderOf(tab) && bare(before) && bare(tab);
        }
        if (const int folder = folderOf(tab); folder != 0 && place != laidOut_.end()) {
            // Past those of which nothing is seen at the end of a line.
            const auto goesOn = [&](auto from, const auto& to) {
                for (; from != to && folderOf(*from) == folder && (*from)->line == tab->line; ++from)
                    if ((*from)->motion.end().width() > 0)
                        return true;
                return false;
            };
            state.inFolder = true;
            state.folderBegins = !goesOn(std::make_reverse_iterator(place), laidOut_.rend());
            state.folderEnds = !goesOn(place + 1, laidOut_.end());
        }
        tab->item->setState(state);
    }
}

// Movement

void TabFlow::start() { ticker_.start(); }

void TabFlow::step(double seconds)
{
    if (wheel_.running()) {
        (wheelsPinned_ ? shape_.pinnedScroll : shape_.scroll) = wheel_.advance(seconds);
        arrange();
    }
    scrollAtEnds(seconds);
    bool settled = !wheel_.running() && edgeScrollPush() == 0;
    for (const auto& tab : all_) {
        tab->motion.advance(seconds);
        settled = settled && tab->motion.settled();
    }
    for (TabMotion* trough : {&pinnedTrough_, &openTrough_}) {
        trough->advance(seconds);
        settled = settled && trough->settled();
    }
    for (RectMotion* motion : {&pinnedLine_, &view_, &pillShift_}) {
        motion->advance(seconds);
        settled = settled && motion->settled(kSettled);
    }
    height_.advance(kTabSpring, seconds);
    lift_.advance(kTabSpring, seconds);
    settled = settled && height_.settled(kTabSpring, kSettled) && lift_.settled(kTabSpring, 0.002);
    if (settled) {
        for (const auto& tab : all_)
            tab->motion.finish();
        for (TabMotion* trough : {&pinnedTrough_, &openTrough_})
            trough->finish();
        for (RectMotion* motion : {&pinnedLine_, &view_, &pillShift_})
            motion->finish();
        height_.finish();
        lift_.finish();
        if (!held_)
            lifted_ = nullptr;
        ticker_.stop();
    }
    // Later: this may run while something goes through the tabs, see Ticker.
    if (std::ranges::any_of(leaving_, [](const Tab* tab) { return tab->motion.gone(); }))
        QMetaObject::invokeMethod(this, &TabFlow::clearGone, Qt::QueuedConnection);
    if (held_)
        followPointer();
    showNow();
}

void TabFlow::clearGone()
{
    const auto gone = std::ranges::stable_partition(leaving_, [](const Tab* tab) { return !tab->motion.gone(); });
    const Tabs tabs(gone.begin(), gone.end());
    leaving_.erase(gone.begin(), gone.end());
    for (Tab* tab : tabs)
        destroy(tab);
}

// The width of a column changes in its own time, while tabs may be on their way
// between tiles and lines: they stay whole and within it.
QRectF TabFlow::inColumn(QRectF rect) const
{
    const QRectF& area = layout_.area;
    rect.setWidth(std::clamp(rect.width(), std::min(rect.height(), area.width()), area.width()));
    // From its edge: right() less the width can be a hair less than left().
    rect.moveLeft(area.left() + std::clamp(rect.left() - area.left(), 0.0, area.width() - rect.width()));
    return rect;
}

void TabFlow::showNow()
{
    const bool column = shape_.arrangement == TabArrangement::Column;
    const QRectF view = view_.now();
    scroller_->setPosition(view.topLeft());
    scroller_->setSize(view.size());
    const bool unfolding = shape_.arrangement == TabArrangement::Rows && std::abs(view.height() - layout_.view.height()) > 0.5;
    scroller_->setClip(clips() && (layout_.range > 0 || unfolding));
    const auto stuck = std::ranges::find_if(order_, [&](const Tab* tab) { return column && tab->stuck && tab != lifted_; });
    const double covered = stuck == order_.end() ? 0 : std::clamp((*stuck)->motion.rect().bottom() - view.top(), 0.0, view.height());
    below_->setPosition({0, covered});
    below_->setSize({view.width(), view.height() - covered});
    below_->setClip(covered > 0);

    const Tab* chosen = currentTab();
    const auto show = [&](QQuickItem* item, const Tab& tab, const QRectF& rect, double z) {
        const bool scrolls = clips() && !tab.pinned && &tab != lifted_;
        const bool goesBelow = scrolls && !(column && tab.stuck);
        QQuickItem* parent = goesBelow ? below_ : scrolls ? scroller_ : this;
        if (item->parentItem() != parent)
            item->setParentItem(parent);
        item->setPosition(rect.topLeft() - (scrolls ? view.topLeft() : QPointF()) - QPointF(0, goesBelow ? covered : 0));
        item->setSize(rect.size());
        // Rows come and go with the room for them.
        const double room = scrolls && unfolding ? std::clamp((view.bottom() - rect.top()) / rect.height(), 0.0, 1.0) : 1;
        item->setOpacity(tab.motion.opacity() * room * room);
        item->setZ(z);
        item->setScale(&tab == lifted_ ? 1 + kLiftedGrowth * lift_.value : 1);
        item->setVisible(tab.motion.opacity() > 0 && rect.width() > 0.5 && (!scrolls || !scroller_->clip() || rect.intersects(view)));
    };
    for (const auto& one : all_) {
        const Tab& tab = *one;
        if (!tab.placed)
            continue;
        const double z = tab.leaving ? -4 : tab.motion.appearing() ? (&tab == chosen ? -2 : -3) : &tab == lifted_ ? 5 : &tab == chosen ? 2 : 0;
        show(tab.item, tab, column && &tab != lifted_ ? inColumn(tab.motion.rect()) : tab.motion.rect(), z);
    }
    if (pill_) {
        if (chosen && chosen->placed) {
            const QRectF at = column && chosen != lifted_ ? inColumn(chosen->motion.rect()) : chosen->motion.rect();
            const QRectF shift = pillShift_.now();
            // On its way to another tab it goes below the text of all.
            const double z = shift.isNull() && shift.topLeft().isNull() ? chosen->item->z() - 0.5 : -1;
            show(pill_, *chosen, QRectF(at.topLeft() + shift.topLeft(), at.size() + shift.size()), z);
        } else {
            pill_->setVisible(false);
        }
    }
    if (!column)
        setImplicitHeight(height_.value);
    emit moved();
}

// Scrolling

void TabFlow::setScroll(double scroll)
{
    wheel_.stop();
    const double wanted = std::clamp(scroll, 0.0, layout_.range);
    if (wanted == shape_.scroll)
        return;
    shape_.scroll = wanted;
    reveals_ = false;
    polish();
}

bool TabFlow::scrollBy(double distance, QPointF at, bool smooth)
{
    if (distance == 0)
        return false;
    const bool inPinned = !layout_.pinnedTrough.isEmpty() && at.y() < layout_.pinnedTrough.bottom();
    const double range = inPinned ? layout_.pinnedRange : layout_.range;
    const bool rows = shape_.arrangement == TabArrangement::Rows && !inPinned;
    if (range <= 0 || (rows && folded_))
        return false;
    double& scroll = inPinned ? shape_.pinnedScroll : shape_.scroll;
    if (inPinned != std::exchange(wheelsPinned_, inPinned))
        wheel_.stop();
    if (smooth && !still_) {
        wheel_.scrollBy(distance, scroll, 0, range);
        if (!wheel_.running())
            return false;
        reveals_ = false;
        start();
        return true;
    }
    wheel_.stop();
    const double wanted = std::clamp(scroll + distance, 0.0, range);
    if (wanted == scroll)
        return false;
    reveals_ = false;
    scroll = wanted;
    polish();
    return true;
}

// Dragging

void TabFlow::take(TabItem* item, QPointF at)
{
    Tab* tab = find(item);
    if (!tab || held_)
        return;
    const QRectF rect = tab->motion.rect();
    held_ = lifted_ = tab;
    guest_ = false;
    heightAtTake_ = layout_.height;
    pointer_ = mapToScene(at);
    grab_ = {(at.x() - rect.x()) / std::max(1.0, rect.width()), (at.y() - rect.y()) / std::max(1.0, rect.height())};
    slot_ = int(std::ranges::find(order_, tab) - order_.begin());
    lift_.target = still_ ? 0 : 1;
    watchDragWindow();
    glides_ = true;
    arrange(); // Now: with a folder others go out of sight, and places count without them.
}

void TabFlow::welcome(int id, QPointF at)
{
    const auto found = std::ranges::find_if(order_, [&](const Tab* tab) { return tab->item->tabId() == id; });
    Q_ASSERT(found != order_.end() && !held_);
    held_ = lifted_ = *found;
    std::erase(laidOut_, held_); // It has no place yet.
    guest_ = true;
    pointer_ = mapToScene(at);
    grab_ = {0.5, 0.5};
    slot_ = slotAt(at);
    lift_ = still_ ? SpringState{} : SpringState{1, 0, 1};
    glides_ = true;
    arrange();
    held_->motion.appear(held_->motion.end(), false); // It has been in sight all the time.
    followPointer();
    showNow();
}

void TabFlow::carry(QPointF at)
{
    if (!held_)
        return;
    pointer_ = mapToScene(at);
    followPointer();
    if (edgeScrollPush() != 0)
        start();
    showNow();
}

void TabFlow::followPointer()
{
    // The line of the pinned tabs goes as the last of them leaves it. The
    // pointer, which was over the bar, still is then.
    const QPointF at = mapFromScene(pointer_);
    const QRectF bar(0, 0, width(), std::max(layout_.height, heightAtTake_));
    const int slot = slot_;
    const bool pinned = held_->pinned;
    // Later: this runs in the middle of an event of the tab, which goes away
    // with the answer.
    if (!guest_ && distanceTo(bar, at) > kDetachDistance * shape_.unit) {
        QMetaObject::invokeMethod(this, [this, tab = held_] {
            if (tab != held_ || guest_)
                return;
            // Let go first: the answer may bring the tab back at once, and it
            // must not be torn out again by the moves that are still to come.
            const int id = tab->item->tabId();
            endDrag();
            emit detached(id, mapFromScene(pointer_));
        }, Qt::QueuedConnection);
    }
    slot_ = slotAt(at);
    if (slot_ != slot || held_->pinned != pinned) {
        glides_ = true;
        arrange();
    }
    RectMotion& way = held_->motion.way();
    const QSizeF size(way.width.value, way.height.value);
    QPointF corner = at - QPointF(grab_.x() * size.width(), grab_.y() * size.height());
    const QRectF& area = layout_.area;
    corner = {std::clamp(corner.x(), area.left(), std::max(area.left(), area.right() - size.width())),
              std::clamp(corner.y(), area.top(), std::max(area.top(), area.bottom() - size.height()))};
    way.x = {corner.x(), 0, corner.x()};
    way.y = {corner.y(), 0, corner.y()};
}

// The tab that is dragged takes the place that the pointer is in, and becomes
// a pinned one among those.
int TabFlow::slotAt(QPointF at)
{
    Tab* nearest = nullptr;
    QRectF place;
    const auto closer = [&](const QRectF& rect) {
        const double line = distanceTo(rect.top(), rect.bottom(), at.y());
        const double nearestLine = distanceTo(place.top(), place.bottom(), at.y());
        return line != nearestLine ? line < nearestLine
                                   : distanceTo(rect.left(), rect.right(), at.x()) < distanceTo(place.left(), place.right(), at.x());
    };
    for (int i = 0; i < int(laidOut_.size()); ++i) {
        const QRectF& rect = layout_.places[i].rect;
        // Behind the head of a folder that is kept there are tabs of it.
        if (layout_.places[i].stuck || (nearest && !closer(rect)))
            continue;
        nearest = laidOut_[i];
        place = rect;
    }
    if (!nearest)
        return 0;
    if (nearest == held_)
        return slot_;
    const int index = int(std::ranges::find(laidOut_, nearest) - laidOut_.begin());
    const auto own = std::ranges::find(laidOut_, held_);
    const bool isNew = own == laidOut_.end();
    const bool column = shape_.arrangement == TabArrangement::Column && !nearest->pinned;
    // A narrow one passes a wide one only as far as it is under the pointer
    // then. Otherwise they would change places back again at the next move.
    if (!isNew && !column && nearest->line == held_->line && nearest->pinned == held_->pinned) {
        const double wide = layout_.places[own - laidOut_.begin()].rect.width();
        if (index < own - laidOut_.begin() ? at.x() > place.left() + wide : at.x() < place.right() - wide)
            return slot_;
    }
    const bool behind = column ? at.y() > place.center().y() : at.x() > place.center().x();
    const int slot = isNew && behind ? index + 1 : index;
    if (!held_->item->head()) {
        held_->pinned = nearest->pinned;
        return slot;
    }
    // Folders do not lie in others, nor among the pinned tabs.
    Tabs others = laidOut_;
    std::erase(others, held_);
    int free = std::clamp(slot, int(std::ranges::count_if(others, &Tab::pinned)), int(others.size()));
    while (free > 0 && free < int(others.size()) && others[free]->item->folder() != 0 && !others[free]->item->head()
           && others[free]->item->folder() == others[free - 1]->item->folder())
        free += slot > slot_ ? 1 : -1;
    return free;
}

int TabFlow::folderAt(const Tabs& shown, int place) const
{
    const Tab* tab = shown[place];
    if (tab->item->head())
        return tab->item->folder();
    if (tab->pinned || place == 0)
        return 0;
    const int before = shown[place - 1]->item->folder();
    const bool between = place + 1 < int(shown.size()) && shown[place + 1]->item->folder() == before && !shown[place + 1]->item->head();
    return between || tab->item->folder() == before ? before : 0;
}

double TabFlow::edgeScrollPush() const
{
    if (!held_ || held_->pinned || layout_.range <= 0)
        return 0;
    const bool line = shape_.arrangement == TabArrangement::Row;
    const QPointF pointer = mapFromScene(pointer_);
    const double at = line ? pointer.x() : pointer.y();
    const double low = line ? layout_.view.left() : layout_.view.top();
    const double high = line ? layout_.view.right() : layout_.view.bottom();
    const double zone = kScrollZone * shape_.unit;
    const double push = std::clamp((at - high) / zone + 1, 0.0, 1.0) - std::clamp((low - at) / zone + 1, 0.0, 1.0);
    return (push > 0 && shape_.scroll < layout_.range) || (push < 0 && shape_.scroll > 0) ? push : 0;
}

void TabFlow::scrollAtEnds(double seconds)
{
    const double push = edgeScrollPush();
    if (push == 0)
        return;
    const double wanted = std::clamp(shape_.scroll + push * kScrollSpeed * shape_.unit * seconds, 0.0, layout_.range);
    if (wanted == shape_.scroll)
        return;
    wheel_.stop();
    shape_.scroll = wanted;
    arrange();
}

void TabFlow::drop()
{
    if (!held_)
        return;
    Tab* tab = held_;
    if (tab->item->tabId() == current_)
        stayed_ = current_;
    const Tabs shown = shownOrder();
    const auto place = std::ranges::find(shown, tab);
    const Tab* before = place + 1 == shown.end() ? nullptr : *(place + 1);
    const int folder = folderAt(shown, int(place - shown.begin()));
    const auto isNext = [&] {
        for (auto at = std::ranges::find(order_, tab) + 1; at != order_.end(); ++at)
            if (std::ranges::find(shown, *at) != shown.end())
                return *at == before;
        return before == nullptr;
    };
    if (guest_ || !isNext() || tab->pinned != tab->item->pinned() || folder != tab->item->folder())
        emit dropped(tab->item->tabId(), before ? before->item->tabId() : 0, tab->pinned, folder);
    if (held_ == tab)
        endDrag();
}

void TabFlow::cancel()
{
    if (held_)
        endDrag();
}

void TabFlow::watchDragWindow()
{
    unwatchDragWindow();
    if (auto* current = window()) {
        dragWindow_ = current;
        current->installEventFilter(this);
    }
}

void TabFlow::unwatchDragWindow()
{
    if (dragWindow_) {
        dragWindow_->removeEventFilter(this);
        dragWindow_ = nullptr;
    }
}

void TabFlow::endDrag()
{
    unwatchDragWindow();
    held_->pinned = held_->item->pinned();
    held_ = nullptr;
    guest_ = false;
    lift_.target = 0;
    disturb();
}

} // namespace glass_ui
