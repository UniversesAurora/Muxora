#pragma once

#include <jsonc/jsonc.hpp>

#include <QJsonObject>
#include <QString>

namespace muxora {

// The text with what differs between two of our objects changed, so that
// comments and what others added stay — recursing into nested JSON objects
// such as `settings` so inner comments are preserved too.
inline QString editedJson(QString text, const QJsonObject& before, const QJsonObject& after, const jsonc::Path& path = {})
{
    QStringList keys = before.keys() + after.keys();
    keys.removeDuplicates();
    for (const QString& key : std::as_const(keys)) {
        if (before[key] == after[key])
            continue;
        jsonc::Path here = path;
        here.append(key);
        if (before[key].isObject() && after.contains(key) && after[key].isObject()) {
            text = editedJson(std::move(text), before[key].toObject(), after[key].toObject(), here);
            continue;
        }
        text = *(after.contains(key) ? jsonc::setValue(text, here, after[key]) : jsonc::remove(text, here));
    }
    return text;
}

} // namespace muxora
