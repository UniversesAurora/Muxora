#pragma once

#include "terminal/terminal_session.hpp"

#include <QPointer>
#include <QQuickItem>
#include <QVariantMap>
#include <memory>

namespace terminal_view {
class TerminalView;
}

namespace muxora {

struct TerminalBehavior {
    enum class Close { AfterSuccess, Always, Never };
    bool copyOnSelect = true;
    bool rightButtonPastes = true; // Otherwise it opens the menu of the pane.
    bool confirmMultilinePaste = true;
    Close closeOnExit = Close::AfterSuccess;
};

// A terminal as content of the workspace. It connects as soon as it knows its
// size, and again when the user presses Enter after the end.
class TerminalPane final : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QVariantMap windowSystemContextKeys READ contextKeys CONSTANT)

public:
    static constexpr double usualFontSize = 12; // In points, as Windows Terminal.

    explicit TerminalPane(std::unique_ptr<TerminalSession> session, QQuickItem* parent = nullptr);
    ~TerminalPane() override;

    [[nodiscard]] TerminalSession& session() const { return *session_; }
    [[nodiscard]] terminal_view::TerminalView& view() const { return *view_; }
    [[nodiscard]] QVariantMap contextKeys() const;
    void setBehavior(const TerminalBehavior& behavior) { behavior_ = behavior; }

    // Returns false when nothing is selected.
    bool copy();
    void paste();
    // Sends text that paste() asked about.
    void pasteConfirmed(const QString& text);

signals:
    // The program ended and the pane has no more use.
    void closeRequested();
    // The text would run commands by itself.
    // Others that get what is typed and pasted here too.
    void setCompanions(const QList<TerminalPane*>& panes);
    void pasteNeedsConfirmation(const QString& text);
    // The user wants to open what the program wrote.
    void linkActivated(const QString& address);

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    void showEnd(const TransportEnd& end);
    void showRetry(const TransportEnd& end, int attempt, int seconds);

    std::unique_ptr<TerminalSession> session_;
    terminal_view::TerminalView* view_ = nullptr;
    TerminalBehavior behavior_;
    bool started_ = false;
};

} // namespace muxora
    QList<QPointer<TerminalPane>> companions_;
    QList<QPointer<TerminalPane>> unconfirmed_; // Those to paste into after the question.
