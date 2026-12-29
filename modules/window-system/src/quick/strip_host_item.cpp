// SPDX-License-Identifier: MIT
#include "strip_host_item.hpp"

#include "caption_buttons.hpp"
#include "chrome/strip_layout.hpp"
#include "edge_bar_item.hpp"
#include "main_menu.hpp"
#include "popup_menu.hpp"
#include "qml_scene_component.hpp"
#include "status_strip_model.hpp"
#include "tool_strip_model.hpp"
#include "window_drag_area_item.hpp"

#include <window_system/ui_scale.hpp>
#include <glass_ui/context_menu.hpp>

#include <QCoreApplication>
#include <QKeyEvent>
#include <QQuickWindow>
#include <QScopedValueRollback>
#include <QtMath>

#include <algorithm>
#include <ranges>
#include <utility>

namespace window_system::quick {
namespace {

const QString titleStrip = QStringLiteral("title");
const QString tabStrip = QStringLiteral("tabs");
const QString statusStrip = QStringLiteral("status");
constexpr int newBlankWidth = 40;
// How far from a row the pointer still belongs to it, and how far beyond the
// last one a strip gets a row of its own.
constexpr int rowSlack = 4;
constexpr int newRowReach = 24;
// Tabs fill their row. Beside the window buttons they leave this to carry the
// window by.
constexpr int dragRoom = 40;

} // namespace

StripHostItem::StripHostItem(QQuickItem* parent)
    : QQuickItem(parent), topGround_(new WindowDragAreaItem(this)), bottomGround_(new WindowDragAreaItem(this))
{
    setObjectName(QStringLiteral("Strips"));
    topGround_->setObjectName(QStringLiteral("TopStripGround"));
    bottomGround_->setObjectName(QStringLiteral("BottomStripGround"));
    for (auto* ground : {topGround_, bottomGround_}) {
        ground->maximizeRequested = [this] { if (const auto callback = maximizeRequested) callback(); };
        ground->carriesTabs = [this] { return carriesTabs && carriesTabs(); };
        ground->carryRequested = [this](QPoint point) { if (const auto callback = carryRequested) callback(point); };
        ground->menuRequested = [this](QPoint point, QRect anchor) { if (const auto callback = menuRequested) callback(point, anchor); };
    }
}

StripHostItem::~StripHostItem() = default;

void StripHostItem::setMenu(const QString& id, MainMenu& menu)
{
    menu_ = &menu;
    if (menuId_ == id) return;
    if (auto* strip = strips_.take(menuId_)) delete strip;
    menuId_ = id;
}

void StripHostItem::setTitle(const QString& title)
{
    title_ = title;
    if (auto* strip = strips_.value(titleStrip)) strip->setText(title);
}

void StripHostItem::setGround(const QColor& ground)
{
    ground_ = ground;
    for (auto* strip : std::as_const(strips_)) strip->setGround(ground);
}

QQuickItem* StripHostItem::tabPlace() const
{
    const auto* strip = strips_.value(tabStrip);
    return strip ? strip->tabPlace() : nullptr;
}

void StripHostItem::setTabs(bool shown, ToolbarArea area)
{
    if (tabsShown_ == shown && tabsArea_ == area) return;
    endDrag(false);
    tabsShown_ = shown;
    tabsArea_ = area;
    placeTabs();
    syncStrips();
    relayout(false);
}

void StripHostItem::setPanels(ToolbarArea side, EdgeBarItem& panels)
{
    panels_[size_t(side)] = &panels;
    connect(&panels, &EdgeBarItem::shownChanged, this, [this] {
        showItself();
        relayout(false);
    });
}

void StripHostItem::showOnlyPanels(bool only)
{
    if (std::exchange(onlyPanels_, only) == only) return;
    endDrag(false);
    showItself();
    relayout(false);
}

void StripHostItem::showStatus(bool shown)
{
    if (statusShown_ == shown) return;
    endDrag(false);
    statusShown_ = shown;
    showItself();
    if (rowOf(statusStrip) >= 0) relayout(false);
}

void StripHostItem::showItself()
{
    setVisible(!onlyPanels_ || statusShown_ || std::ranges::any_of(panels_, [](const auto& panels) { return panels && panels->shown(); }));
    if (captionButtons_) captionButtons_->setVisible(!onlyPanels_);
}

// It is on the side of the content that the tab bar has everywhere else too.
void StripHostItem::placeTabs()
{
    const int row = rowOf(tabStrip);
    if (row < 0 || layout_.rows.at(row).area == tabsArea_) return;
    const int count = int(layout_.rows.size());
    const int target = ensureStripRow(layout_.rows, tabsArea_, 0);
    take(tabStrip);
    auto& strips = layout_.rows[target].strips;
    strips.insert(strips.indexOf(titleStrip) + 1, tabStrip);
    dropBareRows(row, count);
}

void StripHostItem::setCaptionButtons(CaptionButtons* buttons)
{
    delete captionButtons_;
    captionButtons_ = buttons;
    buttons->setVisible(!onlyPanels_);
    relayout(true);
}

void StripHostItem::sync(const QVector<CommandToolbarDescription>& toolbars, const QJsonObject& saved)
{
    toolbars_ = toolbars;
    restoreLayout(saved);
    syncStrips();
    relayout(false);
    if (popup_) popup_->requestRefresh();
}

StripLayoutSnapshot StripHostItem::defaultLayout() const
{
    StripLayoutSnapshot layout;
    layout.rows.append({ToolbarArea::Top, {menuId_, blankStrip(1), titleStrip, tabStrip, blankStrip(2)}});
    for (const auto& [toolbar, actions, shown] : toolbars_) {
        layout.rows[ensureStripRow(layout.rows, toolbar.area, toolbar.row)].strips.append(toolbar.id);
        layout.strips[toolbar.id].excluded = toolbar.hidden;
        layout.strips[toolbar.id].visible = shown;
    }
    layout.rows[ensureStripRow(layout.rows, ToolbarArea::Top, 1)].strips.append(panelStrip(ToolbarArea::Top));
    if (status_) layout.rows[ensureStripRow(layout.rows, ToolbarArea::Bottom, 0)].strips.append(statusStrip);
    for (const auto& strip : hosted_) {
        layout.rows[ensureStripRow(layout.rows, strip.area, 0)].strips.append(strip.id);
        layout.strips[strip.id].visible = strip.shown;
    }
    layout.rows[ensureStripRow(layout.rows, ToolbarArea::Bottom, 0)].strips.append(panelStrip(ToolbarArea::Bottom));
    return layout;
}

void StripHostItem::restoreLayout(const QJsonObject& saved)
{
    const auto defaults = defaultLayout();
    // A sync after an edit here, or one about something else, changes nothing.
    if (saved == applied_ && defaults.rows == defaultRows_) return;
    endDrag(false);
    pullOriginal_.reset();
    applied_ = saved;
    defaultRows_ = defaults.rows;
    if (saved.isEmpty()) layout_ = defaults;
    else {
        // The validation of the layout file refuses what could not be decoded.
        const auto restored = decodeStripLayout(saved, defaults);
        Q_ASSERT(restored);
        layout_ = *restored;
    }
    placeTabs();
    committed_ = currentLayout();
}

StripItem::Kind StripHostItem::kindOf(const QString& id) const
{
    return isBlankStrip(id) ? StripItem::Blank : id == menuId_ ? StripItem::Menu
        : id == titleStrip ? StripItem::Title : id == tabStrip ? StripItem::Tabs : isPanelStrip(id) ? StripItem::Panels
        : id == statusStrip ? StripItem::Status : hosted(id) ? StripItem::Hosted : StripItem::Tools;
}

const StripHostItem::HostedStrip* StripHostItem::hosted(const QString& id) const
{
    const auto found = std::ranges::find(hosted_, id, &HostedStrip::id);
    return found == hosted_.end() ? nullptr : &*found;
}

StripItem* StripHostItem::createStrip(const QString& id)
{
    const auto kind = kindOf(id);
    QObject* content = nullptr;
    if (kind == StripItem::Menu) content = menu_;
    else if (kind == StripItem::Tools) content = new ToolStripModel;
    else if (kind == StripItem::Panels) content = panels_[id == panelStrip(ToolbarArea::Top) ? 0 : 1];
    else if (kind == StripItem::Status) content = status_;
    auto* strip = qobject_cast<StripItem*>(createSceneItem(SceneComponent::Strip, *this,
        {{"kind", kind}, {"content", QVariant::fromValue(content)}}));
    if (kind == StripItem::Tools) content->setParent(strip);
    strip->host_ = this;
    strip->id_ = id;
    strip->setObjectName(QStringLiteral("Strip/") + id);
    strip->setGround(ground_);
    if (kind == StripItem::Title) strip->setText(title_);
    if (kind == StripItem::Menu) menu_->setView(strip);
    emit strip->stripIdChanged();
    connect(strip, &StripItem::asked, this, &QQuickItem::polish);
    connect(strip, &QQuickItem::implicitHeightChanged, this, &QQuickItem::polish);
    return strip;
}

QVector<MenuItemDescription> StripHostItem::itemsOf(const QString& id) const
{
    if (id == menuId_) return menu_->items();
    for (const auto& [toolbar, actions, shown] : toolbars_) if (toolbar.id == id) return actions;
    return {};
}

void StripHostItem::syncStrips()
{
    QSet<QString> live;
    for (const auto& row : std::as_const(layout_.rows)) for (const auto& id : row.strips) {
        live.insert(id);
        auto& strip = strips_[id];
        if (!strip) strip = createStrip(id);
        const auto preference = layout_.strips.value(id);
        strip->setArranging({.locked = layout_.locked, .held = drag_ && drag_->id == id, .any = drag_.has_value(),
            .filling = strip->kind() == StripItem::Blank && preference.width < 0});
        if (strip->kind() != StripItem::Tools) continue;
        auto shown = itemsOf(id);
        shown.removeIf([&](const auto& item) { return !item.action.visible || preference.excluded.contains(item.id); });
        qobject_cast<ToolStripModel*>(strip->content())->show(shown);
    }
    for (auto it = strips_.begin(); it != strips_.end();) {
        if (live.contains(it.key())) { ++it; continue; }
        it.value()->deleteLater(); // Its own menu may have asked for it.
        it.value()->setVisible(false);
        it = strips_.erase(it);
    }
}

bool StripHostItem::isShown(const QString& id) const
{
    if (isPanelStrip(id)) {
        const auto& panels = panels_[id == panelStrip(ToolbarArea::Top) ? 0 : 1];
        return panels && panels->shown();
    }
    if (id == statusStrip) return statusShown_;
    if (onlyPanels_) return false;
    if (id == tabStrip) return tabsShown_ && tabsFit_;
    return layout_.strips.value(id).visible && (id != titleStrip || !tabsShown_ || !tabsFit_);
}

bool StripHostItem::isBare(const StripRow& row) const
{
    return std::ranges::none_of(row.strips, [this](const QString& id) { return !isBlankStrip(id) && isShown(id); });
}

void StripHostItem::relayout(bool leaps)
{
    if (arranging_) return;
    leaps = leaps || !window() || !window()->isVisible(); // Nobody sees where it comes from.
    const QScopedValueRollback guard(arranging_, true);
    for (const auto& strip : hosted_) {
        const auto item = strips_.value(strip.id);
        if (!item || item->content() || !isShown(strip.id)) continue;
        auto* content = strip.create();
        content->setParent(item);
        item->setContent(content);
    }
    const int gap = uiPixels(stripGap), line = uiPixels(stripLineHeight), end = qRound(width());
    shownRows_.clear();
    minimumWidth_ = 0;

    if (captionButtons_) {
        captionButtons_->setLineHeight(line + 2 * gap);
        captionButtons_->setSize({qreal(qCeil(captionButtons_->implicitWidth())), captionButtons_->implicitHeight()});
        captionButtons_->setPosition({captionButtons_->leading() ? 0 : end - captionButtons_->width(), 0});
    }
    const auto wish = [this](const QString& id) {
        const int width = layout_.strips.value(id).width;
        return StripWish{strips_.value(id)->size(), width < 0 ? -1 : uiPixels(width)};
    };
    // How far a row reaches; the first one lies beside the window buttons.
    const auto reach = [&](bool besideButtons, bool tabs) {
        int from = gap, to = end - gap;
        if (besideButtons && captionButtons_ && !onlyPanels_) {
            const int taken = qCeil(captionButtons_->width());
            const int free = tabs ? uiPixels(dragRoom) : 0;
            if (captionButtons_->leading()) from = taken + free; else to = end - taken - gap - free;
        }
        return std::pair{from, to};
    };
    // The room a row needs at least, with the tabs or with the title for them.
    const auto need = [&](const StripRow& row, bool tabs) {
        QVector<StripWish> wishes;
        for (const auto& id : row.strips)
            if (id == tabStrip ? tabs : id == titleStrip ? !tabs && layout_.strips.value(id).visible
                : isPanelStrip(id) || id == statusStrip ? isShown(id) : layout_.strips.value(id).visible)
                wishes.append(wish(id));
        return minimumRowWidth(wishes, gap);
    };
    if (const int row = rowOf(tabStrip); row >= 0) {
        const auto& own = layout_.rows.at(row);
        const auto first = std::ranges::find_if(layout_.rows, [&](const auto& each) {
            return each.area == ToolbarArea::Top && (&each == &own || !isBare(each)); });
        const auto [from, to] = reach(first != layout_.rows.end() && &*first == &own, true);
        const bool fit = need(own, true) <= to - from;
        if (std::exchange(tabsFit_, fit) != fit) emit tabsFitChanged();
    }
    // Puts a row at `y`, or above it, and returns its height.
    const auto lay = [&](int index, int y, bool above, bool besideButtons) {
        const auto& row = layout_.rows.at(index);
        QVector<StripItem*> strips;
        QVector<StripWish> wishes;
        int height = line;
        for (const auto& id : row.strips) {
            if (!isShown(id)) continue;
            auto* strip = strips_.value(id);
            strips.append(strip);
            wishes.append(wish(id));
            height = std::max(height, qCeil(strip->implicitHeight()));
        }
        // The tabs may leave it, for their place beside the content.
        const auto [least, most] = reach(besideButtons, false);
        minimumWidth_ = std::max(minimumWidth_, least + need(row, false) + end - most);
        const auto [first, last] = reach(besideButtons, row.strips.contains(tabStrip) && isShown(tabStrip));
        const auto places = layoutStripRow(wishes, first, last, end, gap);
        if (above) y -= height;
        for (int at = 0; at < strips.size(); ++at) {
            const qreal own = std::max(line, qCeil(strips.at(at)->implicitHeight()));
            strips.at(at)->setPlace(QRectF(places.at(at).x, above ? y + height - own : y, places.at(at).width, own), leaps);
        }
        shownRows_.append({index, QRectF(0, y, end, height)});
        return height;
    };

    int top = gap, bottom = qRound(height()) - gap;
    bool first = true, below = false;
    for (int index = 0; index < layout_.rows.size(); ++index) {
        const auto& row = layout_.rows.at(index);
        if (isBare(row)) {
            for (const auto& id : row.strips) strips_.value(id)->hidePlace();
            continue;
        }
        for (const auto& id : row.strips) if (!isShown(id)) strips_.value(id)->hidePlace();
        if (row.area == ToolbarArea::Top) {
            top += lay(index, top, false, first) + gap;
            first = false;
        } else {
            bottom -= lay(index, bottom, true, false) + gap;
            below = true;
        }
    }
    if (first && !onlyPanels_) {
        top += line + gap;
        if (captionButtons_) minimumWidth_ = std::max(minimumWidth_, qCeil(captionButtons_->width()));
    }
    const int topInset = first && onlyPanels_ ? 0 : top - gap, bottomInset = below ? qRound(height()) - bottom - gap : 0;
    topGround_->setSize({width(), qreal(topInset)});
    bottomGround_->setPosition({0, height() - bottomInset});
    bottomGround_->setSize({width(), qreal(bottomInset)});
    if (topInset == topInset_ && bottomInset == bottomInset_) return;
    topInset_ = topInset;
    bottomInset_ = bottomInset;
    emit insetsChanged();
}

void StripHostItem::geometryChange(const QRectF& now, const QRectF& previous)
{
    QQuickItem::geometryChange(now, previous);
    if (now.size() != previous.size()) relayout(true);
}

QJsonObject StripHostItem::currentLayout() const { return mergeRenderedStripLayout(applied_, encodeStripLayout(layout_)); }

void StripHostItem::commit()
{
    pullOriginal_.reset();
    syncStrips();
    relayout(false);
    const auto after = currentLayout();
    if (after == committed_) return;
    const auto before = std::exchange(committed_, after);
    applied_ = after;
    if (const auto callback = committed) callback(before, after);
}

QStringList StripHostItem::toolbarIds() const
{
    QStringList result;
    for (const auto& row : layout_.rows) result += row.strips;
    return result;
}

QString StripHostItem::toolbarTitle(const QString& id) const
{
    switch (kindOf(id)) {
    case StripItem::Blank: return QCoreApplication::translate("WindowSystem", "Blank");
    case StripItem::Menu: return QCoreApplication::translate("WindowSystem", "Menu");
    case StripItem::Title: return QCoreApplication::translate("WindowSystem", "Window title");
    case StripItem::Tabs: return QCoreApplication::translate("WindowSystem", "Tab bar");
    case StripItem::Panels:
        return id == panelStrip(ToolbarArea::Top) ? QCoreApplication::translate("WindowSystem", "Panels put away at the top")
                                                  : QCoreApplication::translate("WindowSystem", "Panels put away at the bottom");
    case StripItem::Status: return QCoreApplication::translate("WindowSystem", "Status bar");
    case StripItem::Hosted: return hosted(id)->title;
    case StripItem::Tools: break;
    }
    for (const auto& [toolbar, actions, shown] : toolbars_) if (toolbar.id == id) return toolbar.title;
    return {};
}

int StripHostItem::rowOf(const QString& id) const
{
    for (int row = 0; row < layout_.rows.size(); ++row) if (layout_.rows.at(row).strips.contains(id)) return row;
    return -1;
}

std::optional<ToolbarState> StripHostItem::toolbarState(const QString& id) const
{
    const int index = rowOf(id);
    if (index < 0) return {};
    const auto& row = layout_.rows.at(index);
    const auto preference = layout_.strips.value(id);
    const auto* strip = strips_.value(id);
    ToolbarState state;
    state.area = row.area;
    for (int before = 0; before < index; ++before) state.row += layout_.rows.at(before).area == row.area ? 1 : 0;
    state.index = int(row.strips.indexOf(id));
    state.width = preference.width;
    state.shownWidth = strip && strip->shown() ? qRound(strip->place().width() / uiPixelsF(1)) : 0;
    state.visible = id == statusStrip ? statusShown_ : preference.visible;
    state.locked = layout_.locked;
    state.hiddenItems = preference.excluded;
    return state;
}

QVector<QStringList> StripHostItem::toolbarRows(ToolbarArea area) const
{
    QVector<QStringList> result;
    for (const auto& row : layout_.rows) if (row.area == area) result.append(row.strips);
    return result;
}

bool StripHostItem::setToolbarVisible(const QString& id, bool visible)
{
    endDrag(false);
    if (rowOf(id) < 0 || id == tabStrip || isBlankStrip(id) || isPanelStrip(id)) return false;
    if (id == statusStrip) { // The window keeps that with its other bars.
        if (statusShown_ != visible) run(id, QStringLiteral("window.statusBar.toggle"));
        return true;
    }
    layout_.strips[id].visible = visible;
    commit();
    return true;
}

bool StripHostItem::setToolbarWidth(const QString& id, int width)
{
    endDrag(false);
    if (rowOf(id) < 0 || width < leastStripWidth) return false;
    layout_.strips[id].width = width;
    commit();
    return true;
}

bool StripHostItem::resetToolbarWidth(const QString& id)
{
    endDrag(false);
    if (rowOf(id) < 0) return false;
    layout_.strips[id].width = -1;
    commit();
    return true;
}

QString StripHostItem::newBlank() const
{
    // Another window of the kind may have added some since.
    const auto taken = applied_.value("strips").toObject();
    for (int number = 1;; ++number)
        if (const auto id = blankStrip(number); rowOf(id) < 0 && !taken.contains(id)) return id;
}

bool StripHostItem::addToolbarBlank(const QString& after)
{
    endDrag(false);
    const int row = rowOf(after);
    if (row < 0) return false;
    const auto id = newBlank();
    layout_.rows[row].strips.insert(layout_.rows.at(row).strips.indexOf(after) + 1, id);
    layout_.strips[id].width = newBlankWidth;
    commit();
    return true;
}

bool StripHostItem::removeToolbarBlank(const QString& id)
{
    endDrag(false);
    if (!isBlankStrip(id) || rowOf(id) < 0) return false;
    take(id);
    layout_.strips.remove(id);
    commit();
    return true;
}

bool StripHostItem::setToolbarItemVisible(const QString& id, const QString& item, bool visible)
{
    endDrag(false);
    const auto items = itemsOf(id);
    if (rowOf(id) < 0 || std::ranges::none_of(items, [&](const auto& each) { return each.id == item; })) return false;
    auto& preference = layout_.strips[id];
    preference.excluded.removeAll(item);
    if (!visible) preference.excluded.append(item);
    preference.width = -1; // As wide as what it shows now.
    commit();
    return true;
}

int StripHostItem::take(const QString& id)
{
    const int row = rowOf(id);
    layout_.rows[row].strips.removeOne(id);
    return row;
}

void StripHostItem::dropBareRows(int left, int untouched)
{
    for (int index = int(layout_.rows.size()) - 1; index >= 0; --index) {
        if (index < untouched && index != left) continue;
        const auto& strips = layout_.rows.at(index).strips;
        if (!std::ranges::all_of(strips, [](const QString& id) { return isBlankStrip(id); })) continue;
        for (const auto& id : strips) layout_.strips.remove(id);
        layout_.rows.removeAt(index);
    }
}

bool StripHostItem::moveToolbar(const QString& id, ToolbarArea area, int row, int index)
{
    endDrag(false);
    if (rowOf(id) < 0 || (id == tabStrip && area != tabsArea_)) return false;
    const int count = int(layout_.rows.size());
    const int target = ensureStripRow(layout_.rows, area, row);
    const int left = take(id);
    auto& strips = layout_.rows[target].strips;
    strips.insert(qBound(0, index, int(strips.size())), id);
    dropBareRows(left, count);
    commit();
    return true;
}

void StripHostItem::setToolbarsLocked(bool locked)
{
    endDrag(false);
    endPull(false);
    if (std::exchange(layout_.locked, locked) != locked) commit();
}

void StripHostItem::pull(const QString& id, double width)
{
    if (!pullOriginal_) pullOriginal_ = layout_;
    layout_.strips[id].width = std::max(leastStripWidth, qRound(width / uiPixelsF(1)));
    syncStrips();
    relayout(false);
}

void StripHostItem::endPull(bool keep)
{
    const auto original = std::exchange(pullOriginal_, std::nullopt);
    if (!original) return;
    if (!keep) {
        layout_ = *original;
        syncStrips();
        relayout(false);
        return;
    }
    commit();
}

void StripHostItem::lift(StripItem& strip, QPointF press, QPointF at)
{
    if (drag_) return;
    if (strip.kind() == StripItem::Title && carriesTabs && carriesTabs()) {
        if (const auto callback = carryRequested) callback(window()->mapToGlobal(press.toPoint()));
        return;
    }
    if (layout_.locked) { window()->startSystemMove(); return; }
    drag_ = Drag{strip.id_, layout_, mapFromScene(press) - strip.place().topLeft(), rowOf(strip.id_)};
    window()->installEventFilter(this);
    carry(at);
    syncStrips();
}

void StripHostItem::carry(QPointF at)
{
    if (!drag_) return;
    const auto& id = drag_->id;
    const auto point = mapFromScene(at);
    auto* strip = strips_.value(id);
    strip->heldAt_ = point - drag_->grip;
    emit strip->heldAtChanged();

    const auto before = layout_.rows;
    const auto within = std::ranges::find_if(shownRows_, [&](const auto& row) {
        const int slack = uiPixels(rowSlack);
        return point.y() >= row.area.top() - slack && point.y() <= row.area.bottom() + slack;
    });
    if (within != shownRows_.end()) {
        QString previous;
        for (const auto& other : layout_.rows.at(within->index).strips)
            if (other != id && isShown(other) && strips_.value(other)->place().center().x() < point.x()) previous = other;
        take(id);
        auto& strips = layout_.rows[within->index].strips;
        strips.insert(previous.isEmpty() ? 0 : strips.indexOf(previous) + 1, id);
    } else {
        const int reach = uiPixels(newRowReach);
        const bool top = point.y() < topInset_ + reach;
        if (!top && point.y() <= height() - bottomInset_ - reach) return;
        const auto area = top ? ToolbarArea::Top : ToolbarArea::Bottom;
        // Alone in its row it would only get the same again.
        const auto& own = layout_.rows.at(rowOf(id));
        if (own.area == area && std::ranges::none_of(own.strips, [&](const QString& other) {
                return other != id && !isBlankStrip(other) && isShown(other); })) return;
        take(id);
        layout_.rows.append({area, {id}});
    }
    if (layout_.rows != before) relayout(false);
}

void StripHostItem::endDrag(bool keep)
{
    if (!drag_) return;
    const auto drag = *std::exchange(drag_, std::nullopt);
    window()->removeEventFilter(this);
    if (!keep) {
        layout_ = drag.original;
        relayout(false);
        syncStrips();
        return;
    }
    // One that got a row of its own stays about where it was let go.
    const int at = rowOf(drag.id);
    if (const auto* strip = strips_.value(drag.id); at >= drag.original.rows.size() && strip->kind() != StripItem::Blank) {
        const double middle = (strip->heldAt_.x() + strip->place().width() / 2) / std::max(1.0, width());
        auto& strips = layout_.rows[at].strips;
        if (middle > 0.3) strips.prepend(newBlank());
        if (middle > 0.3 && middle < 0.7) strips.append(newBlank());
    }
    dropBareRows(drag.row, int(drag.original.rows.size()));
    commit();
}

bool StripHostItem::eventFilter(QObject* object, QEvent* event)
{
    // Window deactivation releases grabs as UngrabExclusive, so cancel first.
    if (event->type() == QEvent::WindowDeactivate) {
        endDrag(false);
        return false;
    }
    if (event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        event->accept();
        return true;
    }
    if (event->type() != QEvent::KeyPress || static_cast<QKeyEvent*>(event)->key() != Qt::Key_Escape)
        return QQuickItem::eventFilter(object, event);
    endDrag(false);
    return true;
}

void StripHostItem::run(const QString& strip, const QString& command, const QVariantMap& arguments)
{
    const QPointer<StripHostItem> self(this);
    const auto before = std::exchange(asking_, strip);
    if (const auto callback = triggered) callback(command, arguments);
    if (self) asking_ = before;
}

PanelOrigin StripHostItem::panelOrigin() const
{
    const auto capsule = [this](const QString& id) -> QQuickItem* {
        const auto* strip = strips_.value(id);
        return strip && strip->shown() ? strip->property("capsule").value<QQuickItem*>() : nullptr;
    };
    auto* button = capsule(asking_);
    if (!button) button = capsule(titleStrip);
    if (!button) button = capsule(menuId_);
    if (!button || !isVisible() || !window()->isVisible()) return {};
    PanelOrigin origin{button, uiPixelsF(20), uiPixelsF(20)};
    if (captionButtons_ && button->mapToItem(this, QPointF()).y() < captionButtons_->height()) {
        auto& side = captionButtons_->leading() ? origin.before : origin.after;
        side = std::max(side, captionButtons_->width() + uiPixels(stripGap));
    }
    return origin;
}

QRectF StripHostItem::commandAnchor() const
{
    if (!commandAnchor_.isEmpty()) return commandAnchor_;
    if (const auto* strip = strips_.value(asking_); strip && strip->shown()) {
        if (auto* capsule = strip->property("capsule").value<QQuickItem*>())
            return glass_ui::visibleItemRect(capsule);
        return glass_ui::visibleItemRect(strip);
    }
    return {};
}

std::pair<PopupMenu*, QVector<MenuItemDescription>> StripHostItem::prepareStripMenu(StripItem& strip)
{
    if (drag_) return {nullptr, {}};
    // The one that is still on its way back into the same glass ends there.
    if (popup_ && popupStrip_ == strip.id_) delete popup_;
    if (popup_) popup_->dismiss();
    auto* popup = new PopupMenu(this);
    popup_ = popup;
    popupStrip_ = strip.id_;
    const auto describe = [this, id = strip.id_] {
        auto items = describeToolbarMenu(*this, id, itemsOf(id), kindOf(id) == StripItem::Tools);
        if (id == statusStrip) items = statusItems() + items;
        if (isBlankStrip(id) && layout_.strips.value(id).width < 0 && windowItems) {
            if (const auto window = windowItems(); !window.isEmpty()) items += QVector{menuSeparator()} + window;
        }
        return items;
    };
    popup->setRefreshHandler(describe);
    connect(popup, &PopupMenu::triggered, this, [this, id = strip.id_, popup = QPointer<PopupMenu>(popup)](const MenuItemDescription& item) {
        const QScopedValueRollback anchorGuard(commandAnchor_, popup ? popup->lastActivatedRect() : QRectF());
        run(id, item.commandId, item.arguments);
    });
    connect(popup, &PopupMenu::closed, popup, &QObject::deleteLater);
    return {popup, describe()};
}

void StripHostItem::showMenu(StripItem& strip, QQuickItem* button, QQuickItem* face)
{
    auto [popup, items] = prepareStripMenu(strip);
    if (!popup) return;
    if (!popup->openFrom(button, face, items)) delete popup;
}

void StripHostItem::showContextMenu(StripItem& strip, QPointF globalPos, QRectF anchorRect, bool byKeyboard)
{
    auto [popup, items] = prepareStripMenu(strip);
    if (!popup) return;
    const bool opened = byKeyboard && !anchorRect.isEmpty()
        ? popup->open(&strip, anchorRect, items)
        : popup->open(&strip, globalPos, items);
    if (!opened) delete popup;
}

} // namespace window_system::quick
