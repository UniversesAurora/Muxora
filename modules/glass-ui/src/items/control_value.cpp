// SPDX-License-Identifier: MIT
#include "control_value.hpp"

namespace glass_ui {

void ControlValue::set(QObject* control, const QString& property, const QVariant& value)
{
    const bool known = control->setProperty(property.toUtf8().constData(), value);
    Q_ASSERT(known);
    Q_UNUSED(known);
}

} // namespace glass_ui
