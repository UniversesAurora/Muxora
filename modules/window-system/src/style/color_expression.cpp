// SPDX-License-Identifier: MIT
#include "color_expression.hpp"

#include <QString>
#include <algorithm>
#include <cmath>
#include <vector>

namespace window_system {
namespace {

bool isAsciiLetter(QChar c) noexcept
{
    return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z');
}

bool isAsciiDigit(QChar c) noexcept
{
    return c >= u'0' && c <= u'9';
}

bool isIdSegmentChar(QChar c) noexcept
{
    return isAsciiLetter(c) || isAsciiDigit(c) || c == u'_' || c == u'-';
}

bool isTokenChar(QChar c) noexcept
{
    return isIdSegmentChar(c) || c == u'.';
}

int toByte(double channel) noexcept
{
    return int(std::lround(std::clamp(channel, 0.0, 1.0) * 255.0));
}

double srgbToLinear(double channel) noexcept
{
    return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
}

double linearToSrgb(double linear) noexcept
{
    return linear <= 0.0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
}

QColor withAlpha(const QColor& color, double factor) noexcept
{
    return QColor(color.red(), color.green(), color.blue(), toByte(color.alpha() / 255.0 * factor));
}

// In linear sRGB (IEC 61966-2-1), as light mixes. The ratio is the share of the first color.
QColor mixed(const QColor& first, const QColor& second, double ratio) noexcept
{
    const auto channel = [ratio](int a, int b) {
        return toByte(linearToSrgb(ratio * srgbToLinear(a / 255.0) + (1.0 - ratio) * srgbToLinear(b / 255.0)));
    };
    return QColor(channel(first.red(), second.red()), channel(first.green(), second.green()),
                  channel(first.blue(), second.blue()),
                  toByte((ratio * first.alpha() + (1.0 - ratio) * second.alpha()) / 255.0));
}

// Changes the lightness of HSL by a share of itself: l' = l + l * factor, as
// Color.lighten() and darken() of VS Code. With the same hue and saturation,
// each channel keeps its distance from the lightness in proportion to the
// chroma possible there, which is 1 - |2l - 1|.
QColor withLightness(const QColor& color, double factor) noexcept
{
    const double r = color.red() / 255.0, g = color.green() / 255.0, b = color.blue() / 255.0;
    const double l = (std::min({r, g, b}) + std::max({r, g, b})) / 2;
    const double next = std::clamp(l + l * factor, 0.0, 1.0);
    const double room = 1.0 - std::abs(2 * l - 1);
    const double scale = room > 0 ? (1.0 - std::abs(2 * next - 1)) / room : 0.0; // Black and white have no chroma.
    const auto channel = [&](double c) { return toByte(next + (c - l) * scale); };
    return QColor(channel(r), channel(g), channel(b), color.alpha());
}

} // namespace

bool isValidColorId(QStringView id) noexcept
{
    if (id.isEmpty() || id == u"none" || !isAsciiLetter(id[0]))
        return false;
    bool segmentEmpty = true;
    for (const QChar c : id) {
        if (c == u'.') {
            if (segmentEmpty) return false;
            segmentEmpty = true;
        } else if (isIdSegmentChar(c)) {
            segmentEmpty = false;
        } else {
            return false;
        }
    }
    return !segmentEmpty;
}

// QColor keeps 16 bits, of which saving as #rrggbbaa would lose half.
QColor toEightBitColor(const QColor& color) noexcept
{
    const QColor rgb = color.toRgb();
    return QColor(rgb.red(), rgb.green(), rgb.blue(), rgb.alpha());
}

struct ColorExpression::Node {
    enum class Kind { Literal, Reference, Transparent, Mix, Lighten, Darken };

    Kind kind = Kind::Literal;
    QColor literal;
    QString id;
    double factor = 0.0;
    std::vector<Node> children;

