// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QStringView>
#include <QVariant>
#include <functional>
#include <memory>
#include <variant>

namespace window_system {

struct WhenError {
    qsizetype offset = 0; // Where in the text the problem starts.
    QString message;
};

// A condition over context keys, in the syntax of VS Code's when clauses:
// key, !, &&, ||, parentheses, == != < <= > >=, =~ /regex/i, in and not in.
// It is parsed once and only looks values up; it never runs code.
class WhenExpression {
public:
    using Lookup = std::function<QVariant(const QString& key)>;

    [[nodiscard]] static std::variant<WhenExpression, WhenError> parse(QStringView text);
    [[nodiscard]] bool evaluate(const Lookup& lookup) const;
    // One spelling for conditions that differ only in spaces, quotes and
    // needless parentheses.
    [[nodiscard]] QString normalized() const;

private:
    struct Node;
    friend class WhenParser;
    explicit WhenExpression(std::shared_ptr<const Node> root) : root_(std::move(root)) {}
    std::shared_ptr<const Node> root_;
};

} // namespace window_system
