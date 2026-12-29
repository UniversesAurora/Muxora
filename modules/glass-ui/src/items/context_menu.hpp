// SPDX-License-Identifier: MIT
#pragma once

#include <glass_ui/context_menu.hpp>

#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <qqmlintegration.h>

namespace glass_ui {

// Shared entry point for context menus across controls. Uses Qt Quick's native
// item context-menu hook (reading globalPos, which QQuickTextInput/TextEdit
// preserve even when rewriting pos to the caret) plus a single per-window
// filter for keyboard events on scrolled/clipped items.
class ContextMenu : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("")
    QML_ATTACHED(ContextMenu)
    Q_PROPERTY(QObject* menu READ menu WRITE setMenu NOTIFY menuChanged FINAL)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged FINAL)
    Q_PROPERTY(QQuickItem* keyboardAnchor READ keyboardAnchor WRITE setKeyboardAnchor NOTIFY keyboardAnchorChanged FINAL)
public:
    explicit ContextMenu(QObject* parent = nullptr);
    ~ContextMenu() override;

    static ContextMenu* qmlAttachedProperties(QObject* object);

    QObject* menu() const { return menu_; }
    void setMenu(QObject* menu);
    bool enabled() const { return enabled_; }
    void setEnabled(bool enabled);
    QQuickItem* keyboardAnchor() const { return keyboardAnchor_; }
    void setKeyboardAnchor(QQuickItem* anchor);

    Q_INVOKABLE void open(QObject* menu, QQuickItem* anchor, QPointF globalPos, QRectF anchorRect, bool byKeyboard) const;
    Q_INVOKABLE void openAtItem(QObject* menu, QQuickItem* item) const;
    Q_INVOKABLE QRectF itemRect(QQuickItem* item) const;
    Q_INVOKABLE void placeInWindow(QObject* menu) const;

signals:
    void menuChanged();
    void enabledChanged();
    void keyboardAnchorChanged();
    void requested(QPointF globalPos, QRectF anchorRect, bool byKeyboard);

protected:
    bool event(QEvent* event) override;
    void connectNotify(const QMetaMethod& signal) override;
    void disconnectNotify(const QMetaMethod& signal) override;

private:
    void updateAttachment();

    QPointer<QQuickItem> target_;
    QPointer<QObject> menu_;
    QPointer<QQuickItem> keyboardAnchor_;
    bool enabled_ = true;
    bool attached_ = false;
};

} // namespace glass_ui
