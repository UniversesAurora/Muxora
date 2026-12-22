// SPDX-License-Identifier: MIT
#include "when_expression.hpp"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace window_system {
namespace {
constexpr int maximumLength = 1024;
constexpr int maximumDepth = 32;
constexpr int maximumNodes = 256;
constexpr int maximumPattern = 256;

bool isNumber(const QVariant& value)
{
    switch (value.metaType().id()) {
    case QMetaType::Int: case QMetaType::UInt: case QMetaType::LongLong: case QMetaType::ULongLong:
    case QMetaType::Double: case QMetaType::Float: return true;
    default: return false;
    }
}

std::optional<double> numberOf(const QVariant& value)
{
    if (!isNumber(value) && value.metaType().id() != QMetaType::QString) return {};
    bool ok = false;
    const double number = value.toDouble(&ok);
    return ok ? std::optional(number) : std::nullopt;
}

bool truthy(const QVariant& value)
{
    if (!value.isValid()) return false;
    if (value.metaType().id() == QMetaType::Bool) return value.toBool();
    if (isNumber(value)) return value.toDouble() != 0;
    if (value.metaType().id() == QMetaType::QStringList) return !value.toStringList().isEmpty();
    return !value.toString().isEmpty();
}

bool equal(const QVariant& value, const QVariant& literal)
{
    if (literal.metaType().id() == QMetaType::Bool) return truthy(value) == literal.toBool();
    if (literal.metaType().id() == QMetaType::Double) return numberOf(value) == literal.toDouble();
    return value.isValid() && value.toString() == literal.toString();
}

QString translated(const char* text) { return QCoreApplication::translate("WindowSystem", text); }
} // namespace

struct WhenExpression::Node {
    enum class Kind { Or, And, Not, Key, Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual, Matches, In, NotIn };
    Kind kind = Kind::Key;
    std::vector<Node> children;
    QString key;
    QVariant value; // A bool, a double or a string; for In and NotIn the other key.
    QRegularExpression pattern;

    [[nodiscard]] bool evaluate(const Lookup& lookup) const
    {
        const auto holds = [&](const Node& child) { return child.evaluate(lookup); };
        const auto compares = [&](auto&& comparison) {
            const auto number = numberOf(lookup(key));
            return number && comparison(*number, value.toDouble());
        };
        switch (kind) {
        case Kind::Or: return std::any_of(children.cbegin(), children.cend(), holds);
        case Kind::And: return std::all_of(children.cbegin(), children.cend(), holds);
        case Kind::Not: return !holds(children.front());
        case Kind::Key: return truthy(lookup(key));
        case Kind::Equal: return equal(lookup(key), value);
        case Kind::NotEqual: return !equal(lookup(key), value);
        case Kind::Less: return compares(std::less());
        case Kind::LessEqual: return compares(std::less_equal());
        case Kind::Greater: return compares(std::greater());
        case Kind::GreaterEqual: return compares(std::greater_equal());
        case Kind::Matches: return pattern.match(lookup(key).toString()).hasMatch();
        case Kind::In: case Kind::NotIn: {
            const auto item = lookup(key).toString();
            const auto whole = lookup(value.toString());
            const bool found = whole.metaType().id() == QMetaType::QStringList ? whole.toStringList().contains(item)
                : !item.isEmpty() && whole.toString().contains(item);
            return found == (kind == Kind::In);
        }
        }
        return false;
    }

    [[nodiscard]] QString text() const
    {
        const auto joined = [this](const char* separator) {
            QStringList parts;
            for (const auto& child : children)
                parts.append(child.kind == Kind::Or && kind == Kind::And ? u'(' + child.text() + u')' : child.text());
            return parts.join(QLatin1String(separator));
        };
        const auto compared = [this](const char* operation) {
            const auto literal = value.metaType().id() == QMetaType::QString ? u'\'' + value.toString() + u'\''
                : value.metaType().id() == QMetaType::Bool ? value.toString() : QString::number(value.toDouble(), 'g', 15);
            return key + QLatin1Char(' ') + QLatin1String(operation) + QLatin1Char(' ') + literal;
        };
        switch (kind) {
        case Kind::Or: return joined(" || ");
        case Kind::And: return joined(" && ");
        case Kind::Not:
            return children.front().kind == Kind::Key || children.front().kind == Kind::Not
                ? u'!' + children.front().text() : u"!(" + children.front().text() + u')';
        case Kind::Key: return key;
        case Kind::Equal: return compared("==");
        case Kind::NotEqual: return compared("!=");
        case Kind::Less: return compared("<");
        case Kind::LessEqual: return compared("<=");
        case Kind::Greater: return compared(">");
        case Kind::GreaterEqual: return compared(">=");
        case Kind::Matches:
            return key + u" =~ /" + value.toString() + u'/'
                + (pattern.patternOptions() & QRegularExpression::CaseInsensitiveOption ? u"i" : u"");
        case Kind::In: return key + u" in " + value.toString();
        case Kind::NotIn: return key + u" not in " + value.toString();
        }
        return {};
    }
};

