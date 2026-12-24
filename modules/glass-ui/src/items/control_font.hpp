// SPDX-License-Identifier: MIT
#pragma once

#include <QFont>
#include <QObject>
#include <algorithm>
#include <qqmlintegration.h>

namespace glass_ui {

// Qt.font() of QML keeps one family of a font and leaves the others out.
class ControlFont : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    Q_INVOKABLE static QFont sized(QFont font, qreal pixels)
    {
        font.setPixelSize(std::max(1, qRound(pixels)));
        return font;
    }
};

} // namespace glass_ui
