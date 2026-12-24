#include "quick_placeholder.hpp"
#include "placeholder_content.hpp"
#include <window_system/interface_appearance.hpp>
#include <window_system/ui_scale.hpp>
#include <window_system/window_manager.hpp>

#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <memory>

namespace muxora {
using namespace window_system;
namespace {

class PlaceholderActions final : public QObject {
    Q_OBJECT
public:
    PlaceholderActions(WindowManager& windows, QObject* parent) : QObject(parent), windows_(windows) {}
    Q_INVOKABLE void run(const QString& command) { windows_.execute(command); }

private:
    WindowManager& windows_;
};

QVariantMap texts(const QString& kind)
{
    if (kind == "notes") return {{"notes", notesText()}};
    QVariantList actions;
    for (const auto& [label, command] : welcomeActions()) actions.append(QVariantMap{{"label", label}, {"command", command}});
    return {{"subtitle", welcomeSubtitle()}, {"description", welcomeDescription()}, {"tip", welcomeTip()}, {"actions", actions}};
}

// Colors and fonts follow the interface appearance.
QVariantMap style(const WindowManager& windows)
{
    const auto theme = windows.interfaceTheme();
    const auto* controller = InterfaceAppearanceController::applicationInstance();
    const double scale = interfaceScale();
    auto body = controller ? controller->font() : QGuiApplication::font();
    auto title = body; title.setPointSizeF(26 * scale); title.setBold(true);
    auto subtitle = body; subtitle.setPointSizeF(13 * scale);
    const QVariantMap colors{{"text", theme.text}, {"mutedText", theme.mutedText}, {"border", theme.border}, {"surface", theme.surface},
        {"raisedSurface", theme.raisedSurface}, {"buttonHover", theme.buttonHover}, {"accent", theme.accent},
        {"accentText", theme.checkedIndicatorText}, {"danger", theme.danger},
        {"good", QColor(0x34, 0xa8, 0x53)}, {"busy", QColor(0xe0, 0x9f, 0x1f)},
        {"selection", theme.selection}, {"selectionText", theme.selectionText}};
    return {{"colors", colors}, {"bodyFont", body}, {"titleFont", title}, {"subtitleFont", subtitle},
        {"monoFont", notesFont()}, {"scale", scale}};
}

std::shared_ptr<QQmlComponent> loadComponent(QQmlEngine& engine, const QString& name)
{
    auto component = std::make_shared<QQmlComponent>(&engine);
    component->loadFromModule("Muxora.WorkspaceHost", name, QQmlComponent::PreferSynchronous);
    if (component->isError()) qWarning().noquote() << component->errorString();
    return component;
}

// An item from the component with the current style and the given
// properties; it follows later appearance changes.
QQuickItem* createStyled(QQmlComponent& component, WindowManager& windows, QVariantMap properties)
{
    auto styled = style(windows);
    for (auto it = properties.cbegin(); it != properties.cend(); ++it) styled.insert(it.key(), it.value());
    auto* object = component.createWithInitialProperties(styled);
    auto* item = qobject_cast<QQuickItem*>(object);
    if (!item) { delete object; return nullptr; }
    if (auto* controller = InterfaceAppearanceController::applicationInstance())
        QObject::connect(controller, &InterfaceAppearanceController::appearanceChanged, item, [item, &windows] {
            const auto restyled = style(windows);
            for (auto it = restyled.cbegin(); it != restyled.cend(); ++it) item->setProperty(qPrintable(it.key()), it.value());
        });
    return item;
}

} // namespace

QQuickItem* createPage(QQmlEngine& engine, const QString& name, const QVariantMap& properties)
{
    return qobject_cast<QQuickItem*>(loadComponent(engine, name)->createWithInitialProperties(properties));
}

QQuickItem* createStyledPage(QQmlEngine& engine, WindowManager& windows, const QString& name, const QVariantMap& properties)
{
    return createStyled(*loadComponent(engine, name), windows, properties);
}

QuickWorkspace::ContentFactory quickPlaceholderFactory(WindowManager& windows, QQmlEngine& engine)
{
    auto page = loadComponent(engine, QStringLiteral("PlaceholderPage"));
    auto* actions = new PlaceholderActions(windows, &engine);
    return [&windows, page, actions](const TabOptions& options, PaneId) {
        return createStyled(*page, windows, {{"kind", options.contentType}, {"texts", texts(options.contentType)},
            {"actions", QVariant::fromValue<QObject*>(actions)}});
    };
}

} // namespace muxora

#include "quick_placeholder.moc"
