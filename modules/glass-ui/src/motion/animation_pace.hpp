// SPDX-License-Identifier: MIT
#pragma once

namespace glass_ui {

// Qt Quick moves all animations on with the frames it draws. Where none are
// drawn, they would stop halfway: what fades in stays out of sight. With
// `timer` they go by a timer until it is turned off again.
void paceAnimationsByTimer(bool timer);

} // namespace glass_ui
