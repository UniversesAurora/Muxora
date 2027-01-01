#pragma once

class QProcess;

namespace muxora {

// Starts it detached as if the user had opened it from the desktop: with their
// environment, and outside of the job of this program. AI programs put what
// they start into a job, and all of it ends with them.
[[nodiscard]] bool startFromDesktop(QProcess& program);

} // namespace muxora
