// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <qqmlintegration.h>

namespace glass_ui {

// Whether the screen is on. While it is off Qt on Windows draws no frames by
// itself, as it waits for the screen before each, so what moves would stop
// halfway: a program that works meanwhile would find menus half open.
class DisplayState : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool on READ on NOTIFY changed)
public:
    explicit DisplayState(QObject* parent = nullptr);
    ~DisplayState() override;
    bool on() const { return on_; }

signals:
    void changed();

private:
    void set(bool on)
    {
        if (on == on_)
            return;
        on_ = on;
        emit changed();
    }

    bool on_ = true;
    void* notification_ = nullptr;
};

#ifndef Q_OS_WIN
inline DisplayState::DisplayState(QObject* parent)
    : QObject(parent)
{
}
inline DisplayState::~DisplayState() = default;
#endif

} // namespace glass_ui
