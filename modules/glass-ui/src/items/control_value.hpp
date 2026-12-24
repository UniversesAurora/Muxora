// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

namespace glass_ui {

// Changes a property on behalf of the user. An assignment in QML would end the
// binding the program made for it, so the control would no longer follow.
class ControlValue : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    Q_INVOKABLE static void set(QObject* control, const QString& property, const QVariant& value);
};

} // namespace glass_ui