    [[nodiscard]] QColor evaluate(const Lookup& lookup) const
    {
        switch (kind) {
        case Kind::Literal: return literal;
        case Kind::Reference: return lookup(id);
        case Kind::Transparent: return withAlpha(children[0].evaluate(lookup), factor);
        case Kind::Mix: return mixed(children[0].evaluate(lookup), children[1].evaluate(lookup), factor);
        case Kind::Lighten: return withLightness(children[0].evaluate(lookup), factor);
        case Kind::Darken: return withLightness(children[0].evaluate(lookup), -factor);
        }
        Q_UNREACHABLE_RETURN({});
    }
};

class ColorExpressionParser {
public:
    using Node = ColorExpression::Node;
    using Kind = Node::Kind;

    explicit ColorExpressionParser(QStringView text) : text_(text) {}

    [[nodiscard]] std::optional<ColorExpression> parse()
    {
        Node root = parseValue(false);
        skipSpaces();
        if (failed_ || at_ != text_.size()) return std::nullopt;
        return ColorExpression(std::make_shared<const Node>(std::move(root)));
    }

private:
    Node fail()
    {
        failed_ = true;
        at_ = text_.size();
        return {};
    }

    void skipSpaces() noexcept
    {
        while (at_ < text_.size() && text_[at_].isSpace()) ++at_;
    }

    bool take(QChar expected) noexcept
    {
        skipSpaces();
        if (at_ >= text_.size() || text_[at_] != expected) return false;
        ++at_;
        return true;
    }

    QStringView readToken() noexcept
    {
        skipSpaces();
        const qsizetype start = at_;
        while (at_ < text_.size() && isTokenChar(text_[at_])) ++at_;
        return text_.sliced(start, at_ - start);
    }

    double parseFactor()
    {
        bool ok = false;
        const double value = readToken().toDouble(&ok);
        if (!ok || !(value >= 0.0 && value <= 1.0)) fail();
        return value;
    }

    Node parseHex()
    {
        ++at_; // '#'
        const QStringView digits = readToken();
        if (digits.size() != 6 && digits.size() != 8) return fail();
        // Qt has the alpha in front.
        const QColor color = QColor::fromString(u'#' + digits.sliced(6).toString() + digits.first(6));
        return color.isValid() ? Node{.kind = Kind::Literal, .literal = color} : fail();
    }

    Node parseUnary(Kind kind)
    {
        Node child = parseValue(true);
        if (!take(u',')) return fail();
        const double factor = parseFactor();
        if (failed_ || !take(u')')) return fail();
        Node node{.kind = kind, .factor = factor};
        node.children.push_back(std::move(child));
        return node;
    }

    Node parseValue(bool allowBareId)
    {
        skipSpaces();
        if (at_ >= text_.size()) return fail();
        if (text_[at_] == u'#') return parseHex();

        const QStringView word = readToken();
        if (word.isEmpty()) return fail();

        if (word == u"none") return Node{.kind = Kind::Literal, .literal = QColor(0, 0, 0, 0)};

        if (take(u'(')) {
            if (word == u"ref") {
                const QStringView id = readToken();
                if (!isValidColorId(id) || !take(u')')) return fail();
                return Node{.kind = Kind::Reference, .id = id.toString()};
            }
            if (word == u"transparent") return parseUnary(Kind::Transparent);
            if (word == u"lighten") return parseUnary(Kind::Lighten);
            if (word == u"darken") return parseUnary(Kind::Darken);
            if (word == u"mix") {
                Node first = parseValue(true);
                if (!take(u',')) return fail();
                Node second = parseValue(true);
                if (!take(u',')) return fail();
                const double ratio = parseFactor();
                if (failed_ || !take(u')')) return fail();
                Node node{.kind = Kind::Mix, .factor = ratio};
                node.children.push_back(std::move(first));
                node.children.push_back(std::move(second));
                return node;
            }
            return fail();
        }

        if (allowBareId && isValidColorId(word))
            return Node{.kind = Kind::Reference, .id = word.toString()};
        return fail();
    }

    QStringView text_;
    qsizetype at_ = 0;
    bool failed_ = false;
};

std::optional<ColorExpression> ColorExpression::parse(QStringView text)
{
    return ColorExpressionParser(text).parse();
}

QColor ColorExpression::evaluate(const Lookup& lookup) const
{
    return root_->evaluate(lookup);
}

} // namespace window_system
