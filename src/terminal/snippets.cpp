// SPDX-License-Identifier: MIT
#include "snippets.hpp"

#include "common/json_file.hpp"

#include <jsonc/jsonc.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <iterator>
#include <utility>

using namespace Qt::StringLiterals;
using namespace terminal_core;

namespace muxora {
namespace {

constexpr std::pair<QLatin1StringView, QString Snippet::*> optionalTexts[]{
    {"folder"_L1, &Snippet::folder},
    {"description"_L1, &Snippet::description},
};

QString notAList()
{
    return QCoreApplication::translate("Muxora", "The file must contain a list of snippets.");
}

QString changedMeanwhile()
{
    return QCoreApplication::translate("Muxora", "The file was changed by someone else meanwhile.");
}

bool isKnown(QStringView name)
{
    return name == "clipboard"_L1 || name == "selection"_L1 || name == "host"_L1 || name == "cwd"_L1;
}

// Calls for what stays as it is, and for what is to be filled in.
void parse(QStringView text, const std::function<void(QStringView)>& stays,
           const std::function<void(const QString& name, const QString& defaultValue)>& placeholder)
{
    static const QRegularExpression special(
        uR"(\$\$|\$\{([\p{L}_-][\p{L}\p{Nd}_ -]*)(?::(?![-=?+])([^}]*))?\})"_s);
    qsizetype done = 0;
    for (const QRegularExpressionMatch& match : special.globalMatchView(text)) {
        stays(text.sliced(done, match.capturedStart() - done));
        if (match.hasCaptured(1))
            placeholder(match.captured(1), match.captured(2));
        else
            stays(u"$");
        done = match.capturedEnd();
    }
    stays(text.sliced(done));
}

QJsonObject toJson(const Snippet& snippet)
{
    QJsonObject object{{"name"_L1, snippet.name}, {"text"_L1, snippet.text}};
    for (const auto& [key, member] : optionalTexts) {
        if (!(snippet.*member).isEmpty())
            object[key] = snippet.*member;
    }
    if (!snippet.enter)
        object["enter"_L1] = false;
    if (!snippet.hosts.isEmpty())
        object["hosts"_L1] = QJsonArray::fromStringList(snippet.hosts);
    return object;
}

// What is wrong with it goes to `error`.
std::optional<Snippet> fromJson(const QJsonValue& value, QString* error)
{
    if (!value.isObject()) {
        *error = QCoreApplication::translate("Muxora", "It must be a JSON object.");
        return std::nullopt;
    }
    Snippet snippet{.name = value["name"_L1].toString(), .text = value["text"_L1].toString()};
    if (snippet.name.trimmed().isEmpty() || snippet.text.isEmpty()) {
        *error = QCoreApplication::translate("Muxora", "It needs “name” and “text”.");
        return std::nullopt;
    }
    for (const auto& [key, member] : optionalTexts) {
        const QJsonValue text = value[key];
        if (!text.isUndefined() && !text.isString()) {
            *error = QCoreApplication::translate("Muxora", "“%1” must be text.").arg(key);
            return std::nullopt;
        }
        snippet.*member = text.toString();
    }
    const QJsonValue enter = value["enter"_L1];
    if (!enter.isUndefined() && !enter.isBool()) {
        *error = QCoreApplication::translate("Muxora", "“enter” must be true or false.");
        return std::nullopt;
    }
    snippet.enter = enter.toBool(true);
    const QJsonValue hosts = value["hosts"_L1];
    const QJsonArray names = hosts.toArray();
    if ((!hosts.isUndefined() && !hosts.isArray()) || !std::all_of(names.begin(), names.end(), [](const QJsonValue& name) { return name.isString(); })) {
        *error = QCoreApplication::translate("Muxora", "“hosts” must be a list of names.");
        return std::nullopt;
    }
    for (const QJsonValue& name : names)
        snippet.hosts << name.toString();
    return snippet;
}

} // namespace

QList<SnippetPlaceholder> snippetPlaceholders(QStringView text)
{
    QList<SnippetPlaceholder> result;
    parse(text, [](QStringView) {}, [&](const QString& name, const QString& defaultValue) {
        if (isKnown(name))
            return;
        const auto found = std::ranges::find(result, name, &SnippetPlaceholder::name);
        if (found == result.end())
            result.append({name, defaultValue});
        else if (found->defaultValue.isEmpty())
            found->defaultValue = defaultValue;
    });
    return result;
}

QString expandSnippet(QStringView text, const QHash<QString, QString>& values)
{
    QString result;
    parse(text, [&](QStringView stays) { result += stays; },
          [&](const QString& name, const QString& defaultValue) { result += values.value(name, defaultValue); });
    return result;
}

std::optional<Snippet> snippetOfInput(const QList<TypedInput>& input)
{
    QString text;
    const auto add = [&](const QString& typed) {
        for (const QChar letter : typed) {
            if (letter == u'\r')
                text += u'\n';
            else if (letter == u'\n' || letter.category() != QChar::Other_Control)
                text += letter;
            else
                return false;
        }
        return true;
    };
    for (const TypedInput& each : input) {
        if (const auto* given = std::get_if<TextInput>(&each)) {
            if (!add(QString(given->text).replace(u"\r\n"_s, u"\n"_s)))
                return std::nullopt;
            continue;
        }
        const KeyInput& key = std::get<KeyInput>(each);
        const Qt::KeyboardModifiers held = key.modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
        const bool altGr = held == (Qt::ControlModifier | Qt::AltModifier) && !key.isCtrlAlt;
        if (held != Qt::NoModifier && !altGr)
            return std::nullopt;
        if (key.key == Qt::Key_Return || key.key == Qt::Key_Enter) {
            text += u'\n';
        } else if (key.key == Qt::Key_Backspace) {
            if (!text.isEmpty() && !text.endsWith(u'\n'))
                text.chop(text.size() > 1 && text.back().isLowSurrogate() ? 2 : 1);
        } else if (key.text.isEmpty() || !add(key.text)) {
            return std::nullopt;
        }
    }
    Snippet snippet{.enter = text.endsWith(u'\n')};
    if (snippet.enter)
        text.chop(1);
    if (text.isEmpty())
        return std::nullopt;
    static const QRegularExpression special(u"\\$(?=[${])"_s);
    snippet.text = text.replace(special, u"$$"_s);
    return snippet;
}

SnippetStore::SnippetStore(const QString& userDirectory, QObject* parent)
    : QObject(parent), path_(QDir(userDirectory).absoluteFilePath(u"snippets.json"_s))
{
    connect(&watched_, &WatchedFiles::changed, this, &SnippetStore::refresh);
    refresh();
}

QList<Snippet> SnippetStore::forHost(const QStringList& names) const
{
    QList<Snippet> result;
    std::ranges::copy_if(snippets_, std::back_inserter(result), [&](const Snippet& snippet) {
        return snippet.hosts.isEmpty()
            || std::ranges::any_of(names, [&](const QString& name) { return snippet.hosts.contains(name); });
    });
    return result;
}

void SnippetStore::refresh()
{
    const auto before = std::pair(snippets_, problems_);
    read();
    // What changes between reading a file and watching it goes unnoticed.
    if (watched_.watch({path_}))
        read();
    if (before != std::pair(snippets_, problems_))
        emit changed();
}

void SnippetStore::read()
{
    JsonFile file;
    QString error;
    const bool valid = file.read(path_, &error);
    bytes_ = file.bytes;
    if (!valid || !(file.value.isUndefined() || file.value.isArray())) {
        problems_ = {valid ? notAList() : error};
        return;
    }
    snippets_.clear();
    indexes_.clear();
    problems_.clear();
    const QJsonArray entries = file.value.toArray();
    for (qsizetype i = 0; i < entries.size(); ++i) {
        if (const auto snippet = fromJson(entries[i], &error)) {
            snippets_ << *snippet;
            indexes_ << i;
        } else {
            problems_ << QCoreApplication::translate("Muxora", "Snippet %1: %2").arg(QString::number(i + 1), error);
        }
    }
}

qsizetype SnippetStore::find(const Snippet& snippet, QString* error) const
{
    const qsizetype at = snippets_.indexOf(snippet);
    if (at < 0)
        *error = changedMeanwhile();
    return at < 0 ? -1 : indexes_[at];
}

bool SnippetStore::write(const std::function<std::optional<QString>(const QString& text)>& edited, QString* error)
{
    JsonFile file;
    bool done = file.read(path_, error);
    if (done && file.bytes != bytes_) {
        *error = changedMeanwhile();
        done = false;
    }
    if (done) {
        const auto text = edited(file.value.isUndefined() ? u"[]\n"_s : file.text);
        if (!text)
            *error = notAList();
        done = text && JsonFile::write(path_, text->toUtf8(), error);
    }
    refresh();
    return done;
}

bool SnippetStore::add(const Snippet& snippet, QString* error)
{
    return write([&](const QString& text) { return jsonc::append(text, {}, toJson(snippet)); }, error);
}

bool SnippetStore::replace(const Snippet& before, const Snippet& after, QString* error)
{
    const qsizetype index = find(before, error);
    if (index < 0)
        return false;
    return write([&](const QString& text) {
        std::optional<QString> result = text;
        const QJsonObject from = toJson(before);
        const QJsonObject to = toJson(after);
        for (const QString& key : (from.keys() + to.keys())) {
            if (!result || from[key] == to[key])
                continue;
            if (to.contains(key))
                result = jsonc::setValue(*result, {index, key}, to[key]);
            else
                while (const auto without = jsonc::remove(*result, {index, key})) // It may be there twice.
                    result = without;
        }
        return result;
    }, error);
}

bool SnippetStore::remove(const Snippet& snippet, QString* error)
{
    const qsizetype index = find(snippet, error);
    return index >= 0 && write([&](const QString& text) { return jsonc::remove(text, {index}); }, error);
}

} // namespace muxora