class WhenParser {
public:
    using Node = WhenExpression::Node;
    using Kind = Node::Kind;

    explicit WhenParser(QStringView text) : text_(text) {}

    std::variant<WhenExpression, WhenError> parse()
    {
        if (text_.size() > maximumLength) return WhenError{maximumLength, translated(QT_TRANSLATE_NOOP("WindowSystem", "The condition is too long."))};
        auto root = expression(0);
        skipSpaces();
        if (!error_ && at_ < text_.size()) fail(QT_TRANSLATE_NOOP("WindowSystem", "Expected && or ||."));
        if (error_) return *error_;
        return WhenExpression(std::make_shared<const Node>(std::move(root)));
    }

private:
    // Keeps the first problem; parsing then runs out without reading on.
    Node fail(const char* message, qsizetype offset = -1) { return failText(translated(message), offset); }
    Node failText(QString message, qsizetype offset = -1)
    {
        if (!error_) error_ = WhenError{offset < 0 ? at_ : offset, std::move(message)};
        at_ = text_.size();
        return {};
    }
    void skipSpaces() { while (at_ < text_.size() && text_[at_].isSpace()) ++at_; }
    bool take(QStringView token)
    {
        skipSpaces();
        if (!text_.sliced(at_).startsWith(token)) return false;
        at_ += token.size();
        return true;
    }
    static bool isLetter(QChar c) { return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z'); }
    static bool isKeyPart(QChar c) { return isLetter(c) || (c >= u'0' && c <= u'9') || c == u'_' || c == u'.'; }
    static bool isBare(QChar c) { return !c.isSpace() && !QStringView(u"()!&|=<>'~").contains(c); }
    // A word is not a prefix: "in" does not begin "index".
    bool takeWord(QStringView word)
    {
        const auto start = at_;
        if (take(word) && (at_ == text_.size() || !isKeyPart(text_[at_]))) return true;
        at_ = start;
        return false;
    }
    QString key()
    {
        skipSpaces();
        if (at_ == text_.size() || !isLetter(text_[at_])) return {};
        const auto start = at_;
        while (at_ < text_.size() && isKeyPart(text_[at_])) ++at_;
        return text_.sliced(start, at_ - start).toString();
    }

    Node chain(Kind kind, QStringView operation, int depth, Node (WhenParser::*part)(int))
    {
        auto first = (this->*part)(depth);
        if (!take(operation)) return first;
        Node result{kind};
        const auto append = [&](Node node) {
            // (a || b) || c is a || b || c.
            if (node.kind == kind) std::move(node.children.begin(), node.children.end(), std::back_inserter(result.children));
            else result.children.push_back(std::move(node));
        };
        append(std::move(first));
        do append((this->*part)(depth)); while (take(operation));
        return result;
    }
    Node expression(int depth) { return chain(Kind::Or, u"||", depth, &WhenParser::conjunction); }
    Node conjunction(int depth) { return chain(Kind::And, u"&&", depth, &WhenParser::unary); }
    Node unary(int depth)
    {
        if (depth >= maximumDepth) return fail(QT_TRANSLATE_NOOP("WindowSystem", "The condition is nested too deeply."));
        if (++nodes_ > maximumNodes) return fail(QT_TRANSLATE_NOOP("WindowSystem", "The condition has too many parts."));
        skipSpaces();
        if (take(u"!")) {
            Node result{Kind::Not};
            result.children.push_back(unary(depth + 1));
            return result;
        }
        if (take(u"(")) {
            auto inner = expression(depth + 1);
            if (!take(u")")) return fail(QT_TRANSLATE_NOOP("WindowSystem", "Expected a closing parenthesis."));
            return inner;
        }
        return comparison();
    }
    Node comparison()
    {
        Node result;
        result.key = key();
        if (result.key.isEmpty()) return fail(QT_TRANSLATE_NOOP("WindowSystem", "Expected a context key."));
        if (take(u"=~")) return matches(std::move(result));
        if (takeWord(u"in")) return contained(std::move(result), Kind::In);
        skipSpaces();
        if (const auto start = at_; takeWord(u"not")) {
            if (takeWord(u"in")) return contained(std::move(result), Kind::NotIn);
            return fail(QT_TRANSLATE_NOOP("WindowSystem", "Expected && or ||."), start);
        }
        // Longer operators first.
        constexpr std::pair<QStringView, Kind> operations[] = {{u"==", Kind::Equal}, {u"!=", Kind::NotEqual},
            {u"<=", Kind::LessEqual}, {u">=", Kind::GreaterEqual}, {u"<", Kind::Less}, {u">", Kind::Greater}};
        for (const auto& [token, kind] : operations) {
            if (!take(token)) continue;
            result.kind = kind;
            skipSpaces();
            const auto start = at_;
            result.value = literal();
            if (!error_ && kind != Kind::Equal && kind != Kind::NotEqual && result.value.metaType().id() != QMetaType::Double)
                return fail(QT_TRANSLATE_NOOP("WindowSystem", "Expected a number."), start);
            break;
        }
        return result;
    }
    Node contained(Node result, Kind kind)
    {
        result.kind = kind;
        const auto other = key();
        if (other.isEmpty()) return fail(QT_TRANSLATE_NOOP("WindowSystem", "Expected a context key."));
        result.value = other;
        return result;
    }
    Node matches(Node result)
    {
        skipSpaces();
        const auto start = at_;
        if (!take(u"/")) return fail(QT_TRANSLATE_NOOP("WindowSystem", "Expected a regular expression between slashes."));
        const auto first = at_;
        while (at_ < text_.size() && text_[at_] != u'/') at_ += text_[at_] == u'\\' ? 2 : 1;
        if (at_ >= text_.size()) return fail(QT_TRANSLATE_NOOP("WindowSystem", "The regular expression is not closed."), start);
        const auto source = text_.sliced(first, at_ - first).toString();
        if (source.size() > maximumPattern) return fail(QT_TRANSLATE_NOOP("WindowSystem", "The regular expression is too long."), start);
        ++at_;
        auto options = QRegularExpression::PatternOptions(QRegularExpression::NoPatternOption);
        if (at_ < text_.size() && isLetter(text_[at_])) {
            if (text_[at_] != u'i') return fail(QT_TRANSLATE_NOOP("WindowSystem", "Only the regular expression flag i is supported."));
            options = QRegularExpression::CaseInsensitiveOption;
            ++at_;
        }
        result.kind = Kind::Matches;
        result.value = source;
        result.pattern = QRegularExpression(source, options);
        if (!result.pattern.isValid())
            return failText(translated(QT_TRANSLATE_NOOP("WindowSystem", "Invalid regular expression: %1")).arg(result.pattern.errorString()),
                            first + std::max<qsizetype>(0, result.pattern.patternErrorOffset()));
        result.pattern.optimize();
        return result;
    }
    QVariant literal()
    {
        const auto start = at_;
        if (take(u"'")) {
            const auto end = text_.indexOf(u'\'', at_);
            if (end < 0) { fail(QT_TRANSLATE_NOOP("WindowSystem", "The quoted text is not closed."), start); return {}; }
            const auto value = text_.sliced(at_, end - at_).toString();
            at_ = end + 1;
            return value;
        }
        while (at_ < text_.size() && isBare(text_[at_])) ++at_;
        if (at_ == start) { fail(QT_TRANSLATE_NOOP("WindowSystem", "Expected a value.")); return {}; }
        const auto word = text_.sliced(start, at_ - start);
        if (word == u"true") return true;
        if (word == u"false") return false;
        bool number = false;
        const double value = word.toDouble(&number);
        if (number && std::isfinite(value)) return value;
        return word.toString();
    }

    QStringView text_;
    qsizetype at_ = 0;
    int nodes_ = 0;
    std::optional<WhenError> error_;
};

std::variant<WhenExpression, WhenError> WhenExpression::parse(QStringView text) { return WhenParser(text).parse(); }
bool WhenExpression::evaluate(const Lookup& lookup) const { return root_->evaluate(lookup); }
QString WhenExpression::normalized() const { return root_->text(); }

} // namespace window_system
