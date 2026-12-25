// SPDX-License-Identifier: MIT
#include <window_system/color_registry.hpp>

#include "color_expression.hpp"

#include <QCoreApplication>
#include <array>

namespace window_system {
QColor ResolvedColors::color(ColorId id) const
{
    const int index = id.index();
    return index >= 0 && index < colors_.size() ? colors_[index] : QColor{};
}

struct ColorRegistry::State {
    struct Entry {
        QString id;
        QString description;
        std::array<ColorExpression, 4> defaults; // In the order of ColorThemeType.
    };

    QVector<Entry> entries;
    QHash<QString, int> byId;
};

ColorRegistry::ColorRegistry() : state_(std::make_unique<State>()) {}
ColorRegistry::~ColorRegistry() = default;

ColorRegistry& ColorRegistry::instance()
{
    static ColorRegistry registry;
    return registry;
}

ColorId ColorRegistry::registerColor(QString id, const ColorDefaults& defaults, QString description)
{
    if (!isValidColorId(id) || state_->byId.contains(id)) return {};
    const auto light = ColorExpression::parse(defaults.light);
    const auto dark = ColorExpression::parse(defaults.dark);
    const auto hcDark = ColorExpression::parse(defaults.hcDark);
    const auto hcLight = ColorExpression::parse(defaults.hcLight);
    if (!light || !dark || !hcDark || !hcLight) return {};

    const int index = int(state_->entries.size());
    state_->byId.insert(id, index);
    state_->entries.append(State::Entry{std::move(id), std::move(description),
                                        {std::move(*light), std::move(*dark), std::move(*hcDark), std::move(*hcLight)}});
    return ColorId(index);
}

ColorId ColorRegistry::find(QStringView id) const
{
    const int index = state_->byId.value(id, -1);
    return index >= 0 ? ColorId(index) : ColorId{};
}

QString ColorRegistry::idOf(ColorId color) const
{
    const int index = color.index();
    return index >= 0 && index < state_->entries.size() ? state_->entries[index].id : QString{};
}

int ColorRegistry::count() const noexcept
{
    return int(state_->entries.size());
}

ResolvedColors ColorRegistry::resolve(ColorThemeType type,
                                      const QHash<QString, QColor>& explicitColors,
                                      QStringList& diagnostics) const
{
    enum class VisitState : quint8 { Unvisited, Visiting, Resolved };
    struct SlotState {
        VisitState visit = VisitState::Unvisited;
        bool inCycle = false;
    };

    const int total = int(state_->entries.size());
    const auto slot = std::size_t(type);
    const QColor transparent(0, 0, 0, 0);

    QVector<QColor> values(total);
    QVector<SlotState> states(total);
    QVector<int> stack;

    const auto resolveIndex = [&](auto&& self, int index) -> QColor {
        if (states[index].visit == VisitState::Resolved) return values[index];
        if (states[index].visit == VisitState::Visiting) {
            const qsizetype cycleStart = stack.indexOf(index);
            QStringList chain;
            bool anyNew = false;
            for (qsizetype i = cycleStart; i < stack.size(); ++i) {
                if (!states[stack[i]].inCycle) anyNew = true;
                states[stack[i]].inCycle = true;
                chain.append(state_->entries[stack[i]].id);
            }
            chain.append(state_->entries[index].id);
            if (anyNew) {
                diagnostics.append(QCoreApplication::translate("WindowSystem", "Circular color reference: %1")
                                       .arg(chain.join(QStringLiteral(" -> "))));
            }
            return transparent;
        }

        const auto& entry = state_->entries[index];
        if (const auto explicitIt = explicitColors.find(entry.id); explicitIt != explicitColors.cend()) {
            values[index] = toEightBitColor(*explicitIt);
            states[index].visit = VisitState::Resolved;
            return values[index];
        }

        states[index].visit = VisitState::Visiting;
        stack.append(index);
        QColor resolved = entry.defaults[slot].evaluate([&](QStringView targetId) -> QColor {
            const int targetIndex = state_->byId.value(targetId, -1);
            if (targetIndex < 0) {
                diagnostics.append(QCoreApplication::translate("WindowSystem", "Color %1 references unknown color %2")
                                       .arg(entry.id, targetId.toString()));
                return transparent;
            }
            return self(self, targetIndex);
        });
        stack.removeLast();

        if (states[index].inCycle) resolved = transparent;
        values[index] = resolved;
        states[index].visit = VisitState::Resolved;
        return resolved;
    };

    for (int i = 0; i < total; ++i) resolveIndex(resolveIndex, i);
    return ResolvedColors(type, std::move(values));
}

} // namespace window_system
