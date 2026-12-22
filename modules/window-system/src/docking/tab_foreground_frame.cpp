// SPDX-License-Identifier: MIT
#include "tab_strip_controller.hpp"

namespace window_system {

void TabStripController::captureCarriedFolder(TabForegroundFrame& frame, QRect lifted)
{
    const auto& folder = folders_.at(draggedFolder_);
    const auto state = folderPaintState(draggedFolder_);
    const int pitch = metrics_.rowHeight + metrics_.rowGap;
    const QRect header = vertical() ? QRect(lifted.left(), lifted.top(), lifted.width(), metrics_.rowHeight)
        : QRect(lifted.left(), lifted.top(), folderHeaderExtent(folder), metrics_.rowHeight);
    frame.folder = TabStripFolderSample{header, state, folder.id};
    int x = header.right() + 1, y = header.top() + pitch;
    const int count = folder.collapsed ? 0 : folder.count;
    const auto& windowArea = environment_.windowArea;
    for (int index = folder.first; index < folder.first + count && index < tabs_.size(); ++index) {
        const QRect area = vertical() ? QRect(lifted.left() + metrics_.folderIndent, y, lifted.width() - metrics_.folderIndent, metrics_.rowHeight)
            : QRect(x, lifted.top(), tabExtent(index, false), metrics_.rowHeight);
        if (area.intersects(windowArea)) {
            auto label = plainLabel(index);
            label.state.selected = index == current_; label.state.groupFocused = true;
            label.state.elevationManaged = true;
            if (label.state.selected) label.surface = anchorGeometry(area, area.intersected(rect()), false, true);
            label.parts = labelGeometry(area, label.state.shape, labelParts(index, false), false, false, false);
            frame.carried.append({tabData(index).toUuid(), labelContent(index), std::move(label)});
        }
        x = area.right() + 1; y += pitch;
    }
    if (count && !vertical()) {
        const int line = placement_ == TabBarPlacement::Bottom ? lifted.top() : lifted.bottom() + 1 - metrics_.folderLine;
        const int start = folderChipRect(metrics_, header).left();
        frame.folderLine = TabStripFolderLine{QRect(start, line, lifted.right() + 1 - start, metrics_.folderLine), state.color};
    } else if (count) {
        const int x0 = lifted.left() + metrics_.folderIndent / 2 - metrics_.folderLine / 2;
        frame.folderLine = TabStripFolderLine{QRect(x0, header.bottom() + 1 + metrics_.rowGap,
            metrics_.folderLine, lifted.bottom() - header.bottom() - metrics_.rowGap), state.color};
    }
}

TabStripLabelSample TabStripController::captureLiftedLabel(QRect area) const
{
    auto label = plainLabel(dragged_);
    auto& state = label.state;
    state.lifted = true; state.selected = true; state.groupFocused = true;
    state.shadowOpacity = liftProgress();
    state.sticky = dropIndex_ >= 0 ? dropSticky_ : dragged_ < stickyCount_;
    if (vertical()) state.shape = state.sticky && compactStickyTiles() ? TabShape::Tile : TabShape::Row;
    state.iconOnly = state.shape == TabShape::Tile || (vertical() && iconsOnly() && columnReveal_ <= 0)
        || (!vertical() && state.sticky && appearance_.stickySizing == StickyTabSizing::Compact);
    state.actionShown = state.sticky && !state.iconOnly; state.actionReserved = true;
    state.actionIcon = labelStyle()->stickyIcon;
    state.elevationManaged = true;
    label.surface = anchorGeometry(area, area.intersected(rect()), state.shape == TabShape::Tile, true);
    label.bodyElevation = interpolateElevation(elevationProfile(ElevationLevel::BodyRest),
        elevationProfile(ElevationLevel::BodyRaised), surfaceFocus_);
    label.parts = labelGeometry(area, state.shape, labelParts(dragged_, state.sticky), state.iconOnly, state.actionShown, state.sticky);
    return {tabData(dragged_).toUuid(), labelContent(dragged_), std::move(label)};
}

std::shared_ptr<const TabForegroundFrame> TabStripController::captureForegroundFrame()
{
    std::shared_ptr<TabForegroundFrame> frame;
    for (auto& buffer : foregroundBuffers_) if (!buffer || buffer.use_count() == 1) {
        if (!buffer) buffer = std::make_shared<TabForegroundFrame>();
        frame = buffer; break;
    }
    if (!frame) frame = std::make_shared<TabForegroundFrame>();
    frame->style = labelStyle(); frame->font = font(); frame->direction = layoutDirection(); frame->vertical = vertical();
    frame->elevation = palette_.elevation;
    frame->elevation.focused = groupFocused_ && environment_.windowActive;
    frame->shadows.clear(); frame->incoming.reset(); frame->folder.reset(); frame->folderLine.reset();
    frame->carried.clear(); frame->settling.clear();
    const auto body = interpolateElevation(elevationProfile(ElevationLevel::BodyRest),
        elevationProfile(ElevationLevel::BodyRaised), surfaceFocus_);
    const auto anchors = surfaceAnchors();
    for (const auto& anchor : anchors) if (anchor.lifted || anchor.foreground)
        frame->shadows.append({anchor.geometry, anchor.foreground ? elevationProfile(ElevationLevel::Flat) : body,
            anchor.elevation, anchor.presence, !anchor.foreground});
    if (const auto incoming = incomingRect(); !incoming.isEmpty())
        frame->incoming = TabIncomingSample{incoming.topLeft(), incoming_.visual(), anchors.isEmpty() ? SurfaceGeometry{}
            : translatedSurfaceGeometry(anchors.first().geometry, -incoming.topLeft())};
    if (const auto lifted = liftedRect(); !lifted.isEmpty()) {
        if (draggedFolder_ >= 0) captureCarriedFolder(*frame, lifted);
        else frame->carried.append(captureLiftedLabel(lifted));
    }
    for (auto it = positions_.settling().cbegin(); it != positions_.settling().cend(); ++it)
        if (it.value() >= 0 && it.value() < count() && tabData(it.value()).toUuid() == it.key())
            if (auto label = labelSample(it.value(), animatedRect(it.value()), true))
                frame->settling.append(std::move(*label));
    return frame;
}

} // namespace window_system
