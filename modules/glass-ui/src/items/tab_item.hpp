// SPDX-License-Identifier: MIT
#pragma once

#include <QQuickItem>

namespace glass_ui {

class TabFlow;

// What a TabFlow makes for every tab: it knows the tab by these properties,
// and tells it how it stands.
class TabItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    // Roles of the model. The pinned tabs come before the others in it.
    Q_PROPERTY(int tabId MEMBER tabId_ NOTIFY told REQUIRED FINAL)
    Q_PROPERTY(bool pinned MEMBER pinned_ NOTIFY told REQUIRED FINAL)
    // The pointer is over it.
    Q_PROPERTY(bool hovered MEMBER hovered_ NOTIFY told FINAL)

    Q_PROPERTY(bool current READ current NOTIFY changed FINAL)
    // Among the pinned ones, where a drag may have taken it.
    Q_PROPERTY(bool amongPinned READ amongPinned NOTIFY changed FINAL)
    Q_PROPERTY(bool compact READ compact NOTIFY changed FINAL)
    Q_PROPERTY(bool held READ held NOTIFY changed FINAL) // by the pointer
    Q_PROPERTY(bool leaving READ leaving NOTIFY changed FINAL)
    // Whether a line parts it from the tab before.
    Q_PROPERTY(bool parted READ parted NOTIFY changed FINAL)
    // The width when nothing moves any more. What is in the tab is laid out
    // for it, and only moves then.
    Q_PROPERTY(double restWidth READ restWidth NOTIFY changed FINAL)
public:
    explicit TabItem(QQuickItem* parent = nullptr) : QQuickItem(parent) {}

    int tabId() const { return tabId_; }
    bool pinned() const { return pinned_; }
    bool hovered() const { return hovered_; }
    bool current() const { return state_.current; }
    bool amongPinned() const { return state_.amongPinned; }
    bool compact() const { return state_.compact; }
    bool held() const { return state_.held; }
    bool leaving() const { return state_.leaving; }
    bool parted() const { return state_.parted; }
    double restWidth() const { return state_.restWidth; }

signals:
    void told();
    void changed();

private:
    friend TabFlow;
    struct State {
        bool current = false;
        bool amongPinned = false;
        bool compact = false;
        bool held = false;
        bool leaving = false;
        bool parted = false;
        double restWidth = 0;
        bool operator==(const State&) const = default;
    };
    void setState(const State& state)
    {
        if (state == state_)
            return;
        state_ = state;
        emit changed();
    }

    int tabId_ = -1;
    bool pinned_ = false;
    bool hovered_ = false;
    State state_;
};

} // namespace glass_ui
