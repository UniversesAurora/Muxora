#include "overrides_file.hpp"

#include "json_file.hpp"

#include <jsonc/jsonc.hpp>

#include <QCoreApplication>

using namespace Qt::StringLiterals;

namespace muxora {

bool OverridesFile::read(QString* error)
{
    JsonFile file;
    if (!file.read(path_, error))
        return false;
    text_ = file.text;
    all_ = file.value.toObject();
    return true;
}

bool OverridesFile::forget(const std::function<bool(const QString&)>& gone, QString* error)
{
    QString text = text_;
    for (const QString& id : all_.keys()) {
        if (gone(id)) {
            text = *jsonc::remove(text, {id});
            all_.remove(id);
        }
    }
    if (text == text_)
        return true;
    text_ = text;
    return JsonFile::write(path_, text.toUtf8(), error);
}

bool OverridesFile::set(const QString& id, const QString& field, const QJsonValue& value, QString* error)
{
    QJsonObject entry = of(id);
    if (value.isUndefined())
        entry.remove(field);
    else
        entry[field] = value;
    if (entry == of(id))
        return true;
    const QString before = text_.trimmed().isEmpty() ? u"{}\n"_s : text_;
    const auto text = entry.isEmpty() ? jsonc::remove(before, {id})
        : !all_[id].isObject()        ? jsonc::setValue(before, {id}, entry)
        : value.isUndefined()         ? jsonc::remove(before, {id, field})
                                      : jsonc::setValue(before, {id, field}, value);
    if (!text) {
        *error = QCoreApplication::translate("Muxora", "The file is not a JSON object.");
        return false;
    }
    if (!JsonFile::write(path_, text->toUtf8(), error))
        return false;
    text_ = *text;
    if (entry.isEmpty())
        all_.remove(id);
    else
        all_[id] = entry;
    return true;
}

bool OverridesFile::setSetting(const QString& id, const QString& key, const QJsonValue& value, QString* error)
{
    QJsonObject entry = of(id);
    QJsonObject settings = entry["settings"_L1].toObject();
    if (value.isUndefined())
        settings.remove(key);
    else
        settings[key] = value;
    if (settings.isEmpty())
        entry.remove("settings"_L1);
    else
        entry["settings"_L1] = settings;
    if (entry == of(id))
        return true;
    const QString before = text_.trimmed().isEmpty() ? u"{}\n"_s : text_;
    const bool hasObject = all_[id].isObject();
    const bool hasSettingsObject = hasObject && all_[id].toObject()["settings"_L1].isObject();
    const auto text = entry.isEmpty()    ? jsonc::remove(before, {id})
        : !hasObject                     ? jsonc::setValue(before, {id}, entry)
        : settings.isEmpty()             ? jsonc::remove(before, {id, u"settings"_s})
        : !hasSettingsObject             ? jsonc::setValue(before, {id, u"settings"_s}, settings)
        : value.isUndefined()            ? jsonc::remove(before, {id, u"settings"_s, key})
                                         : jsonc::setValue(before, {id, u"settings"_s, key}, value);
    if (!text) {
        *error = QCoreApplication::translate("Muxora", "The file is not a JSON object.");
        return false;
    }
    if (!JsonFile::write(path_, text->toUtf8(), error))
        return false;
    text_ = *text;
    if (entry.isEmpty())
        all_.remove(id);
    else
        all_[id] = entry;
    return true;
}

bool OverridesFile::rename(const QString& from, const QString& to, QString* error)
{
    if (!all_.contains(from))
        return true;
    all_[to] = all_[from];
    text_ = *jsonc::setValue(text_, {to}, all_[from]);
    return forget([&](const QString& id) { return id == from; }, error);
}

} // namespace muxora
