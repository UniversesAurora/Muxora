// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QStringView>
#include <functional>
#include <memory>
#include <optional>

namespace window_system {

[[nodiscard]] bool isValidColorId(QStringView id) noexcept;
[[nodiscard]] QColor toEightBitColor(const QColor& color) noexcept;

// One of ColorDefaults.
class ColorExpression {
public:
    using Lookup = std::function<QColor(QStringView id)>;

    [[nodiscard]] static std::optional<ColorExpression> parse(QStringView text);
    [[nodiscard]] QColor evaluate(const Lookup& lookup) const;

private:
    struct Node;
    friend class ColorExpressionParser;
    explicit ColorExpression(std::shared_ptr<const Node> root) : root_(std::move(root)) {}
    std::shared_ptr<const Node> root_;
};

} // namespace window_system
