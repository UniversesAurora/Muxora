#include "quick_placeholder.hpp"
#include "placeholder_content.hpp"
#include <window_system/window_manager.hpp>

#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>

namespace muxora {
using namespace window_system;
namespace {

class PlaceholderActions final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int revision MEMBER revision_ NOTIFY changed) // Of what keys() tells.
public:
    PlaceholderActions(WindowManager& windows, QObject* parent) : QObject(parent), windows_(windows)
    {
        connect(&windows, &WindowManager::commandsChanged, this, [this] {
            ++revision_;
            emit changed();
        });
    }
    Q_INVOKABLE void run(const QString& command) { windows_.execute(command); }
    Q_INVOKABLE QString keys(const QString& command) const
    {
        const auto* known = windows_.commands().find(command);
        return known && !known->bindings.isEmpty() ? known->bindings.first().sequence.toString(QKeySequence::NativeText) : QString();
    }

signals:
    void changed();

private:
    WindowManager& windows_;
    int revision_ = 0;
};

} // namespace

QQuickItem* createPage(QQmlEngine& engine, const QString& name, const QVariantMap& properties)
{
    QQmlComponent component(&engine);
    component.loadFromModule("Muxora.WorkspaceHost", name, QQmlComponent::PreferSynchronous);
    if (component.isError()) qWarning().noquote() << component.errorString();
    return qobject_cast<QQuickItem*>(component.createWithInitialProperties(properties));
}

QuickWorkspace::ContentFactory quickPlaceholderFactory(WindowManager& windows, QQmlEngine& engine)
{
    auto* actions = new PlaceholderActions(windows, &engine);
    return [&engine, actions](const TabOptions& options, PaneId) {
        return options.contentType == "notes" ? createPage(engine, "NotesPage", {{"notes", notesText()}, {"monoFont", notesFont()}})
                                              : createPage(engine, "WelcomePage", {{"actions", QVariant::fromValue<QObject*>(actions)}});
    };
}

} // namespace muxora

#include "quick_placeholder.moc"
