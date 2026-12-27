// SPDX-License-Identifier: MIT
#include "command_strip_host_item.hpp"
#include "caption_buttons.hpp"
#include "command_strip_item.hpp"
#include "path_item.hpp"
#include "picture_item.hpp"
#include "window_chrome_item.hpp"
#include "chrome/strip_layout.hpp"
#include <window_system/ui_scale.hpp>
#include <QScopedValueRollback>
#include <QSet>
#include <QVarLengthArray>
#include <QPainterPath>
#include <QQuickWindow>
#include <QCursor>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QtMath>
#include <algorithm>

namespace window_system::quick {

CommandStripHostItem::CommandStripHostItem(QQuickItem* parent)
    : WindowDragAreaItem(parent), bottom_(new WindowDragAreaItem(parent)), dropMarker_(new PathItem(this))
{
    dropMarker_->setZ(10);
    dropMarker_->setVisible(false);
    bottom_->setParent(this);
    setObjectName(QStringLiteral("CommandToolbars"));
    bottom_->setObjectName(QStringLiteral("BottomCommandToolbars"));
    auto* bottom = static_cast<WindowDragAreaItem*>(bottom_);
    bottom->maximizeRequested = [this] { if (const auto callback = maximizeRequested) callback(); };
    bottom->carriesTabs = [this] { return carriesTabs && carriesTabs(); };
    bottom->carryRequested = [this](QPoint point) { if (const auto callback = carryRequested) callback(point); };
    bottom->menuRequested = [this](QPoint point) { if (const auto callback = menuRequested) callback(point); };
}

CommandStripHostItem::~CommandStripHostItem()
{
    // A window can close in the middle of a drag; nothing is committed.
    drag_.reset();
    releasePreview();
    // The bottom view is visually a sibling, but belongs to this registry.
    delete bottom_;
}

void CommandStripHostItem::watchStrip(CommandStripItem* strip)
{
    strip->dragStarted = [this, strip](QPoint global, QPoint offset) { beginDrag(strip->property("stripId").toString(), global, offset); };
    connect(strip, &QQuickItem::implicitWidthChanged, this, &QQuickItem::polish);
    connect(strip, &QQuickItem::implicitHeightChanged, this, &QQuickItem::polish);
}

void CommandStripHostItem::setContent(QString id, QString title, QQuickItem* content, StripConstraints constraints,
                                      StripSizing sizing, std::function<QVector<MenuItemDescription>()> items, bool options)
{
    for (auto& existing : contents_) if (existing.item == content) {
        if (existing.id != id) {
            auto view = strips_.take(existing.id); strips_.insert(id, view); view->setProperty("stripId", id);
            titles_.remove(existing.id);
            existing.id = id;
        }
        titles_.insert(std::move(id), std::move(title));
        return;
    }
    titles_.insert(id, std::move(title));
    auto* strip = new CommandStripItem(this, options);
    strip->setProperty("stripId", id);
    strip->setContent(content, constraints);
    if (options) {
        strip->triggered = [this](const QString& command, const QVariantMap& arguments) {
            if (const auto callback = triggered) callback(command, arguments);
        };
        // The ID follows the window kind; the items are asked for when the
        // menu opens.
        strip->options = [this, view = QPointer<CommandStripItem>(strip)] {
            if (!view) return QVector<MenuItemDescription>{};
            const auto id = view->property("stripId").toString();
            const auto* found = this->content(id);
            return describeToolbarOptions(*this, id, found && found->items ? found->items() : QVector<MenuItemDescription>{});
        };
    }
    strips_.insert(id, strip); contents_.append({std::move(id), content, constraints, sizing, std::move(items), options});
    watchStrip(strip);
}

void CommandStripHostItem::sync(const QVector<CommandToolbarDescription>& descriptions, const QJsonObject& saved, const Theme& theme, bool hideOptionsWhenLocked)
{
    for (const auto& description : descriptions) titles_.insert(description.toolbar.id, description.toolbar.title);
    restoreLayout(descriptions, saved);
    syncViews(descriptions, theme, hideOptionsWhenLocked);
    relayout();
}

const CommandStripHostItem::Content* CommandStripHostItem::content(const QString& id) const
{
    for (const auto& content : contents_) if (content.id == id) return &content;
    return nullptr;
}

StripConstraints CommandStripHostItem::constraintsFor(const QString& id) const
{
    const auto* found = content(id);
    return found ? found->constraints : StripConstraints{};
}

void CommandStripHostItem::restoreLayout(const QVector<CommandToolbarDescription>& descriptions, const QJsonObject& saved)
{
    StripLayoutSnapshot defaults;
    QHash<QString, StripRestorePolicy> policies;
    if (!contents_.isEmpty()) {
        const int row = ensureStripRow(defaults.rows, defaults.areas, ToolbarArea::Top, 0);
        for (const auto& content : contents_) {
            defaults.rows[row].append(content.id);
            defaults.strips[content.id].elastic = content.sizing == StripSizing::Elastic;
            policies.insert(content.id, {content.options, content.constraints.elasticRequired});
        }
    }
    for (const auto& description : descriptions) {
        const auto& definition = description.toolbar;
        const int row = ensureStripRow(defaults.rows, defaults.areas, definition.area, definition.row);
        defaults.rows[row].append(definition.id);
        policies.insert(definition.id, {});
    }
    // A sync after this window's own edit, or one that changes nothing else,
    // keeps the layout as it is.
    if (saved == applied_ && defaults.rows == defaultRows_ && defaults.areas == defaultAreas_) return;
    finishDrag(false);
    applied_ = saved; defaultRows_ = defaults.rows; defaultAreas_ = defaults.areas;
    if (saved.isEmpty()) layout_ = defaults;
    else {
        // The layout file's validation rejects what decoding would.
        const auto restored = decodeStripLayout(saved, defaults.rows, defaults.areas, policies);
        Q_ASSERT(restored);
        layout_ = *restored;
    }
    normalizeLayout(defaults.strips);
    committed_ = currentLayout();
}

void CommandStripHostItem::normalizeLayout(const QHash<QString, StripLayoutPreferences>& defaults)
{
    for (const auto& row : layout_.rows) {
        QVarLengthArray<StripPolicyInput, 8> rowPolicies;
        for (const auto& id : row) {
            auto preference = layout_.strips.find(id);
            if (preference == layout_.strips.end()) preference = layout_.strips.insert(id, defaults.value(id));
            // A saved strip without sizing takes the registered one.
            else if (!preference->elastic) preference->elastic = defaults.value(id).elastic;
            // Content with items hides them one by one; the switch for the
            // whole content is only for content without items.
            if (const auto* found = content(id); found && found->items) preference->contentVisible = true;
            const auto constraints = constraintsFor(id);
            rowPolicies.append({preference->elastic.value_or(false), constraints.elasticAllowed, constraints.elasticRequired,
                preference->naturalWidthPriority, preference->width >= 0});
        }
        const std::span<const StripPolicyInput> inputs{rowPolicies.constData(), size_t(rowPolicies.size())};
        const int elastic = stripElasticOwner(inputs), priority = stripWidthPriorityOwner(inputs);
        for (int index = 0; index < row.size(); ++index) {
            const auto& id = row.at(index);
            auto& preference = layout_.strips[id];
            preference.elastic = index == elastic;
            preference.naturalWidthPriority = index == priority;
        }
    }
}

void CommandStripHostItem::syncViews(const QVector<CommandToolbarDescription>& descriptions, const Theme& theme, bool hideOptionsWhenLocked)
{
    dropMarker_->setFill(theme.accent);
    QSet<QString> live;
    for (const auto& content : contents_) {
        live.insert(content.id);
        auto* strip = strips_.value(content.id).data();
        const auto preferences = layout_.strips.value(content.id);
        strip->setLocked(layout_.locked);
        strip->syncContent(theme, preferences, layout_.locked && hideOptionsWhenLocked);
        strip->setVisible(preferences.visible);
    }
    for (const auto& description : descriptions) {
        const auto& id = description.toolbar.id;
        live.insert(id);
        auto& strip = strips_[id];
        if (!strip) {
            strip = new CommandStripItem(this);
            strip->setProperty("stripId", id);
            strip->triggered = [this](const QString& command, const QVariantMap& arguments) {
                if (const auto callback = triggered) callback(command, arguments);
            };
            strip->options = [this, id, view = QPointer<CommandStripItem>(strip)] {
                return view ? describeToolbarOptions(*this, id, view->buttons()) : QVector<MenuItemDescription>{};
            };
            watchStrip(strip);
        }
        const auto preferences = layout_.strips.value(id);
        strip->setLocked(layout_.locked);
        strip->sync(description.actions, theme, preferences, layout_.locked && hideOptionsWhenLocked);
        strip->setVisible(preferences.visible);
    }
    for (auto it = strips_.begin(); it != strips_.end();) {
        if (live.contains(it.key())) { ++it; continue; }
        delete it.value().data(); it = strips_.erase(it);
    }
}

QJsonObject CommandStripHostItem::currentLayout() const
{
    return mergeRenderedStripLayout(applied_, encodeStripLayout(layout_));
}

void CommandStripHostItem::commit()
{
    for (auto it = strips_.cbegin(); it != strips_.cend(); ++it) if (it.value()) {
        it.value()->setLocked(layout_.locked);
        it.value()->setVisible(layout_.strips.value(it.key()).visible);
    }
    relayout();
    auto after = currentLayout();
    if (after == committed_) return;
    const auto before = std::exchange(committed_, after);
    applied_ = after;
    if (const auto callback = committed) callback(before, after);
}

QStringList CommandStripHostItem::toolbarIds() const
{
    QStringList result;
    for (const auto& row : layout_.rows) result += row;
    return result;
}

int CommandStripHostItem::rowOf(const QString& id) const
{
    for (int row = 0; row < layout_.rows.size(); ++row) if (layout_.rows.at(row).contains(id)) return row;
    return -1;
}

std::optional<ToolbarState> CommandStripHostItem::toolbarState(const QString& id) const
{
    const int row = rowOf(id);
    if (row < 0) return {};
    ToolbarState result;
    result.area = layout_.areas.at(row);
    for (int previous = 0; previous < row; ++previous) result.row += layout_.areas.at(previous) == result.area ? 1 : 0;
    result.index = int(layout_.rows.at(row).indexOf(id));
    const auto preference = layout_.strips.value(id);
    result.width = preference.width;
    result.visible = preference.visible;
    result.elastic = preference.elastic.value_or(false);
    result.locked = layout_.locked;
    result.hiddenItems = preference.excluded;
    // Content without items hides as one item.
    if (!preference.contentVisible) result.hiddenItems.append(QStringLiteral("content"));
    return result;
}

QVector<QStringList> CommandStripHostItem::toolbarRows(ToolbarArea area) const
{
    QVector<QStringList> result;
    for (int row = 0; row < layout_.rows.size(); ++row) if (layout_.areas.at(row) == area) result.append(layout_.rows.at(row));
    return result;
}

QString CommandStripHostItem::requiredElasticInRow(int row, const QString& except) const
{
    for (const auto& id : layout_.rows.at(row)) if (id != except && constraintsFor(id).elasticRequired) return id;
    return {};
}

bool CommandStripHostItem::isToolbarSizingEditable(const QString& id) const
{
    const auto constraints = constraintsFor(id);
    const int row = rowOf(id);
    return row >= 0 && constraints.elasticAllowed && !constraints.elasticRequired && requiredElasticInRow(row, id).isEmpty();
}

void CommandStripHostItem::clearWidthPriority(int row)
{
    for (const auto& id : layout_.rows.at(row)) layout_.strips[id].naturalWidthPriority = false;
}

// One owner of a row's spare space, the preferred strip when the row's
// constraints allow it.
void CommandStripHostItem::normalizeElastic(int row, const QString& preferred)
{
    const auto& entries = layout_.rows.at(row);
    QVarLengthArray<StripPolicyInput, 8> policies;
    for (const auto& id : entries) {
        const auto constraints = constraintsFor(id);
        const auto& preference = layout_.strips[id];
        policies.append({preference.elastic.value_or(false), constraints.elasticAllowed, constraints.elasticRequired,
            preference.naturalWidthPriority, preference.width >= 0});
    }
    const int owner = stripElasticOwner({policies.constData(), size_t(policies.size())}, int(entries.indexOf(preferred)));
    for (int index = 0; index < entries.size(); ++index) layout_.strips[entries.at(index)].elastic = index == owner;
}

// The neighbour on the anchored side takes the vacated width, measured in
// the current scale and stored as an authored width.
void CommandStripHostItem::removeFromRows(const QString& id)
{
    for (auto& row : layout_.rows) {
        const int index = int(row.indexOf(id));
        if (index < 0) continue;
        QVarLengthArray<StripSlotInput, 8> slotInputs;
        for (const auto& entry : row) {
            const auto* strip = strips_.value(entry).data();
            const auto& preference = layout_.strips[entry];
            const int width = drag_ ? drag_->bounds.value(entry).width() : strip ? qRound(strip->width()) : 0;
            slotInputs.append({width, preference.visible, preference.elastic.value_or(false)});
        }
        if (const auto adjustment = stripVacancyAdjustment({slotInputs.constData(), size_t(slotInputs.size())}, index, uiPixels(stripSpacing))) {
            const auto& neighbour = row.at(adjustment->index);
            // Rounding to the stored length must not fall below what a saved
            // layout can restore.
            layout_.strips[neighbour].width = adjustment->requestedWidth < 0 ? -1
                : std::max(qRound(adjustment->requestedWidth / uiPixelsF(1)), minimumSavedWidth(neighbour));
        }
        row.removeAt(index);
    }
}

bool CommandStripHostItem::setToolbarVisible(const QString& id, bool visible)
{
    finishDrag(false);
    if (rowOf(id) < 0) return false;
    layout_.strips[id].visible = visible;
    commit();
    return true;
}

int CommandStripHostItem::minimumSavedWidth(const QString& id) const
{
    return (content(id) ? 0 : stripOptionsWidth) + (layout_.locked ? 0 : stripHandleWidth) + constraintsFor(id).minimumContentWidth;
}

bool CommandStripHostItem::setToolbarWidth(const QString& id, int width)
{
    finishDrag(false);
    const int row = rowOf(id);
    if (row < 0 || width < minimumSavedWidth(id)) return false;
    // Content that may not shrink keeps at least its natural width.
    if (const auto* strip = strips_.value(id).data(); strip && uiPixels(width) < strip->minimumWidth()) return false;
    clearWidthPriority(row);
    layout_.strips[id].width = width;
    commit();
    return true;
}

bool CommandStripHostItem::resetToolbarWidth(const QString& id)
{
    finishDrag(false);
    const int row = rowOf(id);
    if (row < 0) return false;
    auto& preference = layout_.strips[id];
    preference.width = -1;
    preference.naturalWidthPriority = false;
    // A strip reset to its natural width keeps it when the row is short.
    if (preference.visible && !preference.elastic.value_or(false)) {
        clearWidthPriority(row);
        layout_.strips[id].naturalWidthPriority = true;
    }
    commit();
    return true;
}

bool CommandStripHostItem::setToolbarElastic(const QString& id, bool elastic)
{
    finishDrag(false);
    const int row = rowOf(id);
    const auto constraints = constraintsFor(id);
    if (row < 0 || (!elastic && constraints.elasticRequired) || (elastic && !constraints.elasticAllowed)
        || (elastic && !requiredElasticInRow(row, id).isEmpty())) return false;
    clearWidthPriority(row);
    layout_.strips[id].elastic = elastic;
    if (elastic) normalizeElastic(row, id);
    commit();
    return true;
}

bool CommandStripHostItem::setToolbarItemVisible(const QString& id, const QString& item, bool visible)
{
    finishDrag(false);
    if (rowOf(id) < 0) return false;
    auto& preference = layout_.strips[id];
    const auto* found = content(id);
    if (found && !found->items) {
        if (item != QStringLiteral("content")) return false;
        preference.contentVisible = visible;
    } else {
        QStringList items;
        if (found) for (const auto& root : found->items()) items.append(root.id);
        else items = strips_.value(id)->itemIds();
        if (!items.contains(item)) return false;
        preference.excluded.removeAll(item);
        if (!visible) preference.excluded.append(item);
    }
    commit();
    return true;
}

bool CommandStripHostItem::moveToolbar(const QString& id, ToolbarArea area, int row, int index)
{
    finishDrag(false);
    if (rowOf(id) < 0) return false;
    const int existing = stripRowIndex({layout_.areas.constData(), size_t(layout_.areas.size())}, area, row);
    if (existing >= 0 && constraintsFor(id).elasticRequired && !requiredElasticInRow(existing, id).isEmpty()) return false;
    const int target = ensureStripRow(layout_.rows, layout_.areas, area, row);
    // An unchanged placement must not run the vacancy rule a second time.
    const int current = int(layout_.rows.at(target).indexOf(id));
    if (current >= 0 && current == qBound(0, index, int(layout_.rows.at(target).size()) - 1)) return true;
    for (int source = 0; source < layout_.rows.size(); ++source)
        if (source == target || layout_.rows.at(source).contains(id)) clearWidthPriority(source);
    removeFromRows(id);
    auto& entries = layout_.rows[target];
    entries.insert(qBound(0, index, int(entries.size())), id);
    normalizeElastic(target, layout_.strips.value(id).elastic.value_or(false) ? id : QString{});
    commit();
    return true;
}

void CommandStripHostItem::setToolbarsLocked(bool locked)
{
    finishDrag(false);
    if (layout_.locked == locked) return;
    layout_.locked = locked;
    commit();
}

int CommandStripHostItem::storedWidth(const QString& id, int pixels) const
{
    return std::max(qRound(pixels / uiPixelsF(1)), minimumSavedWidth(id));
}

QQuickItem* CommandStripHostItem::areaItem(ToolbarArea area) const
{
    return area == ToolbarArea::Top ? const_cast<CommandStripHostItem*>(this) : bottom_;
}

void CommandStripHostItem::beginDrag(const QString& id, QPoint global, QPoint offset)
{
    auto* strip = strips_.value(id).data();
    if (!strip || layout_.locked || drag_) return;
    Drag drag{id, layout_, {}, offset, -1};
    for (auto it = strips_.cbegin(); it != strips_.cend(); ++it) if (it.value())
        drag.bounds.insert(it.key(), QRect(qRound(it.value()->x()), qRound(it.value()->y()), qRound(it.value()->width()), qRound(it.value()->height())));
    drag_ = std::move(drag);
    grabMouse();
    forceActiveFocus(Qt::MouseFocusReason);
    setCursor(QCursor(Qt::SizeAllCursor));
    // The preview: a picture of the strip under the pointer.
    if (auto* scene = window() ? window()->contentItem() : nullptr) {
        dragPreview_ = new PictureItem(scene);
        dragPreview_->setZ(1000);
    }
    updateDrag(global);
}

// The row under the pointer, as its area and its index in that area; below
// the top rows or above the bottom rows, a new row.
std::optional<std::pair<ToolbarArea, int>> CommandStripHostItem::dragTarget(QPoint global) const
{
    constexpr qreal reach = 12;
    for (const auto area : {ToolbarArea::Top, ToolbarArea::Bottom}) {
        const auto* host = areaItem(area);
        if (!host->isVisible()) continue;
        const auto position = host->mapFromGlobal(QPointF(global));
        if (position.x() < -reach || position.x() > host->width() + reach) continue;
        int local = 0, lastOccupied = -1;
        for (int row = 0; row < layout_.rows.size(); ++row) {
            if (layout_.areas.at(row) != area) continue;
            const auto& entries = layout_.rows.at(row);
            if (std::any_of(entries.cbegin(), entries.cend(), [this](const QString& id) {
                    return id != drag_->id && layout_.strips.value(id).visible; })) lastOccupied = local;
            if (row < rowRects_.size() && !rowRects_.at(row).isEmpty()
                && rowRects_.at(row).adjusted(-reach, 0, reach, 0).contains(position)) return std::pair{area, local};
            ++local;
        }
        const int band = uiPixels(compactRowHeight);
        // Without a row at the top, its first one is that of the caption buttons.
        const bool besideButtons = area == ToolbarArea::Top && captionRow() < 0;
        const QRectF newRow = besideButtons ? QRectF(0, 0, host->width(), host->height())
            : QRectF(0, area == ToolbarArea::Top ? host->height() : -band, host->width(), band);
        if (newRow.adjusted(-reach, 0, reach, 0).contains(position)) return std::pair{area, lastOccupied + 1};
    }
    return std::nullopt;
}

void CommandStripHostItem::updateDrag(QPoint global)
{
    if (!drag_) return;
    drag_->last = global;
    const auto target = dragTarget(global);
    // Each position starts again from the layout before the drag.
    layout_ = drag_->original;
    drag_->dropRow = -1;
    if (target) {
        const int row = ensureStripRow(layout_.rows, layout_.areas, target->first, target->second);
        for (int affected = 0; affected < layout_.rows.size(); ++affected)
            if (affected == row || (affected < drag_->original.rows.size() && drag_->original.rows.at(affected).contains(drag_->id)))
                clearWidthPriority(affected);
        const auto position = areaItem(target->first)->mapFromGlobal(QPointF(global)).toPoint();
        const bool originalRow = row < drag_->original.areas.size() && drag_->original.areas.at(row) == target->first;
        if (!originalRow || !resizeDragBoundary(row, position.x() - drag_->offset.x())) insertDraggedStrip(row, position);
        if (layout_.rows.at(row).contains(drag_->id)) drag_->dropRow = row;
    } else removeFromRows(drag_->id);
    syncDragViews();
    relayout();
    auto* strip = strips_.value(drag_->id).data();
    if (dragPreview_ && strip) {
        // A new size, as at a boundary, takes a new picture.
        if (dragPreview_->size() != strip->size()) {
            dragPreview_->setSize(strip->size());
            takePicture(*strip, strip->size().toSize(), dragPreview_,
                [preview = dragPreview_.data()](QImage picture) { preview->setPicture(std::move(picture)); });
        }
        dragPreview_->setPosition(dragPreview_->parentItem()->mapFromGlobal(QPointF(global - drag_->offset)));
    }
    if (drag_->dropRow < 0 || drag_->dropRow >= rowRects_.size() || rowRects_.at(drag_->dropRow).isEmpty() || !strip) {
        dropMarker_->setVisible(false);
        return;
    }
    auto* host = areaItem(layout_.areas.at(drag_->dropRow));
    const auto bounds = rowRects_.at(drag_->dropRow);
    QPainterPath marker;
    marker.addRect(QRectF(qBound(0.0, strip->x(), std::max(0.0, host->width() - 2)), bounds.y(), uiPixelsF(2), bounds.height()));
    dropMarker_->setParentItem(host);
    dropMarker_->setPath(marker);
    dropMarker_->setVisible(true);
}

// Dragging a handle moves the boundary at the strip's left edge. The strip on the row's anchored side of that boundary changes
// width; the strips on the free side keep theirs and move, and the elastic
// strip absorbs the difference. Left of the elastic strip that is the
// previous strip; right of it, the dragged strip itself.
bool CommandStripHostItem::resizeDragBoundary(int row, int requestedLeft)
{
    const auto& original = drag_->original.rows.at(row);
    const int originalIndex = int(original.indexOf(drag_->id));
    if (originalIndex < 0) return false;
    const auto visible = [this](const QString& id) { return drag_->original.strips.value(id).visible; };
    const auto elastic = [this](const QString& id) { return drag_->original.strips.value(id).elastic.value_or(false); };
    const auto minimum = [this](const QString& id) { return strips_.value(id) ? strips_.value(id)->minimumWidth() : 0; };
    QString previous, next;
    bool elasticBefore = false;
    for (int before = 0; before < originalIndex; ++before) if (visible(original.at(before))) {
        previous = original.at(before);
        elasticBefore |= elastic(previous);
    }
    for (int after = originalIndex + 1; after < original.size(); ++after)
        if (visible(original.at(after))) { next = original.at(after); break; }
    const bool rightOfElastic = elasticBefore && !elastic(drag_->id);
    const auto resized = rightOfElastic ? drag_->id : previous;
    const auto previousBounds = drag_->bounds.value(previous);
    if (previous.isEmpty() || elastic(resized)
        || requestedLeft < previousBounds.left() + minimum(previous) / 2
        || (!next.isEmpty() && requestedLeft >= drag_->bounds.value(next).left() + minimum(next) / 2)) return false;
    if (rightOfElastic) {
        const auto own = drag_->bounds.value(drag_->id);
        const int left = std::min(requestedLeft, own.right() - minimum(drag_->id) + 1);
        layout_.strips[drag_->id].width = storedWidth(drag_->id, own.right() - left + 1);
        return true;
    }
    const int spacing = uiPixels(stripSpacing);
    int left = std::max(requestedLeft, previousBounds.left() + minimum(previous) + spacing);
    int trailing = minimum(drag_->id);
    for (int after = originalIndex + 1; after < original.size(); ++after)
        if (visible(original.at(after))) trailing += minimum(original.at(after)) + spacing;
    left = std::min(left, stripRoom(row).second - trailing);
    layout_.strips[previous].width = storedWidth(previous, std::max(minimum(previous), left - previousBounds.left() - spacing));
    return true;
}

// At a new insertion point the handle becomes the boundary with the left
// neighbour, resized as above: left of the elastic strip the neighbour
// reaches the pointer; right of it the inserted strip spans from the
// pointer to its right neighbour.
void CommandStripHostItem::insertDraggedStrip(int row, QPoint position)
{
    if (constraintsFor(drag_->id).elasticRequired && !requiredElasticInRow(row, drag_->id).isEmpty()) return;
    removeFromRows(drag_->id);
    syncDragViews();
    relayout();
    auto& entries = layout_.rows[row];
    const auto visible = [this](const QString& id) { return layout_.strips.value(id).visible; };
    int index = 0;
    for (int item = 0; item < entries.size(); ++item) {
        const auto* strip = strips_.value(entries.at(item)).data();
        if (!strip || !visible(entries.at(item))) continue;
        if (position.x() < strip->x() + strip->minimumWidth() / 2.0) break;
        index = item + 1;
        if (position.x() < strip->x() + strip->width()) break;
    }
    const int handle = position.x() - drag_->offset.x();
    const int spacing = uiPixels(stripSpacing);
    const bool draggedElastic = layout_.strips.value(drag_->id).elastic.value_or(false);
    bool rightOfElastic = false;
    for (int before = 0; before < index; ++before)
        rightOfElastic |= visible(entries.at(before)) && layout_.strips.value(entries.at(before)).elastic.value_or(false);
    if (rightOfElastic && !draggedElastic) {
        int boundary = stripRoom(row).second;
        for (int after = index; after < entries.size(); ++after)
            if (const auto* strip = strips_.value(entries.at(after)).data(); strip && visible(entries.at(after))) {
                boundary = qRound(strip->x()) - spacing;
                break;
            }
        const auto* dragged = strips_.value(drag_->id).data();
        layout_.strips[drag_->id].width = storedWidth(drag_->id, std::max(dragged->minimumWidth(), boundary - handle));
    } else {
        for (int previous = index - 1; previous >= 0; --previous) {
            const auto& id = entries.at(previous);
            const auto* strip = strips_.value(id).data();
            if (!strip || !visible(id)) continue;
            if (!layout_.strips.value(id).elastic.value_or(false))
                layout_.strips[id].width = storedWidth(id, std::max(strip->minimumWidth(), handle - qRound(strip->x()) - spacing));
            break;
        }
    }
    entries.insert(index, drag_->id);
    normalizeElastic(row, draggedElastic ? drag_->id : QString{});
}

// Strips show their row's current preferences while a drag reshapes them.
// The dragged strip keeps the pointer grab, so outside every row it only
// turns transparent; the preview still shows it under the pointer.
void CommandStripHostItem::syncDragViews()
{
    for (auto it = strips_.cbegin(); it != strips_.cend(); ++it) if (auto* strip = it.value().data()) {
        const bool placed = rowOf(it.key()) >= 0;
        if (drag_ && it.key() == drag_->id) strip->setOpacity(placed ? 1 : 0);
        else strip->setVisible(layout_.strips.value(it.key()).visible && placed);
    }
}

void CommandStripHostItem::releasePreview() { delete dragPreview_.data(); }

void CommandStripHostItem::finishDrag(bool keep)
{
    if (!drag_) return;
    if (!keep) layout_ = drag_->original;
    if (auto* strip = strips_.value(drag_->id).data()) strip->setOpacity(1);
    drag_.reset();
    releasePreview();
    unsetCursor();
    if (window() && window()->mouseGrabberItem() == this) ungrabMouse();
    dropMarker_->setVisible(false);
    dropMarker_->setParentItem(this);
    commit();
}

void CommandStripHostItem::mouseMoveEvent(QMouseEvent* event)
{
    if (!drag_) return WindowDragAreaItem::mouseMoveEvent(event);
    event->accept();
    updateDrag(event->globalPosition().toPoint());
}

void CommandStripHostItem::mouseReleaseEvent(QMouseEvent* event)
{
    if (!drag_) return WindowDragAreaItem::mouseReleaseEvent(event);
    event->accept();
    // Removing an emptied source row can move the rows under a still
    // pointer, so a release keeps the last preview; a drop outside
    // every row cancels.
    const auto global = event->globalPosition().toPoint();
    if (global != drag_->last) updateDrag(global);
    if (drag_) finishDrag(drag_->dropRow >= 0);
}

void CommandStripHostItem::mouseUngrabEvent() { finishDrag(false); }

void CommandStripHostItem::keyPressEvent(QKeyEvent* event)
{
    if (!drag_ || event->key() != Qt::Key_Escape) return WindowDragAreaItem::keyPressEvent(event);
    event->accept();
    finishDrag(false);
}

bool CommandStripHostItem::event(QEvent* event)
{
    // No toolbar menu in the middle of a drag.
    if (drag_ && event->type() == QEvent::ContextMenu) { event->accept(); return true; }
    return WindowDragAreaItem::event(event);
}

void CommandStripHostItem::geometryChange(const QRectF& now, const QRectF& previous)
{
    QQuickItem::geometryChange(now, previous);
    if (now.size() != previous.size()) relayout();
}

void CommandStripHostItem::setLineHeight(const QString& id, int height)
{
    if (auto* strip = strips_.value(id).data()) strip->setOverflowing(true);
    if (std::exchange(lineHeights_[id], height) != height) polish();
}

void CommandStripHostItem::relayout()
{
    if (arranging_) return;
    const QScopedValueRollback guard(arranging_, true);
    QVarLengthArray<StripAreaRowInput, 8> inputs;
    QVarLengthArray<int, 8> lines;
    minimumWidth_ = 0;
    const int buttonRow = captionButtons_ ? captionRow() : -1;
    for (int row = 0; row < layout_.rows.size(); ++row) {
        int height = 0, line = 0, count = 0, minimum = 0;
        for (const auto& id : layout_.rows.at(row)) {
            const auto preference = layout_.strips.value(id);
            if (!preference.visible) continue;
            const auto* strip = strips_.value(id).data();
            const int wanted = qCeil(strip->implicitHeight());
            height = std::max(height, wanted); ++count;
            line = std::max(line, std::min(wanted, lineHeights_.value(id, wanted)));
            minimum += strip->minimumWidth();
        }
        minimum += std::max(0, count - 1) * uiPixels(stripSpacing);
        if (row == buttonRow) {
            line = std::max(line, WindowChromeItem::rowHeight());
            height = std::max(height, line);
            captionButtons_->setLineHeight(line);
            minimum += qCeil(captionButtons_->implicitWidth()) + uiPixels(stripSpacing);
        }
        minimumWidth_ = std::max(minimumWidth_, minimum);
        inputs.append({layout_.areas.at(row), height, count > 0});
        lines.append(line);
    }
    if (captionButtons_ && buttonRow < 0) {
        lines.append(WindowChromeItem::rowHeight());
        inputs.append({ToolbarArea::Top, lines.last(), true});
        captionButtons_->setLineHeight(lines.last());
        minimumWidth_ = std::max(minimumWidth_, qCeil(captionButtons_->implicitWidth()));
    }
    auto areas = layoutStripAreas({inputs.constData(), size_t(inputs.size())});
    rowRects_ = QVector<QRectF>(layout_.rows.size());
    setImplicitHeight(areas.heights[0]);
    bottom_->setImplicitHeight(areas.heights[1]);
    bottom_->setSize({width(), qreal(areas.heights[1])});
    for (int row = 0; row < layout_.rows.size(); ++row) {
        if (!inputs.at(row).occupied) continue;
        auto* parent = layout_.areas.at(row) == ToolbarArea::Top ? this : bottom_;
        const int height = inputs.at(row).height, y = areas.takeRow(layout_.areas.at(row), height);
        rowRects_[row] = QRectF(0, y, width(), height);
        QStringList visible;
        QVarLengthArray<StripWidthInput, 8> widths;
        for (const auto& id : layout_.rows.at(row)) {
            const auto preference = layout_.strips.value(id);
            if (!preference.visible) continue;
            const auto* strip = strips_.value(id).data();
            visible.append(id);
            widths.append({strip->minimumWidth(), preference.width < 0 ? qCeil(strip->implicitWidth()) : uiPixels(preference.width),
                preference.elastic.value_or(false), preference.naturalWidthPriority});
        }
        const auto room = stripRoom(row);
        const auto bounds = layoutStripRow({widths.constData(), size_t(widths.size())}, room.second - room.first, 0, uiPixels(stripSpacing));
        for (int index = 0; index < visible.size(); ++index) {
            auto* strip = strips_.value(visible.at(index)).data();
            strip->setParentItem(parent);
            strip->setPosition({qreal(room.first + bounds.positions.at(index)), qreal(y)});
            strip->setSize({qreal(bounds.widths.at(index)), qreal(lineHeights_.contains(visible.at(index)) ? height : lines.at(row))});
        }
    }
    if (!captionButtons_) return;
    captionButtons_->setSize({qreal(qCeil(captionButtons_->implicitWidth())), captionButtons_->implicitHeight()});
    captionButtons_->setPosition({captionButtons_->leading() ? 0 : width() - captionButtons_->width(), 0});
}

void CommandStripHostItem::setCaptionButtons(CaptionButtons* buttons)
{
    delete captionButtons_;
    captionButtons_ = buttons;
    relayout();
}

int CommandStripHostItem::captionRow() const
{
    for (int row = 0; row < layout_.rows.size(); ++row)
        if (layout_.areas.at(row) == ToolbarArea::Top
            && std::ranges::any_of(layout_.rows.at(row), [this](const QString& id) { return layout_.strips.value(id).visible; })) return row;
    return -1;
}

std::pair<int, int> CommandStripHostItem::stripRoom(int row) const
{
    const int end = qRound(width());
    if (!captionButtons_ || row != captionRow()) return {0, end};
    const int taken = qCeil(captionButtons_->implicitWidth()) + uiPixels(stripSpacing);
    return captionButtons_->leading() ? std::pair{taken, end} : std::pair{0, end - taken};
}

} // namespace window_system::quick
