// SPDX-License-Identifier: MIT
#pragma once

#include <window_system/theme.hpp>

#include <QIcon>
#include <QQuickItem>

namespace window_system::quick {

class PathItem;
class TabIconItem;
class TextItem;

// A compact tool button:
// transparent at rest; hover fill with an accent border on hover; the
// selection fill with an accent border while pressed or checked. A caption
// button is flat, as the window's minimize, maximize and close buttons.
class ButtonItem final : public QQuickItem {
    Q_OBJECT
public:
    enum class Shape { Tool, Caption };

    explicit ButtonItem(const Theme& theme, QQuickItem* parent = nullptr);
    void setTheme(const Theme& theme);
    void setShape(Shape shape);
    void setIcon(const QIcon& icon);
    void setIconExtent(int extent);
    // Shown instead while hovered or pressed, for a fill that needs it.
    void setActiveIcon(const QIcon& icon);
    // A caption button that closes: hover and press use the danger fill.
    void setDestructive(bool destructive);
    void setText(const QString& text, const QFont& font);
    void setCheckable(bool checkable);
    void setChecked(bool checked);
    [[nodiscard]] bool isChecked() const { return checked_; }
    [[nodiscard]] bool hovered() const { return hovered_; }
    [[nodiscard]] const QString& toolTip() const { return toolTip_; }
    void setToolTip(QString tip);
    // Native caption input: the frame reports hover, press and activation
    // for caption buttons, whose pixels Windows hit-tests as non-client.
    void setHovered(bool hovered);
    void setPressed(bool pressed);
    void click() { emit clicked(); }
    Q_INVOKABLE void accessiblePressAction();

signals:
    void clicked();
    void hoveredChanged(bool hovered);

protected:
    void geometryChange(const QRectF& now, const QRectF& previous) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;

private:
    void activate();
    void updateAccessibleName();
    void refresh();

    Theme theme_;
    Shape shape_ = Shape::Tool;
    PathItem* fill_;
    PathItem* border_;
    TabIconItem* icon_;
    TextItem* text_;
    QIcon iconSource_;
    QIcon activeIcon_;
    QString label_;
    QFont font_;
    QString toolTip_;
    bool checkable_ = false;
    bool checked_ = false;
    bool hovered_ = false;
    bool pressed_ = false;
    bool destructive_ = false;
    int iconExtent_ = 14;
    bool keyboardPressed_ = false;
    QObject* accessibility_;
};

} // namespace window_system::quick
