#include "color_scheme.hpp"

#include <QColor>
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;
using terminal_core::Rgb;

namespace muxora {
namespace {

constexpr std::array colorNames{"black"_L1, "red"_L1, "green"_L1, "yellow"_L1, "blue"_L1, "purple"_L1, "cyan"_L1, "white"_L1,
                                "brightBlack"_L1, "brightRed"_L1, "brightGreen"_L1, "brightYellow"_L1, "brightBlue"_L1,
                                "brightPurple"_L1, "brightCyan"_L1, "brightWhite"_L1};

Rgb written(const QString& text)
{
    return text.startsWith(u'#') ? QColor::fromString(text).rgb() : 0;
}

bool isWritten(const QJsonValue& value)
{
    const QString text = value.toString();
    return (text.size() == 4 || text.size() == 7) && text.startsWith(u'#') && QColor::isValidColorName(text);
}

bool isDark(Rgb color)
{
    return qGray(color) < 128;
}

} // namespace

const QList<ColorScheme>& ColorScheme::builtIn()
{
    static const QList<ColorScheme> schemes = [] {
        QFile file(u":/muxora/color_schemes.json"_s);
        const bool opened = file.open(QIODevice::ReadOnly);
        Q_ASSERT(opened);
        return read(QJsonDocument::fromJson(file.readAll()).array());
    }();
    return schemes;
}

QList<ColorScheme> ColorScheme::read(const QJsonValue& schemes)
{
    QList<ColorScheme> result;
    for (const QJsonValue value : schemes.toArray()) {
        ColorScheme scheme{.name = value["name"].toString()};
        const auto take = [&value](Rgb& color, QLatin1StringView name) {
            if (const Rgb given = written(value[name].toString()))
                color = given;
        };
        take(scheme.colors.background, "background"_L1);
        take(scheme.colors.foreground, "foreground"_L1);
        take(scheme.colors.cursor, "cursorColor"_L1);
        for (size_t i = 0; i < colorNames.size(); ++i)
            take(scheme.colors.palette.at(i), colorNames.at(i));
        const bool dark = isDark(scheme.colors.background);
        scheme.selectionBackground = dark ? 0xff264f78 : 0xffadd6ff; // As in VS Code.
        take(scheme.selectionBackground, "selectionBackground"_L1);
        // Colored text can be read on it only when it is about as dark as the background.
        if (isDark(scheme.selectionBackground) != dark)
            scheme.selectionForeground = dark ? 0xff000000 : 0xffffffff;
        result << scheme;
    }
    return result;
}

QString ColorScheme::problem(const QJsonValue& schemes)
{
    int number = 0;
    for (const QJsonValue value : schemes.toArray()) {
        ++number;
        const QJsonObject scheme = value.toObject();
        if (scheme["name"_L1].toString().isEmpty())
            return QCoreApplication::translate("Muxora", "Color scheme %1 has no name.").arg(number);
        for (auto part = scheme.begin(); part != scheme.end(); ++part) {
            const QString& key = part.key();
            const bool known = key == "background"_L1 || key == "foreground"_L1 || key == "cursorColor"_L1 || key == "selectionBackground"_L1
                || std::ranges::find(colorNames, key) != colorNames.end();
            if (key != "name"_L1 && (!known || !isWritten(*part)))
                return QCoreApplication::translate("Muxora", "Color scheme “%1”: “%2” is not known or no color such as #1e90ff.")
                    .arg(scheme["name"_L1].toString(), key);
        }
    }
    return {};
}

ColorScheme ColorScheme::find(const QString& name, const QList<ColorScheme>& own)
{
    for (const QList<ColorScheme>* schemes : {&own, &builtIn()}) {
        const auto scheme = std::find_if(schemes->crbegin(), schemes->crend(), [&](const ColorScheme& each) { return each.name == name; });
        if (scheme != schemes->crend())
            return *scheme;
    }
    return builtIn().first();
}

Rgb colorOf(const QString& text, const terminal_core::Colors& colors)
{
    const auto name = std::ranges::find(colorNames, text);
    return name != colorNames.end() ? colors.palette.at(size_t(name - colorNames.begin())) : written(text);
}

} // namespace muxora
