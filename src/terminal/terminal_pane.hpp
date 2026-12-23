#pragma once

#include "terminal/terminal_session.hpp"

#include <QQuickItem>
#include <QVariantMap>
#include <memory>

namespace terminal_view {
class TerminalView;
}

namespace muxora {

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

    // Returns false when nothing is selected.
    bool copy();
    void paste();
    // Sends text that paste() asked about.
    void pasteConfirmed(const QString& text);

signals:
    // The program ended as planned; the pane has no more use.
    void closeRequested();
    // The text would run commands by itself.
    void pasteNeedsConfirmation(const QString& text);
    // The user wants to open what the program wrote.
    void linkActivated(const QString& address);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

private:
    void showEnd(const TransportEnd& end);
    void showRetry(const TransportEnd& end, int attempt, int seconds);

    std::unique_ptr<TerminalSession> session_;
    terminal_view::TerminalView* view_ = nullptr;
    bool started_ = false;
};

} // namespace muxora
