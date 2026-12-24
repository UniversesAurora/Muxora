// SPDX-License-Identifier: MIT
#include "surface.hpp"

#include <QQmlEngine>
#include <QQuickItem>

namespace glass_ui {

QColor Surface::under(const QColor& otherwise) const
{
    for (auto* item = qobject_cast<QQuickItem*>(parent()); item; item = item->parentItem()) {
        const auto* surface = qobject_cast<Surface*>(qmlAttachedPropertiesObject<Surface>(item, false));
        if (surface && surface->color_.isValid())
            return surface->color_;
    }
    return otherwise;
}

} // namespace glass_ui
