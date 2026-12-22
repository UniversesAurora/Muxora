// SPDX-License-Identifier: MIT
#include "jsonc/jsonc.hpp"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonParseError>
#include <algorithm>
#include <vector>

using namespace Qt::StringLiterals;

namespace jsonc {
namespace {

constexpr int maxDepth = 128; // Of the parser's recursion, for files made to break it.

struct Node {
    enum class Kind { Scalar, Array, Object } kind = Kind::Scalar;
    qsizetype begin = 0;
    qsizetype end = 0;
    QJsonValue scalar;
    std::vector<Node> items;
    // As an item.
    QString name;           // In an object.
    qsizetype itemBegin = 0; // Of the name or else the value.
    qsizetype comma = -1;   // The one after it.
};

class Parser {
public:
    explicit Parser(QStringView text)
        : text_(text)
    {
    }

    // Nothing when the text is not valid; at() is then where.
    std::optional<Node> parse()
    {
        Node root;
        if (!skipBlanks() || !value(root, 0) || !skipBlanks() || at_ != text_.size())
            return std::nullopt;
        return root;
    }
    [[nodiscard]] qsizetype at() const { return at_; }

private:
    [[nodiscard]] QChar next() const { return at_ < text_.size() ? text_[at_] : QChar(); }

    bool take(QChar c)
    {
        if (next() != c)
            return false;
        ++at_;
        return true;
    }

    // And comments. False in a comment that does not end.
    bool skipBlanks()
    {
        for (;; ++at_) {
            const QChar c = next();
            if (c == u'/') {
                const QStringView rest = text_.sliced(at_);
                if (rest.startsWith("//"_L1)) {
                    const qsizetype end = rest.indexOf(u'\n');
                    at_ = end < 0 ? text_.size() : at_ + end;
                } else if (rest.startsWith("/*"_L1)) {
                    const qsizetype end = rest.indexOf("*/"_L1, 2);
                    if (end < 0)
                        return false;
                    at_ += end + 1;
                } else {
                    return true;
                }
            } else if (c != u' ' && c != u'\t' && c != u'\n' && c != u'\r') {
                return true;
            }
            if (at_ >= text_.size())
                return true;
        }
    }

    bool value(Node& node, int depth)
    {
        node.begin = at_;
        if (next() == u'{' || next() == u'[') {
            node.kind = next() == u'{' ? Node::Kind::Object : Node::Kind::Array;
            if (depth == maxDepth || !items(node, depth))
                return false;
        } else if (!scalar(node.scalar)) {
            return false;
        }
        node.end = at_;
        return true;
    }

    bool items(Node& node, int depth)
    {
        const bool object = node.kind == Node::Kind::Object;
        const QChar close = object ? u'}' : u']';
        ++at_;
        for (;;) {
            if (!skipBlanks())
                return false;
            if (take(close))
                return true;
            if (!node.items.empty() && node.items.back().comma < 0)
                return false;
            Node item;
            item.itemBegin = at_;
            if (object) {
                QJsonValue name;
                if (next() != u'"' || !scalar(name) || !skipBlanks() || !take(u':') || !skipBlanks())
                    return false;
                item.name = name.toString();
            }
            if (!value(item, depth + 1) || !skipBlanks())
                return false;
            if (take(u','))
                item.comma = at_ - 1;
            node.items.push_back(std::move(item));
        }
    }

    // Qt decides what is a string, a number or a word.
    bool scalar(QJsonValue& value)
    {
        qsizetype end = at_;
        if (next() == u'"') {
            do {
                end += end < text_.size() && text_[end] == u'\\' ? 2 : 1;
            } while (end < text_.size() && text_[end] != u'"');
            ++end;
        } else {
            while (end < text_.size() && (text_[end].isLetterOrNumber() || "+-."_L1.contains(text_[end])))
                ++end;
        }
        if (end == at_ || end > text_.size())
            return false;
        QJsonParseError error;
        value = QJsonValue::fromJson(text_.sliced(at_, end - at_).toUtf8(), &error);
        if (error.error != QJsonParseError::NoError)
            return false;
        at_ = end;
        return true;
    }

