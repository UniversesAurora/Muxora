// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <memory>

namespace glass_ui {

// Scrolls as a wheel turns, the same way wherever something scrolls: every turn
// adds to where it ends, and it goes there frame by frame. What has a ScrollBar
// of this module in a Flickable has it already.
class WheelMotion final : public QObject {
    Q_OBJECT
public:
    explicit WheelMotion(QObject* parent = nullptr);
    ~WheelMotion() override;

    bool running() const;
    void setStill(bool still); // It jumps then instead of moving.
    // From where the view is now, never out of the range, and with a grid to a
    // multiple of it. False if it cannot go further that way.
    bool turn(double distance, double from, double least, double most, double grid = 0);
    void stop();

signals:
    void moved(double to);

private:
    struct Private;
    std::unique_ptr<Private> d_;
};

} // namespace glass_ui
