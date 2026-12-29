// SPDX-License-Identifier: MIT
#pragma once

#include "chrome/strip_layout.hpp"

#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace window_system::quick {

class StripHostItem;

// One of the capsules around the content of a window. StripView.qml shows it
// and tells here what room it needs; StripHostItem gives it its place.
class StripItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(Kind kind READ kind WRITE setKind NOTIFY kindChanged REQUIRED FINAL)
    Q_PROPERTY(QString stripId READ stripId NOTIFY stripIdChanged FINAL)
    // What it shows: a MainMenu, a ToolStripModel, an EdgeBarItem or a
    // StatusStripModel, or the item of the host.
    Q_PROPERTY(QObject* content READ content WRITE setContent NOTIFY contentChanged FINAL)
    Q_PROPERTY(QString text READ text NOTIFY textChanged FINAL)
    Q_PROPERTY(QColor ground READ ground NOTIFY groundChanged FINAL) // What it lies on.

    // Where it lies in the window once nothing moves any more.
    Q_PROPERTY(QRectF place READ place NOTIFY placeChanged FINAL)
    Q_PROPERTY(bool shown READ shown NOTIFY placeChanged FINAL)
    // It takes its place at once, as while the window gets another size.
    Q_PROPERTY(bool leaps READ leaps NOTIFY placeChanged FINAL)
    Q_PROPERTY(bool locked READ locked NOTIFY arrangingChanged FINAL)
    // It is dragged itself, and any of the strips is.
    Q_PROPERTY(bool held READ held NOTIFY arrangingChanged FINAL)
    Q_PROPERTY(bool arranging READ arranging NOTIFY arrangingChanged FINAL)
    // A blank that takes what is left of the row. The window is moved by it.
    Q_PROPERTY(bool filling READ filling NOTIFY arrangingChanged FINAL)
    Q_PROPERTY(QPointF heldAt READ heldAt NOTIFY heldAtChanged FINAL)

    // What it asks for; see StripSize. Its height is the implicit one.
    Q_PROPERTY(double least MEMBER least_ NOTIFY asked FINAL)
    Q_PROPERTY(double natural MEMBER natural_ NOTIFY asked FINAL)
    Q_PROPERTY(double most MEMBER most_ NOTIFY asked FINAL)
    Q_PROPERTY(Stretch stretch MEMBER stretch_ NOTIFY asked FINAL)
    Q_PROPERTY(QList<double> steps MEMBER steps_ NOTIFY asked FINAL)
    Q_PROPERTY(int keep MEMBER keep_ NOTIFY asked FINAL)
    // Of the strip for the tabs: what they lie in.
    Q_PROPERTY(QQuickItem* tabPlace MEMBER tabPlace_ NOTIFY contentChanged FINAL)
public:
    enum Kind { Blank, Menu, Title, Tabs, Tools, Panels, Status, Hosted };
    Q_ENUM(Kind)
    enum Stretch { StretchNone, StretchFirst, StretchAll };
    Q_ENUM(Stretch)

    explicit StripItem(QQuickItem* parent = nullptr) : QQuickItem(parent) {}

    Kind kind() const { return kind_; }
    void setKind(Kind kind);
    QString stripId() const { return id_; }
    QString text() const { return text_; }
    void setText(const QString& text);
    QObject* content() const { return content_; }
    void setContent(QObject* content);
    QColor ground() const { return ground_; }
    void setGround(const QColor& ground);
    QRectF place() const { return place_; }
    bool shown() const { return shown_; }
    bool leaps() const { return leaps_; }
    bool locked() const { return arranging_.locked; }
    bool held() const { return arranging_.held; }
    bool arranging() const { return arranging_.any; }
    bool filling() const { return arranging_.filling; }
    QPointF heldAt() const { return heldAt_; }
    QQuickItem* tabPlace() const { return tabPlace_; }
    [[nodiscard]] StripSize size() const;

    // Places in the scene, of the pointer; where the press was, for lift().
    Q_INVOKABLE void lift(QPointF press, QPointF at);
    Q_INVOKABLE void carry(QPointF at);
    Q_INVOKABLE void drop();
    Q_INVOKABLE void putBack();
    // One of its ends is pulled, and let go or canceled.
    Q_INVOKABLE void pull(double width);
    Q_INVOKABLE void letGo();
    Q_INVOKABLE void cancelPull();
    Q_INVOKABLE void resetWidth();
    // Out of `face`, which is on the glass `button`; without one beside it.
    Q_INVOKABLE void showMenu(QQuickItem* button, QQuickItem* face);
    // Normal context menu at pointer or visible keyboard anchor.
    Q_INVOKABLE void showContextMenu(QPointF globalPos, QRectF anchorRect, bool byKeyboard);
    Q_INVOKABLE void run(const QString& command);

protected:
    // What lies between the strips would take a press for its own.
    // The rest belongs to the ground under it. Which buttons it accepts does
    // not matter to Qt for an item with pointer handlers.
    void mousePressEvent(QMouseEvent* event) override { event->setAccepted(kind_ != Tabs && !arranging_.filling); }
    void mouseDoubleClickEvent(QMouseEvent* event) override { mousePressEvent(event); }

signals:
    void groundChanged();
    void kindChanged();
    void stripIdChanged();
    void contentChanged();
    void textChanged();
    void placeChanged();
    void arrangingChanged();
    void heldAtChanged();
    void asked();

private:
    friend class StripHostItem;
    void setPlace(QRectF place, bool leaps);
    void hidePlace();
    struct Arranging {
        bool locked = false, held = false, any = false, filling = false;
        bool operator==(const Arranging&) const = default;
    };
    void setArranging(const Arranging& arranging);

    StripHostItem* host_ = nullptr;
    Kind kind_ = Blank;
    QString id_, text_;
    QObject* content_ = nullptr;
    QRectF place_;
    QColor ground_;
    bool shown_ = false, leaps_ = true;
    Arranging arranging_;
    QPointF heldAt_;
    double least_ = 0, natural_ = 0, most_ = 0;
    Stretch stretch_ = StretchNone;
    QList<double> steps_;
    int keep_ = 0;
    QQuickItem* tabPlace_ = nullptr;
};

} // namespace window_system::quick
