// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtQml/qqmlregistration.h>

namespace glass_ui {

// Helpers for animated popups: reopening during exit, finishing exit when the
// animation actually settles, pass-through hit masking, single-owner button
// hiding, and validated focus restoration.
class MenuOpener : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    Q_INVOKABLE static void open(QObject* menu);
    Q_INVOKABLE static void finishExit(QObject* popup);
    Q_INVOKABLE static void setPopupPassThrough(QObject* popup, bool passThrough);
    Q_INVOKABLE static QObject* emptyMask();
    Q_INVOKABLE static void claimButton(QQuickItem* button, QObject* owner, bool hide);
    Q_INVOKABLE static bool restoreFocus(QQuickItem* previous, QQuickWindow* window, QQuickItem* scope, int reason = Qt::PopupFocusReason);
};

} // namespace glass_ui
