// SPDX-License-Identifier: MIT
#include "caption_buttons.hpp"
#include "accessibility.hpp"
#include "button_item.hpp"
#include "qml_scene_component.hpp"
#include <window_system/ui_scale.hpp>

#include <QCoreApplication>

namespace window_system::quick {
namespace {

QString minimizeName() { return QCoreApplication::translate("WindowSystem", "Minimize"); }
QString closeName() { return QCoreApplication::translate("WindowSystem", "Close window"); }
QString maximizeName(bool expanded)
{
    return expanded ? QCoreApplication::translate("WindowSystem", "Restore") : QCoreApplication::translate("WindowSystem", "Maximize");
}

// As wide as those of Windows and as high as the title bar.
class WindowsButtons final : public CaptionButtons {
public:
    WindowsButtons(const Theme& theme, QQuickItem* parent)
        : CaptionButtons(parent), theme_(theme), minimize_(new ButtonItem(theme, this)), maximize_(new ButtonItem(theme, this)),
          close_(new ButtonItem(theme, this))
    {
        minimize_->setObjectName(QStringLiteral("minimize"));
        maximize_->setObjectName(QStringLiteral("maximize"));
        close_->setObjectName(QStringLiteral("close"));
        for (auto* button : {minimize_, maximize_, close_}) button->setShape(ButtonItem::Shape::Caption);
        minimize_->setToolTip(minimizeName());
        close_->setDestructive(true);
        close_->setToolTip(closeName());
        connect(minimize_, &ButtonItem::clicked, this, &CaptionButtons::minimizeRequested);
        connect(maximize_, &ButtonItem::clicked, this, &CaptionButtons::maximizeRequested);
        connect(close_, &ButtonItem::clicked, this, &CaptionButtons::closeRequested);
        setTheme(theme);
    }

    bool leading() const override { return false; }
    void setTheme(const Theme& theme) override
    {
        theme_ = theme;
        for (auto* button : {minimize_, maximize_, close_}) button->setTheme(theme);
        minimize_->setIcon(iconFor(QStringLiteral("minimize"), theme));
        close_->setIcon(iconFor(QStringLiteral("close"), theme));
        auto onDanger = theme;
        onDanger.text = onDanger.headerText = Qt::white;
        close_->setActiveIcon(iconFor(QStringLiteral("close"), onDanger));
        setExpanded(expanded_);
    }
    void setExpanded(bool expanded) override
    {
        expanded_ = expanded;
        maximize_->setIcon(iconFor(expanded ? QStringLiteral("restore") : QStringLiteral("maximize"), theme_));
        maximize_->setToolTip(maximizeName(expanded));
    }
    void setLineHeight(int height) override { setImplicitSize(3 * uiPixels(buttonWidth), height); }

    QQuickItem* maximizeButton() const override { return maximize_; }
    void hoverMaximize(bool hovered) override { maximize_->setHovered(hovered); }
    void holdMaximize(QPointF position) override { maximize_->setPressed(maximize_->contains(maximize_->mapFromScene(position))); }
    void releaseMaximize() override { maximize_->setPressed(false); }
    void clickMaximize() override { maximize_->click(); }

protected:
    void geometryChange(const QRectF& now, const QRectF& previous) override
    {
        CaptionButtons::geometryChange(now, previous);
        const int width = uiPixels(buttonWidth);
        int x = 0;
        for (auto* button : {minimize_, maximize_, close_}) {
            button->setPosition(QPointF(x, 0));
            button->setSize(QSizeF(width, height()));
            x += width;
        }
    }

private:
    static constexpr int buttonWidth = 42;
    Theme theme_;
    ButtonItem* minimize_;
    ButtonItem* maximize_;
    ButtonItem* close_;
    bool expanded_ = false;
};

// The red, yellow and green button of macOS, as far from the end of the title
// bar as from its upper edge.
class MacButtons final : public CaptionButtons {
public:
    explicit MacButtons(QQuickItem* parent)
        : CaptionButtons(parent), buttons_(createSceneItem(SceneComponent::WindowButtons, *this,
              {{"closeName", closeName()}, {"minimizeName", minimizeName()}, {"zoomName", maximizeName(false)}})),
          zoom_(buttons_->property("zoomButton").value<QQuickItem*>())
    {
        connect(buttons_, SIGNAL(minimizeRequested()), this, SIGNAL(minimizeRequested()));
        connect(buttons_, SIGNAL(zoomRequested()), this, SIGNAL(maximizeRequested()));
        connect(buttons_, SIGNAL(closeRequested()), this, SIGNAL(closeRequested()));
    }

    bool leading() const override { return true; }
    void setTheme(const Theme&) override {} // The same with every theme.
    void setExpanded(bool expanded) override
    {
        buttons_->setProperty("expanded", expanded);
        buttons_->setProperty("zoomName", maximizeName(expanded));
    }
    void setLineHeight(int height) override
    {
        buttons_->setProperty("unit", uiPixelsF(1));
        const qreal margin = (height - uiPixelsF(discSize)) / 2;
        setImplicitSize(buttons_->implicitWidth() + 2 * margin, height);
        buttons_->setPosition(QPointF(margin, (height - buttons_->implicitHeight()) / 2));
    }

    QQuickItem* maximizeButton() const override { return zoom_; }
    void hoverMaximize(bool hovered) override { zoom_->setProperty("hovered", hovered); }
    void holdMaximize(QPointF position) override
    {
        const auto local = zoom_->mapFromScene(position);
        QMetaObject::invokeMethod(zoom_, zoom_->property("held").toBool() ? "drag" : "press", Q_ARG(double, local.x()), Q_ARG(double, local.y()));
    }
    void releaseMaximize() override { QMetaObject::invokeMethod(zoom_, "cancel"); }
    void clickMaximize() override { QMetaObject::invokeMethod(zoom_, "clicked"); }

private:
    static constexpr int discSize = 14;
    QQuickItem* buttons_;
    QQuickItem* zoom_;
};

} // namespace

CaptionButtons::CaptionButtons(QQuickItem* parent) : QQuickItem(parent)
{
    setObjectName(QStringLiteral("CaptionControls"));
    attachAccessibility(this, QAccessible::ToolBar, QCoreApplication::translate("WindowSystem", "Window controls"));
}

CaptionButtons* CaptionButtons::create(WindowButtonStyle style, const Theme& theme, QQuickItem* parent)
{
    if (style == WindowButtonStyle::MacOS) return new MacButtons(parent);
    return new WindowsButtons(theme, parent);
}

} // namespace window_system::quick
