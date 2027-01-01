#pragma once

#include <QJsonObject>
#include <QString>
#include <functional>

namespace muxora {

// What the user adds in Muxora to things that others define: a JSON file with
// an object for each of them, by its ID.
class OverridesFile {
public:
    explicit OverridesFile(QString path) : path_(std::move(path)) {}

    [[nodiscard]] const QString& path() const { return path_; }
    // When it fails, everything stays as it was.
    [[nodiscard]] bool read(QString* error);
    [[nodiscard]] QJsonObject of(const QString& id) const { return all_[id].toObject(); }
    // Takes out what is no longer there, so that it does not come back with a
    // new thing of the same ID. The rest of the text stays.
    [[nodiscard]] bool forget(const std::function<bool(const QString& id)>& gone, QString* error);

    // Undefined takes the field out. The rest of the text stays.
    [[nodiscard]] bool set(const QString& id, const QString& field, const QJsonValue& value, QString* error);
    // Edits a single key inside `<id>.settings` without replacing other keys or
    // comments inside that object. Caller should read() first for latest disk state.
    [[nodiscard]] bool setSetting(const QString& id, const QString& key, const QJsonValue& value, QString* error);

    // Replaces what there may be by the new ID.
    [[nodiscard]] bool rename(const QString& from, const QString& to, QString* error);

    friend bool operator==(const OverridesFile&, const OverridesFile&) = default;

private:
    QString path_;
    QString text_;
    QJsonObject all_;
};

} // namespace muxora
