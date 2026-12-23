#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

namespace muxora {

class SystemProbe;

// The lines that make a shell report its directory, and where its prompt and
// commands start and end. They go into the file the shell reads when it
// starts, and only when the user agrees; marks around them let them be taken
// out again. In other terminals they do nothing.
class ShellIntegration final : public QObject {
    Q_OBJECT

public:
    // Null for a program that is not a shell with such a file.
    [[nodiscard]] static std::unique_ptr<ShellIntegration> create(const QString& commandLine, const SystemProbe& system);

    // Called on this thread, with an error for the user to read or without.
    // Not at all once this is destroyed.
    using Done = std::function<void(const QString& error)>;
    // Finds and reads the file, for which it may have to ask the shell.
    void load(Done done);

    // The following need load() to have succeeded.
    [[nodiscard]] const QString& file() const { return file_; }
    [[nodiscard]] QString lines() const;
    [[nodiscard]] bool installed() const;
    void install(Done done) { save(with(text_, lines_), std::move(done)); }
    void remove(Done done) { save(without(text_), std::move(done)); }

    // Whether the marks are both there, once and in order, or neither is. Else
    // nobody can tell which lines are whose.
    [[nodiscard]] static bool intact(const QByteArray& text);
    // The text of an intact file with these lines, in place of those it had,
    // and without them. Everything else stays byte for byte.
    [[nodiscard]] static QByteArray with(const QByteArray& text, const QByteArray& lines);
    [[nodiscard]] static QByteArray without(const QByteArray& text);

private:
    enum class Shell { PowerShell, GitBash, Wsl };
    ShellIntegration(Shell shell, QStringList command);

    void save(const QByteArray& text, Done done);
    void readFile(const Done& done);
    // What is in the file; empty when it is not there.
    [[nodiscard]] QByteArray contents(QString* error) const;
    void checkMarks(const Done& done);
    // Runs the shell with other arguments and gives it the input.
    void ask(const QStringList& arguments, const QByteArray& input,
             std::function<void(const QByteArray& output, const QString& error)> answered);

    Shell shell_;
    QString program_;
    QStringList target_; // The arguments that choose a distribution and user of WSL.
    QString file_;
    QByteArray text_;
    QByteArray lines_;
};

} // namespace muxora
