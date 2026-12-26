// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QQuickItem>

namespace glass_ui {

// A rectangle with the corners of macOS, which bend gradually from the sides
// on. Those of Rectangle are quarters of a circle, with a visible kink where
// they meet the sides. The border lies inside, over the color.
class RoundRect : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(double radius READ radius WRITE setRadius NOTIFY radiusChanged FINAL)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged FINAL)
    // The color at the right side, if it changes on the way from the left.
    Q_PROPERTY(QColor farColor READ farColor WRITE setFarColor RESET resetFarColor NOTIFY farColorChanged FINAL)
    // The color is added to what is below, as light, instead of covering it.
    Q_PROPERTY(bool additive READ additive WRITE setAdditive NOTIFY additiveChanged FINAL)
    Q_PROPERTY(double borderWidth READ borderWidth WRITE setBorderWidth NOTIFY borderWidthChanged FINAL)
    Q_PROPERTY(QColor borderColor READ borderColor WRITE setBorderColor NOTIFY borderColorChanged FINAL)
public:
    explicit RoundRect(QQuickItem* parent = nullptr);

    double radius() const { return radius_; }
    void setRadius(double radius);
    QColor color() const { return color_; }
    void setColor(const QColor& color);
    QColor farColor() const { return farColor_; }
    void setFarColor(const QColor& color);
    void resetFarColor() { setFarColor({}); }
    bool additive() const { return additive_; }
    void setAdditive(bool additive);
    double borderWidth() const { return borderWidth_; }
    void setBorderWidth(double width);
    QColor borderColor() const { return borderColor_; }
    void setBorderColor(const QColor& color);

signals:
    void radiusChanged();
    void colorChanged();
    void farColorChanged();
    void additiveChanged();
    void borderWidthChanged();
    void borderColorChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData*) override;

private:
    double radius_ = 0;
    QColor color_ = Qt::white;
    QColor farColor_;
    bool additive_ = false;
    double borderWidth_ = 0;
    QColor borderColor_ = Qt::transparent;
};

} // namespace glass_ui
