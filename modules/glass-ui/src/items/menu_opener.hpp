// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QtQml/qqmlregistration.h>

namespace glass_ui {

// Opens a menu, also one that is still on its way out: Menu.open() of Qt does
// nothing then, unlike that of other popups.
class MenuOpener : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    Q_INVOKABLE static void open(QObject* menu);
};

} // namespace glass_ui
