// SPDX-License-Identifier: MIT
#pragma once

#include "commands/menu_description.hpp"

#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QShortcut;

namespace window_system::quick {

class PopupMenu;

// The menu of a window: which titles it has, which of them is open, and what
// the keys do with it. StripMenu.qml shows the titles, or, where there is no
// room for them, one button for all.
class MainMenu final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by the window")
    // Maps with an id, a title, and whether it is enabled.
    Q_PROPERTY(QVariantList titles READ titles NOTIFY titlesChanged FINAL)
    Q_PROPERTY(bool folded READ folded WRITE setFolded NOTIFY foldedChanged FINAL)
    // The title whose menu is open, and the one that the keys are on; -1 for none.
    Q_PROPERTY(int opened READ opened NOTIFY stateChanged FINAL)
    Q_PROPERTY(int selected READ selected NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool mnemonicsShown READ mnemonicsShown NOTIFY mnemonicsShownChanged FINAL)
public:
    MainMenu(QQuickWindow& window, std::function<QVector<MenuItemDescription>()> describe);
    ~MainMenu() override;

    void setItems(const QVector<MenuItemDescription>& items);
    [[nodiscard]] const QVector<MenuItemDescription>& items() const { return items_; }
    void setExcluded(const QStringList& excluded);
    // What shows it, which has the keyboard while they are on a title.
    void setView(QQuickItem* view) { view_ = view; }

    QVariantList titles() const { return titles_; }
    bool folded() const { return folded_; }
    void setFolded(bool folded);
    int opened() const { return opened_; }
    int selected() const { return selected_; }
    bool mnemonicsShown() const { return mnemonicsShown_; }
    [[nodiscard]] bool isOpen() const;
    [[nodiscard]] bool hasFocusTarget() const { return hasActiveFocus_ || hasTargetFocus_ || selected_ >= 0; }
    [[nodiscard]] QQuickItem* focusTarget() const;
    void dismiss();
    // Where a secondary choice menu should anchor while a main-menu command runs.
    [[nodiscard]] QRectF commandAnchor() const { return commandAnchor_; }

    // The menu of a title, or of all of them with -1; see PopupMenu::openFrom().
    // Where that is open already, it closes.
    Q_INVOKABLE void open(int title, QQuickItem* button, QQuickItem* face);

    // Whether the window need not look at the event any more.
    bool handleWindowEvent(QEvent* event);
    // The titles may have changed.
    void requestRefresh();
    void requestCatalogRefresh();

signals:
    void titlesChanged();
    void foldedChanged();
    void stateChanged();
    void mnemonicsShownChanged();
    // The view is to call open() for it.
    void wanted(int title);
    // See PopupMenu.
    void pointed(QPointF scene);
    void triggered(window_system::MenuItemDescription item);

protected:
    // While Alt may still turn out to be pressed for the menu.
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void refresh();
    void sync();
    [[nodiscard]] QVector<MenuItemDescription> itemsFor(const QString& root) const;
    void want(int title);
    [[nodiscard]] int next(int from, bool forward) const;
    void select(int title);
    void leaveKeyboard();
    bool navigate(int key);
    void cancelAlt();
    void setAltHeld(bool held);
    void updateMnemonics();

    QQuickWindow& window_;
    std::function<QVector<MenuItemDescription>()> describe_;
    QVector<MenuItemDescription> items_, shown_;
    QStringList excluded_;
    QVariantList titles_;
    QList<QShortcut*> shortcuts_;
    QPointer<QQuickItem> view_, previousFocus_, targetFocus_, activeFocus_;
    QPointer<PopupMenu> popup_;
    QPointer<QQuickItem> popupButton_;
    QRectF commandAnchor_;
    int opened_ = -1, selected_ = -1;
    bool folded_ = false, refreshQueued_ = false;
    bool hasTargetFocus_ = false, hasActiveFocus_ = false;
    bool altHeld_ = false, altCandidate_ = false;
    // A menu opened with the keys underlines access keys until it closes.
    bool byKeyboard_ = false;
    bool mnemonicsShown_;
};

} // namespace window_system::quick
