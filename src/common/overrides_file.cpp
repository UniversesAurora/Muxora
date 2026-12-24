#include "overrides_file.hpp"

#include "json_file.hpp"

#include <jsonc/jsonc.hpp>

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

bool OverridesFile::rename(const QString& from, const QString& to, QString* error)
{
    if (!all_.contains(from))
        return true;
    all_[to] = all_[from];
    text_ = *jsonc::setValue(text_, {to}, all_[from]);
    return forget([&](const QString& id) { return id == from; }, error);
}

} // namespace muxora
