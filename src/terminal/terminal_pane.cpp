#include "terminal_pane.hpp"

#include <terminal_view/terminal_view.hpp>

#include <QClipboard>
#include <QCoreApplication>
#include <QFont>
#include <QGuiApplication>
#include <QKeyEvent>
#include <utility>

namespace muxora {

using terminal_core::PasteResult;
using terminal_core::Size;
using terminal_core::Terminal;
using terminal_view::TerminalView;

namespace {

constexpr qreal padding = 8;

} // namespace

TerminalPane::TerminalPane(std::unique_ptr<TerminalSession> session, QQuickItem* parent)
    : QQuickItem(parent)
    , session_(std::move(session))
{
    setFlag(ItemIsFocusScope); // Before it has children.
    view_ = new TerminalView(this);
    view_->setFocus(true);
    view_->setPadding(padding);
    QFont font;
    font.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    font.setStyleHint(QFont::Monospace);
    font.setPointSizeF(usualFontSize);
    view_->setFont(font);
    view_->installEventFilter(this);
    view_->setTerminal(session_->terminal());
    connect(view_, &TerminalView::gridSizeChanged, this, [this](const Size& size) { session_->resize(size); });
    // As PuTTY does: selecting copies, and the right button pastes.
    connect(view_, &TerminalView::selected, this, &TerminalPane::copy);
    connect(view_, &TerminalView::clicked, this, [this](Qt::MouseButton button) {
        if (button != Qt::LeftButton)
            paste();
    });
    connect(view_, &TerminalView::linkActivated, this, &TerminalPane::linkActivated);
    connect(session_.get(), &TerminalSession::ended, this, &TerminalPane::showEnd);
    connect(session_.get(), &TerminalSession::retryScheduled, this, &TerminalPane::showRetry);
    // Only while the user works with it: no program in the background gets to
    // replace what was copied elsewhere.
    connect(session_.get(), &TerminalSession::clipboardRequested, this, [this](const QString& text) {
        if (view_->hasActiveFocus())
            QGuiApplication::clipboard()->setText(text);
    });
}

TerminalPane::~TerminalPane()
{
    // It uses the terminal, which calls the session, until its very end.
    delete view_;
}

QVariantMap TerminalPane::contextKeys() const
{
    return {{QStringLiteral("contentCapturesKeys"), true}, {QStringLiteral("terminalFocus"), true}};
}

bool TerminalPane::copy()
{
    const QString text = session_->terminal()->access([](Terminal& terminal) { return terminal.selectedText(); });
    if (text.isEmpty())
        return false;
    QGuiApplication::clipboard()->setText(text);
    return true;
}

void TerminalPane::paste()
{
    const QString text = QGuiApplication::clipboard()->text();
    if (text.isEmpty() || !session_->running())
        return;
    const PasteResult result = session_->terminal()->access([&](Terminal& terminal) {
        terminal.scrollToBottom();
        return terminal.paste(text);
    });
    session_->terminal()->notifyChanged();
    if (result == PasteResult::NeedsConfirmation)
        emit pasteNeedsConfirmation(text);
}

void TerminalPane::pasteConfirmed(const QString& text)
{
    session_->terminal()->access([&](Terminal& terminal) { return terminal.paste(text, true); });
}

bool TerminalPane::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == view_ && started_ && event->type() == QEvent::KeyPress) {
        const auto* pressed = static_cast<QKeyEvent*>(event);
        const int key = pressed->key();
        if (session_->retrying() && key == Qt::Key_C && pressed->modifiers() == Qt::ControlModifier) {
            session_->giveUp();
            return true;
        }
        if (!session_->running() && (key == Qt::Key_Return || key == Qt::Key_Enter)) {
            session_->start(view_->gridSize());
            return true;
        }
    }
    return QQuickItem::eventFilter(watched, event);
}

void TerminalPane::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    view_->setSize(newGeometry.size());
    if (!started_ && !newGeometry.isEmpty()) {
        started_ = true;
        session_->start(view_->gridSize());
    }
}

void TerminalPane::showEnd(const TransportEnd& end)
{
    if (end.error.isEmpty() && end.exitCode == 0) {
        emit closeRequested();
        return;
    }
    const QString what = end.error.isEmpty()
        ? QCoreApplication::translate("Muxora", "The program ended with code %1.").arg(end.exitCode.value_or(0))
        : end.error.trimmed();
    const QString next = QCoreApplication::translate("Muxora", "Press Enter to open it again.");
    session_->terminal()->write(plainOutput(QStringLiteral("\n%1\n%2\n").arg(what, next)));
}

void TerminalPane::showRetry(const TransportEnd& end, int attempt, int seconds)
{
    const QString next = QCoreApplication::translate("Muxora", "Connecting again in %1 s. Enter: now, Ctrl+C: stop.").arg(seconds);
    // Two lines, in place of those of the last time: why, and what next.
    session_->terminal()->write((attempt == 1 ? "\r\n" : "\x1b[A") + statusLine(end.error.trimmed()) + "\r\n" + statusLine(next));
}

} // namespace muxora
