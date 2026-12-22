// SPDX-License-Identifier: MIT
#pragma once

#include <QJsonValue>
#include <QList>
#include <QString>
#include <optional>
#include <variant>

// JSON with // and /* */ comments and a comma allowed after the last item: the
// format of files that people write. Edits change the text only where the
// value is, so comments, order and layout stay.
namespace jsonc {

struct ParseResult {
    QJsonValue value; // Undefined when the text is not valid.
    // Where the text stops being valid, counted from 1.
    int errorLine = 0;
    int errorColumn = 0;

    [[nodiscard]] bool ok() const { return errorLine == 0; }
};
[[nodiscard]] ParseResult parse(QStringView text);

// Leads to a value through the names and indexes of what contains it.
using Path = QList<std::variant<QString, qsizetype>>;

// The new text; nothing when `text` is not valid or the path leads nowhere.

// Replaces the value, or adds it when the last step of the path is a new name.
[[nodiscard]] std::optional<QString> setValue(const QString& text, const Path& path, const QJsonValue& value);
[[nodiscard]] std::optional<QString> append(const QString& text, const Path& array, const QJsonValue& value);
[[nodiscard]] std::optional<QString> remove(const QString& text, const Path& path);

} // namespace jsonc
