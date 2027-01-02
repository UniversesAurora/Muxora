#pragma once

#include "grid.hpp"

#include <terminal_core/terminal.hpp>

#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <functional>

namespace terminal_core::detail {

// Text without the blanks that fill the rest of a row. Lines that only wrapped
// at the edge come out whole.
[[nodiscard]] QString textOf(GhosttyTerminal terminal, const GhosttySelection& selection);
// The same as HTML. `style` is CSS for all of it.
[[nodiscard]] QString htmlOf(GhosttyTerminal terminal, const GhosttySelection& selection, const QString& style, bool boldIsBright,
                             const ShownColorsOf& shown);
// The same with the escape sequences that give it its looks.
[[nodiscard]] QByteArray styledTextOf(GhosttyTerminal terminal, const GhosttySelection& selection);

// Gives out lines of the normal screen as the program finishes them, which is
// when the cursor is below: until then it may still change them, as shells do
// while the user types. Each comes out once, also when the program goes back up
// to draw over it.
class LineReader {
public:
    // Starts with the line of the cursor.
    explicit LineReader(GhosttyTerminal terminal);

    // How much of the output to write before the next read(): up to where a line
    // ends or lines are erased, since what comes then may hide them.
    [[nodiscard]] qsizetype untilRead(QByteArrayView bytes);
    void read(const std::function<void(const QString&)>& finished);
    // Of the line that comes next, what is there so far.
    [[nodiscard]] QString unfinished() const;

private:
    [[nodiscard]] qint64 next() const;
    void setNext(qint64 row);
    [[nodiscard]] QString text(qint64 firstRow, qint64 lastRow) const;

    GhosttyTerminal terminal_;
    // The escape sequence that the output is in, as far as it matters here.
    enum class Sequence : quint8 { None, Escape, Control } sequence_ = Sequence::None;
    char parameter_ = 0; // Its last one.
    enum class Erased : quint8 { Nothing, Below, Screen, Everything } erased_ = Erased::Nothing;
    TrackedCell next_;
};

} // namespace terminal_core::detail
