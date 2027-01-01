#pragma once

#include <terminal_view/background_picture.hpp>
#include <window_system/settings_registry.hpp>

#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <memory>

namespace muxora {

// The pictures behind terminals. Those that show the same one share it.
class TerminalBackgrounds final : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    static void declareSettings(window_system::SettingsRegistry& settings, const QString& category);
    static QString file(const window_system::SettingsRegistry& settings, const QJsonObject& own);
    // Without an image while the file is read; loaded() follows then.
    [[nodiscard]] terminal_view::BackgroundPicture picture(const window_system::SettingsRegistry& settings, const QJsonObject& own);

    // What lets the window behind through, from 0 to 1.
    [[nodiscard]] static qreal transparency(const window_system::SettingsRegistry& settings, const QJsonObject& own);

signals:
    // Pictures live as long as someone has them. Asked for in here, this one is there.
    void loaded(const QString& file);
    void failed(const QString& file, const QString& error);

private:
    void load(const QString& file);

    QHash<QString, std::weak_ptr<const QImage>> images_;
    QSet<QString> loading_;
};

} // namespace muxora
