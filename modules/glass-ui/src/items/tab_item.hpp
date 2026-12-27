// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QQuickItem>

namespace glass_ui {

class TabFlow;

// What a TabFlow makes for every tab, and for the head of every folder of
// tabs: it knows it by these properties, and tells it how it stands.
class TabItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    // Roles of the model. The pinned tabs come before the others in it, the
    // head of a folder before its tabs. No tab has the id 0.
    Q_PROPERTY(int tabId MEMBER tabId_ NOTIFY told REQUIRED FINAL)
    Q_PROPERTY(bool pinned MEMBER pinned_ NOTIFY told REQUIRED FINAL)
    Q_PROPERTY(int folder MEMBER folder_ NOTIFY told REQUIRED FINAL) // the id of the head, or 0
    Q_PROPERTY(bool head MEMBER head_ NOTIFY told REQUIRED FINAL)
    // Of a folder, or of a tab that has a color; transparent is none.
    Q_PROPERTY(QColor tint MEMBER tint_ NOTIFY told REQUIRED FINAL)
    // The width of a head in a line that scrolls, and of any tab where they
    // are snug.
    Q_PROPERTY(double ownWidth MEMBER ownWidth_ NOTIFY ownWidthChanged FINAL)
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
    // In a folder, where a drag may have taken it, and whether no other of
    // that follows in the line.
    Q_PROPERTY(bool inFolder READ inFolder NOTIFY changed FINAL)
    Q_PROPERTY(bool folderEnds READ folderEnds NOTIFY changed FINAL)
    Q_PROPERTY(bool folderBegins READ folderBegins NOTIFY changed FINAL)
    // The width when nothing moves any more. What is in the tab is laid out
    // for it, and only moves then.
    // Pressed together with others at the end of a line until only its ground
    // is left. The pointer does not reach it then.
    Q_PROPERTY(bool buried READ buried NOTIFY changed FINAL)
    Q_PROPERTY(double restWidth READ restWidth NOTIFY changed FINAL)
public:
    explicit TabItem(QQuickItem* parent = nullptr) : QQuickItem(parent) {}

    int tabId() const { return tabId_; }
    bool pinned() const { return pinned_; }
    int folder() const { return folder_; }
    bool head() const { return head_; }
    double ownWidth() const { return ownWidth_; }
    bool hovered() const { return hovered_; }
    bool current() const { return state_.current; }
    bool amongPinned() const { return state_.amongPinned; }
    bool compact() const { return state_.compact; }
    bool held() const { return state_.held; }
    bool leaving() const { return state_.leaving; }
    bool parted() const { return state_.parted; }
    bool inFolder() const { return state_.inFolder; }
    bool folderBegins() const { return state_.folderBegins; }
    bool folderEnds() const { return state_.folderEnds; }
    QColor tint() const { return tint_; }
    bool buried() const { return state_.buried; }
    double restWidth() const { return state_.restWidth; }

signals:
    void told();
    void ownWidthChanged();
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
        bool buried = false;
        bool inFolder = false;
        bool folderBegins = false;
        bool folderEnds = false;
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
    int folder_ = 0;
    bool head_ = false;
    QColor tint_;
    double ownWidth_ = 0;
    bool hovered_ = false;
    State state_;
};

} // namespace glass_ui
