// SPDX-License-Identifier: MIT
#pragma once

#include "tab_label_presentation.hpp"
#include <QHash>
#include <QUuid>
#include <memory>

namespace window_system {

struct TabRetiredLabel {
    TabLabelPresentation label;
    qreal visibility = 1;
};

struct TabLabelVisual {
    QRect global;
    TabShape shape;
    bool sticky;
    bool selected;
    bool iconOnly;
    TabParts parts;
    std::shared_ptr<const TabRetiredLabel> retired;
    bool singleTileRow = false;
    std::optional<QRect> collapse;
};
using TabVisualState = QHash<QUuid, TabLabelVisual>;

struct TabDepartureSample {
    QUuid id;
    TabLabelPresentation label;
};

// Global transition records are sampled into the receiving plane's coordinates.
// Neither records nor samples retain a source control or its text cache.
void sampleTabDepartures(const TabVisualState& labels, QPoint globalOrigin, qreal visibility,
                        QVector<TabDepartureSample>& samples);

} // namespace window_system
