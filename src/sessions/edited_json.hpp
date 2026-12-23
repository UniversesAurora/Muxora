#pragma once

#include <jsonc/jsonc.hpp>

#include <QJsonObject>
#include <QString>

namespace muxora {

// The text with what differs between two of our objects changed, so that
// comments and what others added stay.
inline QString editedJson(QString text, const QJsonObject& before, const QJsonObject& after)
{
    QStringList keys = before.keys() + after.keys();
    keys.removeDuplicates();
    for (const QString& key : std::as_const(keys)) {
        if (before[key] != after[key])
            text = *(after.contains(key) ? jsonc::setValue(text, {key}, after[key]) : jsonc::remove(text, {key}));
    }
    return text;
}

} // namespace muxora
