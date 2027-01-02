#include "terminal_look.hpp"

#include "terminal/terminal_pane.hpp"
#include "terminal_backgrounds.hpp"

#include <terminal_view/terminal_view.hpp>
#include <window_system/interface_appearance.hpp>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <utility>

using namespace Qt::StringLiterals;

namespace muxora {

using namespace window_system;

namespace {

// The usual fonts stand in for what those of the user lack.
QFont adjusted(QFont font, const QString& wanted, double size, const QJsonObject& features)
{
    font.setFamilies(interfaceFontFamilies(wanted) + font.families());
    font.setPointSizeF(size);
    for (auto feature = features.begin(); feature != features.end(); ++feature) {
        if (const auto tag = QFont::Tag::fromString(feature.key()))
            font.setFeature(*tag, quint32(feature.value().toInt()));
    }
    return font;
}

terminal_view::Antialiasing antialiasing(const QString& name)
{
    using enum terminal_view::Antialiasing;
    return name == u"cleartype" ? ClearType : name == u"aliased" ? Aliased : Grayscale;
}

QFont::Weight weight(const QString& name)
{
    return name == u"thin" ? QFont::Thin
        : name == u"extralight" ? QFont::ExtraLight
        : name == u"light"      ? QFont::Light
        : name == u"medium"     ? QFont::Medium
        : name == u"semibold"   ? QFont::DemiBold
        : name == u"bold"       ? QFont::Bold
        : name == u"extrabold"  ? QFont::ExtraBold
        : name == u"black"      ? QFont::Black
                                : QFont::Normal;
}

terminal_view::CursorStyle cursorStyle(const QString& name)
{
    using enum terminal_view::CursorStyle;
    return name == u"bar" ? Bar
        : name == u"underline"       ? Underline
        : name == u"doubleUnderline" ? DoubleUnderline
        : name == u"outline"         ? Outline
        : name == u"lowBlock"        ? LowBlock
        : name == u"none"            ? None
                                     : Block;
}

terminal_view::CursorBlink cursorBlink(const QString& name)
{
    using enum terminal_view::CursorBlink;
    return name == u"smooth" ? Smooth : name == u"phase" ? Phase : name == u"expand" ? Expand : Blink;
}

terminal_view::CursorMotion cursorMotion(const QString& name)
{
    using enum terminal_view::CursorMotion;
    return name == u"slide" ? Slide : name == u"trail" ? Trail : Jump;
}

} // namespace

QVector<SettingDefinition::Choice> terminal_look::schemeChoices(const QList<ColorScheme>& own)
{
    QVector<SettingDefinition::Choice> choices;
    for (const ColorScheme& scheme : own + ColorScheme::builtIn()) {
        if (std::ranges::none_of(choices, [&](const auto& choice) { return choice.value == scheme.name; }))
            choices.append({scheme.name, scheme.name});
    }
    return choices;
}

void terminal_look::declareSettings(SettingsRegistry& settings, const QString& text, const QString& colors)
{
    using Kind = SettingDefinition::Kind;
    settings.add({.category = colors,
                  .id = u"terminal.colorScheme"_s,
                  .title = QCoreApplication::translate("Muxora", "Colors of the terminal"),
                  .kind = Kind::Choice,
                  .defaultValue = ColorScheme::builtIn().first().name,
                  .choices = schemeChoices({}),
                  .otherText = true,
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.colorSchemes"_s,
                  .title = QCoreApplication::translate("Muxora", "Color schemes of your own"),
                  .description = QCoreApplication::translate("Muxora", "Written as in Windows Terminal, so that published schemes can be pasted: [{\"name\": \"Night\", \"background\": \"#101010\", \"foreground\": \"#d0d0d0\", \"red\": \"#ff6060\"}]."),
                  .kind = Kind::Json,
                  .defaultValue = QJsonArray(),
                  .jsonError = ColorScheme::problem});
    settings.add({.category = colors,
                  .id = u"terminal.minimumContrast"_s,
                  .title = QCoreApplication::translate("Muxora", "Least contrast of text"),
                  .description = QCoreApplication::translate("Muxora", "Makes text lighter or darker where it is too close to the color behind it. 4.5 is easy to read, 21 is black on white, and 1 leaves the colors as they are."),
                  .kind = Kind::Real,
                  .defaultValue = 4.5,
                  .minimum = 1,
                  .maximum = 21,
                  .decimals = 1,
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.boldBrightColors"_s,
                  .title = QCoreApplication::translate("Muxora", "Bright colors for bold text"),
                  .description = QCoreApplication::translate("Muxora", "Bold text in one of the eight basic colors has the bright one instead."),
                  .defaultValue = true,
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.cursorStyle"_s,
                  .title = QCoreApplication::translate("Muxora", "Cursor of the terminal"),
                  .description = QCoreApplication::translate("Muxora", "Until the program chooses one itself, as many shells do."),
                  .kind = Kind::Choice,
                  .defaultValue = u"block"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Block"), u"block"_s},
                              {QCoreApplication::translate("Muxora", "Bar"), u"bar"_s},
                              {QCoreApplication::translate("Muxora", "Underline"), u"underline"_s},
                              {QCoreApplication::translate("Muxora", "Double underline"), u"doubleUnderline"_s},
                              {QCoreApplication::translate("Muxora", "Outline"), u"outline"_s},
                              {QCoreApplication::translate("Muxora", "Low block"), u"lowBlock"_s}},
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.cursorStyleInactive"_s,
                  .title = QCoreApplication::translate("Muxora", "Cursor without the focus"),
                  .kind = Kind::Choice,
                  .defaultValue = u"outline"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Outline"), u"outline"_s},
                              {QCoreApplication::translate("Muxora", "Block"), u"block"_s},
                              {QCoreApplication::translate("Muxora", "Bar"), u"bar"_s},
                              {QCoreApplication::translate("Muxora", "Underline"), u"underline"_s},
                              {QCoreApplication::translate("Muxora", "The same as with it"), u"same"_s},
                              {QCoreApplication::translate("Muxora", "None"), u"none"_s}},
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.programCursor"_s,
                  .title = QCoreApplication::translate("Muxora", "Programs choose the cursor"),
                  .description = QCoreApplication::translate("Muxora", "Lets them change its shape and whether it blinks. Editors show their modes with it."),
                  .defaultValue = true,
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.cursorWidth"_s,
                  .title = QCoreApplication::translate("Muxora", "Line width of the cursor"),
                  .description = QCoreApplication::translate("Muxora", "For bar, underlines and outline."),
                  .kind = Kind::Integer,
                  .defaultValue = 1,
                  .minimum = 1,
                  .maximum = 10,
                  .suffix = u" px"_s,
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.cursorHeight"_s,
                  .title = QCoreApplication::translate("Muxora", "Height of the low block"),
                  .kind = Kind::Integer,
                  .defaultValue = 25,
                  .minimum = 1,
                  .maximum = 100,
                  .suffix = u" %"_s,
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.cursorBlinking"_s,
                  .title = QCoreApplication::translate("Muxora", "Let the cursor of the terminal blink"),
                  .defaultValue = false,
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.cursorBlinkStyle"_s,
                  .title = QCoreApplication::translate("Muxora", "How the cursor blinks"),
                  .description = QCoreApplication::translate("Muxora", "As fast as the system has it. All but the first stop after a while without input."),
                  .kind = Kind::Choice,
                  .defaultValue = u"blink"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "On and off"), u"blink"_s},
                              {QCoreApplication::translate("Muxora", "Fades"), u"smooth"_s},
                              {QCoreApplication::translate("Muxora", "Fades slowly"), u"phase"_s},
                              {QCoreApplication::translate("Muxora", "Shrinks and grows"), u"expand"_s}},
                  .perContent = true});
    settings.add({.category = colors,
                  .id = u"terminal.cursorMovement"_s,
                  .title = QCoreApplication::translate("Muxora", "How the cursor moves"),
                  .kind = Kind::Choice,
                  .defaultValue = u"jump"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "At once"), u"jump"_s},
                              {QCoreApplication::translate("Muxora", "Glides"), u"slide"_s},
                              {QCoreApplication::translate("Muxora", "Leaves a trail"), u"trail"_s}},
                  .perContent = true});
    TerminalBackgrounds::declareSettings(settings, colors);
    settings.add({.category = text,
                  .id = u"terminal.fontFamily"_s,
                  .title = QCoreApplication::translate("Muxora", "Terminal font"),
                  .description = QCoreApplication::translate("Muxora", "Font names, separated by commas. Missing characters come from the next one. Leave empty for the usual font."),
                  .kind = Kind::Text,
                  .defaultValue = QString(),
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.fontSize"_s,
                  .title = QCoreApplication::translate("Muxora", "Terminal font size"),
                  .kind = Kind::Real,
                  .defaultValue = TerminalPane::usualFontSize,
                  .minimum = 1,
                  .maximum = 128, // As Windows Terminal.
                  .decimals = 1,
                  .suffix = u" pt"_s,
                  .perContent = true});
    const QVector<SettingDefinition::Choice> weights{{QCoreApplication::translate("Muxora", "Thin"), u"thin"_s},
                                                     {QCoreApplication::translate("Muxora", "Extra light"), u"extralight"_s},
                                                     {QCoreApplication::translate("Muxora", "Light"), u"light"_s},
                                                     {QCoreApplication::translate("Muxora", "Regular"), u"normal"_s},
                                                     {QCoreApplication::translate("Muxora", "Medium"), u"medium"_s},
                                                     {QCoreApplication::translate("Muxora", "Semibold"), u"semibold"_s},
                                                     {QCoreApplication::translate("Muxora", "Bold"), u"bold"_s},
                                                     {QCoreApplication::translate("Muxora", "Extra bold"), u"extrabold"_s},
                                                     {QCoreApplication::translate("Muxora", "Black"), u"black"_s}};
    settings.add({.category = text,
                  .id = u"terminal.fontWeight"_s,
                  .title = QCoreApplication::translate("Muxora", "Weight of text"),
                  .description = QCoreApplication::translate("Muxora", "The font may lack some of them. The closest one is used then."),
                  .kind = Kind::Choice,
                  .defaultValue = u"normal"_s,
                  .choices = weights,
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.fontWeightBold"_s,
                  .title = QCoreApplication::translate("Muxora", "Weight of bold text"),
                  .kind = Kind::Choice,
                  .defaultValue = u"bold"_s,
                  .choices = weights,
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.lineHeight"_s,
                  .title = QCoreApplication::translate("Muxora", "Line height"),
                  .description = QCoreApplication::translate("Muxora", "How many times as high as the font has it."),
                  .kind = Kind::Real,
                  .defaultValue = 1,
                  .minimum = 1,
                  .maximum = 3,
                  .decimals = 2,
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.letterSpacing"_s,
                  .title = QCoreApplication::translate("Muxora", "Letter spacing"),
                  .description = QCoreApplication::translate("Muxora", "Added to the width of each character. There are no ligatures with it."),
                  .kind = Kind::Real,
                  .defaultValue = 0,
                  .minimum = -5,
                  .maximum = 20,
                  .decimals = 1,
                  .suffix = u" px"_s,
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.ligatures"_s,
                  .title = QCoreApplication::translate("Muxora", "Ligatures"),
                  .description = QCoreApplication::translate("Muxora", "Draws characters such as -> and != as one shape when the font has it."),
                  .defaultValue = false,
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.fontFeatures"_s,
                  .title = QCoreApplication::translate("Muxora", "Font features"),
                  .description = QCoreApplication::translate("Muxora", "OpenType features with their values, for example {\"ss01\": 1, \"calt\": 0}."),
                  .kind = Kind::Json,
                  .defaultValue = QJsonObject(),
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.antialiasingMode"_s,
                  .title = QCoreApplication::translate("Muxora", "Smoothing of terminal text"),
                  .kind = Kind::Choice,
                  .defaultValue = u"grayscale"_s,
                  .choices = {{QCoreApplication::translate("Muxora", "Grayscale"), u"grayscale"_s},
                              {u"ClearType"_s, u"cleartype"_s},
                              {QCoreApplication::translate("Muxora", "None"), u"aliased"_s}},
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.builtinGlyphs"_s,
                  .title = QCoreApplication::translate("Muxora", "Draw lines and blocks to fit"),
                  .description = QCoreApplication::translate("Muxora", "Lines, blocks and Powerline symbols fill their cells and join without gaps. Turned off, they come from the font."),
                  .defaultValue = true,
                  .perContent = true});
    settings.add({.category = text,
                  .id = u"terminal.textBlinking"_s,
                  .title = QCoreApplication::translate("Muxora", "Let text blink"),
                  .description = QCoreApplication::translate("Muxora", "Where programs want it."),
                  .defaultValue = true,
                  .perContent = true});
}

