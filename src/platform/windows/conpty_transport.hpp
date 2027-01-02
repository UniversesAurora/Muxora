#pragma once

#include "terminal/terminal_transport.hpp"

#include <QProcessEnvironment>
#include <memory>

namespace muxora {

// What to run in a terminal on this computer.
struct LocalProgram {
    QString commandLine;
    QString workingDirectory; // Empty for the one of this application.
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
};

// A program in a pseudo console. All of them share a few threads.
class ConptyTransport final : public TerminalTransport {
public:
    // Returns null and fills error when the program cannot be started.
    [[nodiscard]] static std::unique_ptr<ConptyTransport> start(const LocalProgram& program,
                                                                const terminal_core::Size& size, Callbacks callbacks,
                                                                QString* error);
    ~ConptyTransport() override;

    [[nodiscard]] Protocol protocol() const override { return Protocol::Local; }
    [[nodiscard]] bool throughConsole() const override { return true; }

    bool write(QByteArrayView bytes) override;
    void resize(const terminal_core::Size& size) override;
    void clear() override;
    // Ends the program and everything else in its console. Programs with
    // windows of their own that were started from it go on.
    void close() override;

    [[nodiscard]] qint64 processId() const;
    // Console programs only.
    [[nodiscard]] QStringList runningPrograms() const override;

private:
    class Console;
    explicit ConptyTransport(std::shared_ptr<Console> console);

    std::shared_ptr<Console> console_;
};

} // namespace muxora
