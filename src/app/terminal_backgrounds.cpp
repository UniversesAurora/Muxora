#include "terminal_backgrounds.hpp"

#include <QCoreApplication>
#include <QFuture>
#include <QImageReader>
#include <QPromise>
#include <QThreadPool>

using namespace Qt::StringLiterals;
using namespace window_system;

namespace muxora {
namespace {

constexpr auto seeThrough = "terminal.background.transparency"_L1;
constexpr auto image = "terminal.background.image"_L1;
constexpr auto fit = "terminal.background.fit"_L1;
constexpr auto position = "terminal.background.position"_L1;
constexpr auto opacity = "terminal.background.opacity"_L1;

struct Loaded {
    std::shared_ptr<const QImage> image;
    QString error;
};

Loaded read(const QString& file)
{
    QImageReader reader(file);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true); // As photos say how they were held.
    QImage picture = reader.read();
    if (picture.isNull())
        return {nullptr, reader.errorString()};
    return {std::make_shared<const QImage>(std::move(picture)), {}};
}

terminal_view::BackgroundPicture::Fit fitNamed(const QString& name)
{
    using enum terminal_view::BackgroundPicture::Fit;
    return name == u"whole" ? Whole : name == u"stretch" ? Stretch : name == u"actual" ? Actual : name == u"tile" ? Tile : Fill;
}

Qt::Alignment positionNamed(const QString& name)
{
    const Qt::Alignment across = name.endsWith("left"_L1, Qt::CaseInsensitive) ? Qt::AlignLeft
        : name.endsWith("right"_L1, Qt::CaseInsensitive)                       ? Qt::AlignRight
                                                                               : Qt::AlignHCenter;
    const Qt::Alignment down = name.startsWith("top"_L1) ? Qt::AlignTop : name.startsWith("bottom"_L1) ? Qt::AlignBottom : Qt::AlignVCenter;
    return across | down;
}

} // namespace

void TerminalBackgrounds::declareSettings(SettingsRegistry& settings, const QString& category)
{
    using Kind = SettingDefinition::Kind;
    settings.add({.category = category,
                  .id = seeThrough,
                  .title = QCoreApplication::translate("Muxora", "Transparency of the background"),
                  .description = QCoreApplication::translate("Muxora", "How much of what is behind the window shows through. Characters are smoothed in grayscale then, as ClearType needs to know the color behind them."),
                  .kind = Kind::Integer,
                  .defaultValue = 0,
                  .minimum = 0,
                  .maximum = 100,
                  .suffix = u"%"_s,
                  .perContent = true});
    settings.add({.category = category,
                  .id = image,
                  .title = QCoreApplication::translate("Muxora", "Background picture"),
                  .description = QCoreApplication::translate("Muxora", "The path of an image file. Leave empty for none."),
                  .kind = Kind::Text,
                  .defaultValue = QString(),
                  .perContent = true});
    settings.add({.category = category,
                  .id = opacity,
                  .title = QCoreApplication::translate("Muxora", "Strength of the background picture"),
                  .description = QCoreApplication::translate("Muxora", "The lower, the more of the background color shows, and the easier the text is to read."),
                  .kind = Kind::Integer,
                  .defaultValue = 100,
                  .minimum = 0,
                  .maximum = 100,
                  .suffix = u"%"_s,
                  .perContent = true});
    settings.add({.category = category,
                  .id = fit,
                  .title = QCoreApplication::translate("Muxora", "Size of the background picture"),
                  .kind = Kind::Choice,
                  .defaultValue = u"fill"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Fills the terminal"), u"fill"_s},
                              {QCoreApplication::translate("Muxora", "Shows all of it"), u"whole"_s},
                              {QCoreApplication::translate("Muxora", "Stretched"), u"stretch"_s},
                              {QCoreApplication::translate("Muxora", "Its own size"), u"actual"_s},
                              {QCoreApplication::translate("Muxora", "Tiled"), u"tile"_s}},
                  .perContent = true});
    settings.add({.category = category,
                  .id = position,
                  .title = QCoreApplication::translate("Muxora", "Position of the background picture"),
                  .description = QCoreApplication::translate("Muxora", "Which part stays when it does not fit, or where it is when it is smaller."),
                  .kind = Kind::Choice,
                  .defaultValue = u"center"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Center"), u"center"_s},
                              {QCoreApplication::translate("Muxora", "Top"), u"top"_s},
                              {QCoreApplication::translate("Muxora", "Bottom"), u"bottom"_s},
                              {QCoreApplication::translate("Muxora", "Left"), u"left"_s},
                              {QCoreApplication::translate("Muxora", "Right"), u"right"_s},
                              {QCoreApplication::translate("Muxora", "Top left"), u"topLeft"_s},
                              {QCoreApplication::translate("Muxora", "Top right"), u"topRight"_s},
                              {QCoreApplication::translate("Muxora", "Bottom left"), u"bottomLeft"_s},
                              {QCoreApplication::translate("Muxora", "Bottom right"), u"bottomRight"_s}},
                  .perContent = true});
}

QString TerminalBackgrounds::file(const SettingsRegistry& settings, const QJsonObject& own)
{
    return settings.value(image, own).toString().trimmed();
}

terminal_view::BackgroundPicture TerminalBackgrounds::picture(const SettingsRegistry& settings, const QJsonObject& own)
{
    const QString path = file(settings, own);
    if (path.isEmpty())
        return {};
    std::shared_ptr<const QImage> shared = images_.value(path).lock();
    if (!shared)
        load(path);
    return {.image = std::move(shared),
            .fit = fitNamed(settings.value(fit, own).toString()),
            .position = positionNamed(settings.value(position, own).toString()),
            .opacity = settings.value(opacity, own).toInt() / 100.0};
}

qreal TerminalBackgrounds::transparency(const SettingsRegistry& settings, const QJsonObject& own)
{
    return settings.value(seeThrough, own).toInt() / 100.0;
}

void TerminalBackgrounds::load(const QString& file)
{
    if (loading_.contains(file))
        return;
    loading_.insert(file);
    // A large photo takes longer than a frame.
    const auto promise = std::make_shared<QPromise<Loaded>>();
    promise->start();
    promise->future().then(this, [this, file](const Loaded& result) {
        loading_.remove(file);
        if (!result.image) {
            images_.remove(file);
            emit failed(file, result.error);
            return;
        }
        images_.insert(file, result.image);
        emit loaded(file);
    });
    QThreadPool::globalInstance()->start([promise, file] {
        promise->addResult(read(file));
        promise->finish();
    });
}

} // namespace muxora
