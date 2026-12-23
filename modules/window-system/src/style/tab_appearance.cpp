// SPDX-License-Identifier: MIT
#include "tab_appearance_p.hpp"
#include "../window_manager_p.hpp"
#include <algorithm>

namespace window_system {

TabAppearance WindowManager::tabAppearance() const { return d->appearance; }

std::optional<TabColorPreset> WindowManager::tabColorPreset(const QString& id) const
{
    if (id.isEmpty()) return {};
    const auto it = std::find_if(d->appearance.colors.cbegin(), d->appearance.colors.cend(),
        [&id](const TabColorPreset& preset) { return preset.id == id; });
    return it == d->appearance.colors.cend() ? std::optional<TabColorPreset>{} : *it;
}

} // namespace window_system
