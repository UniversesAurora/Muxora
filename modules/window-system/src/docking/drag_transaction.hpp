// SPDX-License-Identifier: MIT
#pragma once

#include <QJsonObject>

namespace window_system {

// The drag that holds the layout while it runs, whichever presentation
// carries it. A save during the drag gets the layout from before it, never
// the carried window; Escape and the drag commands reach it here; a change
// to the layout from outside ends it first and keeps the layout as it is.
class DragTransaction {
public:
    virtual ~DragTransaction() = default;
    [[nodiscard]] virtual bool isActive() const = 0;
    [[nodiscard]] virtual bool hasStableLayout() const = 0;
    [[nodiscard]] virtual QJsonObject stableLayout() const = 0;
    virtual void cancel() = 0;
    virtual void selectTarget() = 0;
    virtual void releaseForMutation() = 0;
};

} // namespace window_system