    QStringView text_;
    qsizetype at_ = 0;
};

QJsonValue toValue(const Node& node)
{
    if (node.kind == Node::Kind::Array) {
        QJsonArray array;
        for (const Node& item : node.items)
            array.append(toValue(item));
        return array;
    }
    if (node.kind == Node::Kind::Object) {
        QJsonObject object;
        for (const Node& item : node.items)
            object.insert(item.name, toValue(item));
        return object;
    }
    return node.scalar;
}

// The place of an item in its container; of a repeated name the last, which
// is the one that counts.
qsizetype indexOf(const Node& container, const std::variant<QString, qsizetype>& step)
{
    if (const auto* index = std::get_if<qsizetype>(&step))
        return container.kind == Node::Kind::Array && *index >= 0 && *index < qsizetype(container.items.size()) ? *index : -1;
    if (container.kind != Node::Kind::Object)
        return -1;
    for (qsizetype i = qsizetype(container.items.size()) - 1; i >= 0; --i) {
        if (container.items[size_t(i)].name == std::get<QString>(step))
            return i;
    }
    return -1;
}

const Node* find(const Node& root, const Path& path, qsizetype steps)
{
    const Node* node = &root;
    for (qsizetype i = 0; i < steps; ++i) {
        const qsizetype index = indexOf(*node, path[i]);
        if (index < 0)
            return nullptr;
        node = &node->items[size_t(index)];
    }
    return node;
}

bool isBlank(QChar c)
{
    return c == u' ' || c == u'\t';
}

qsizetype lineStart(const QString& text, qsizetype at)
{
    return at == 0 ? 0 : text.lastIndexOf(u'\n', at - 1) + 1;
}

QString indentation(const QString& text, qsizetype at)
{
    const qsizetype begin = lineStart(text, at);
    qsizetype end = begin;
    while (end < text.size() && isBlank(text[end]))
        ++end;
    return text.sliced(begin, end - begin);
}

QString newLine(const QString& text)
{
    const qsizetype first = text.indexOf(u'\n');
    return first > 0 && text[first - 1] == u'\r' ? u"\r\n"_s : u"\n"_s;
}

// As it stands in a line with this indentation.
QString written(const QJsonValue& value, const QString& text, const QString& indent)
{
    const bool empty = (value.isArray() && value.toArray().isEmpty()) || (value.isObject() && value.toObject().isEmpty());
    const bool lines = !empty && (value.isArray() || value.isObject());
    QString json = QString::fromUtf8(value.toJson(lines ? QJsonValue::JsonFormat::Indented : QJsonValue::JsonFormat::Compact)).trimmed();
    return json.replace(u'\n', newLine(text) + indent);
}

// Past the comments that follow on the same line. Tells whether the line ends
// in one that takes the rest of it.
qsizetype pastComments(const QString& text, qsizetype at, bool* takesLine)
{
    *takesLine = false;
    for (qsizetype i = at; i < text.size();) {
        const QStringView rest = QStringView(text).sliced(i);
        if (isBlank(rest.front())) {
            ++i;
        } else if (rest.startsWith("//"_L1)) {
            *takesLine = true;
            const qsizetype end = rest.indexOf(u'\n');
            at = end < 0 ? text.size() : i + end;
            return at > 0 && text[at - 1] == u'\r' ? at - 1 : at;
        } else if (rest.startsWith("/*"_L1)) {
            const qsizetype end = rest.indexOf("*/"_L1, 2) + 2;
            if (rest.first(end).contains(u'\n'))
                return at;
            at = i += end;
        } else {
            return at;
        }
    }
    return at;
}

// Adds an item, `name` with its colon or nothing, after all others.
QString added(QString text, const Node& container, const QString& name, const QJsonValue& value)
{
    const QString line = newLine(text);
    const QString inside = indentation(text, container.begin) + u"    "_s;
    if (container.items.empty()) {
        // Below the comments there are.
        qsizetype end = container.end - 1;
        while (text[end - 1].isSpace())
            --end;
        const QString item = line + inside + name + written(value, text, inside) + line + indentation(text, container.begin);
        return text.replace(end, container.end - 1 - end, item);
    }
    const Node& last = container.items.back();
    bool takesLine = false;
    const qsizetype at = pastComments(text, last.comma < 0 ? last.end : last.comma + 1, &takesLine);
    const qsizetype start = lineStart(text, last.itemBegin);
    const QString before = text.sliced(start, last.itemBegin - start);
    const bool ownLine = std::ranges::all_of(before, isBlank);
    const QString indent = ownLine ? before : inside;
    const QString item = (ownLine || takesLine ? line + indent : u" "_s) + name
        + written(value, text, ownLine || takesLine ? indent : indentation(text, last.itemBegin));
    text.insert(at, item);
    if (last.comma < 0)
        text.insert(last.end, u',');
    return text;
}

} // namespace

ParseResult parse(QStringView text)
{
    Parser parser(text);
    if (const auto root = parser.parse())
        return {toValue(*root)};
    const QStringView before = text.first(std::min(parser.at(), text.size()));
    return {QJsonValue(QJsonValue::Undefined), int(before.count(u'\n')) + 1, int(before.size() - before.lastIndexOf(u'\n'))};
}

std::optional<QString> setValue(const QString& text, const Path& path, const QJsonValue& value)
{
    const auto root = Parser(text).parse();
    if (!root)
        return std::nullopt;
    if (const Node* node = find(*root, path, path.size()))
        return QString(text).replace(node->begin, node->end - node->begin, written(value, text, indentation(text, node->begin)));
    const Node* container = path.isEmpty() ? nullptr : find(*root, path, path.size() - 1);
    const auto* name = container && container->kind == Node::Kind::Object ? std::get_if<QString>(&path.last()) : nullptr;
    if (!name)
        return std::nullopt;
    return added(text, *container, written(*name, text, {}) + u": "_s, value);
}

std::optional<QString> append(const QString& text, const Path& array, const QJsonValue& value)
{
    const auto root = Parser(text).parse();
    const Node* container = root ? find(*root, array, array.size()) : nullptr;
    if (!container || container->kind != Node::Kind::Array)
        return std::nullopt;
    return added(text, *container, {}, value);
}

std::optional<QString> remove(const QString& text, const Path& path)
{
    const auto root = Parser(text).parse();
    const Node* container = root && !path.isEmpty() ? find(*root, path, path.size() - 1) : nullptr;
    const qsizetype index = container ? indexOf(*container, path.last()) : -1;
    if (index < 0)
        return std::nullopt;
    const Node& item = container->items[size_t(index)];
    qsizetype begin = item.itemBegin;
    qsizetype end = item.comma < 0 ? item.end : item.comma + 1;
    // With its line when nothing else is there.
    const qsizetype start = lineStart(text, begin);
    qsizetype rest = end;
    while (rest < text.size() && (isBlank(text[rest]) || text[rest] == u'\r'))
        ++rest;
    QString result = text;
    if (start > 0 && rest < text.size() && text[rest] == u'\n'
        && std::ranges::all_of(QStringView(text).sliced(start, begin - start), isBlank)) {
        begin = start;
        end = rest + 1;
    } else if (item.comma >= 0) {
        while (isBlank(text[end]))
            ++end;
    } else {
        while (begin > 0 && isBlank(text[begin - 1]))
            --begin;
    }
    // A comment between the name and the comma goes with the item.
    result.remove(begin, end - begin);
    if (index > 0 && item.comma < 0)
        result.remove(container->items[size_t(index) - 1].comma, 1);
    return result;
}

} // namespace jsonc