ColorScheme terminal_look::apply(const SettingsRegistry& settings, const QJsonObject& own, bool still, terminal_view::TerminalView& view)
{
    const auto setting = [&](QLatin1StringView name) { return settings.value("terminal."_L1 + name, own); };
    QFont font = adjusted(TerminalPane::usualFont(), setting("fontFamily"_L1).toString(), setting("fontSize"_L1).toDouble(),
                          setting("fontFeatures"_L1).toObject());
    font.setWeight(weight(setting("fontWeight"_L1).toString()));
    view.setFont(prepareFont(font));
    const double letterSpacing = setting("letterSpacing"_L1).toDouble();
    view.setGlyphOptions({.builtin = setting("builtinGlyphs"_L1).toBool(),
                          .ligatures = setting("ligatures"_L1).toBool() && letterSpacing == 0,
                          .antialiasing = antialiasing(setting("antialiasingMode"_L1).toString()),
                          .boldWeight = weight(setting("fontWeightBold"_L1).toString()),
                          .lineHeight = setting("lineHeight"_L1).toDouble(),
                          .letterSpacing = letterSpacing});
    view.setTextBlinking(setting("textBlinking"_L1).toBool());

    const QString withoutFocus = setting("cursorStyleInactive"_L1).toString();
    view.setCursorOptions({.style = cursorStyle(setting("cursorStyle"_L1).toString()),
                           .blinking = setting("cursorBlinking"_L1).toBool(),
                           .programsChoose = setting("programCursor"_L1).toBool(),
                           .withoutFocus = withoutFocus == u"same" ? std::nullopt : std::optional(cursorStyle(withoutFocus)),
                           .thickness = setting("cursorWidth"_L1).toInt(),
                           .lowBlockPercent = setting("cursorHeight"_L1).toInt(),
                           .blink = still ? terminal_view::CursorBlink::Blink : cursorBlink(setting("cursorBlinkStyle"_L1).toString()),
                           .motion = still ? terminal_view::CursorMotion::Jump : cursorMotion(setting("cursorMovement"_L1).toString())});

    const ColorScheme scheme = ColorScheme::find(setting("colorScheme"_L1).toString(), ColorScheme::read(setting("colorSchemes"_L1)));
    view.setSelectionColors(scheme.selectionBackground, scheme.selectionForeground);
    view.setMinimumContrast(setting("minimumContrast"_L1).toDouble());
    const bool boldIsBright = setting("boldBrightColors"_L1).toBool();
    view.terminal()->access([&](terminal_core::Terminal& terminal) {
        terminal.setColors(scheme.colors);
        terminal.setBoldIsBright(boldIsBright);
    });
    view.terminal()->notifyChanged();
    return scheme;
}

} // namespace muxora
