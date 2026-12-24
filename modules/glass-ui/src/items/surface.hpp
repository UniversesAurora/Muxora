// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QObject>
#include <qqmlintegration.h>

namespace glass_ui {

// Marks an item as a surface of one color, for the lens of a control on it:
// `Surface.color: "white"`.
class Surface : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("")
    QML_ATTACHED(Surface)
    Q_PROPERTY(QColor color MEMBER color_ NOTIFY colorChanged FINAL)
public:
    using QObject::QObject;
    static Surface* qmlAttachedProperties(QObject* object) { return new Surface(object); }

    // The color of the nearest surface the item lies on, or `otherwise`.
    Q_INVOKABLE QColor under(const QColor& otherwise) const;

signals:
    void colorChanged();

private:
    QColor color_;
};

} // namespace glass_ui
