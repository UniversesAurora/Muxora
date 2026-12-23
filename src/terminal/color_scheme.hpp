#pragma once

#include <terminal_core/terminal.hpp>

#include <QJsonValue>
#include <QList>
#include <QString>

namespace muxora {

// The colors of a terminal, written as Windows Terminal does:
// {"name": "...", "background": "#0c0c0c", "red": "#c50f1f", "brightRed": ...}.
// Collections of schemes are published in this form.
struct ColorScheme {
    QString name;
    terminal_core::Colors colors;
    terminal_core::Rgb selectionBackground = 0;
    terminal_core::Rgb selectionForeground = 0; // Zero keeps the text's own.

    [[nodiscard]] static const QList<ColorScheme>& builtIn();
    [[nodiscard]] static QList<ColorScheme> read(const QJsonValue& schemes);
    // What is wrong with them, for the user to read; empty for nothing.
    [[nodiscard]] static QString problem(const QJsonValue& schemes);
    // Later ones win. The first built-in one when none has the name.
    [[nodiscard]] static ColorScheme find(const QString& name, const QList<ColorScheme>& own);
};

// "#rrggbb", or one of the sixteen names in the scheme; zero for anything else.
[[nodiscard]] terminal_core::Rgb colorOf(const QString& text, const terminal_core::Colors& colors);

} // namespace muxora
