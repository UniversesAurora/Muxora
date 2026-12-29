#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <functional>
#include <memory>

namespace muxora {

// Subcommands, options and argument metadata of common CLI programs, read one
// command at a time on first use.
class CommandSpecs {
public:
    enum class CandidateKind {
        Subcommand,
        Option,
        Value,
    };

    struct Candidate {
        QString text;
        QString description;
        CandidateKind kind = CandidateKind::Subcommand;

        friend bool operator==(const Candidate&, const Candidate&) = default;
    };

    struct Completion {
        QString prefix;
        qsizetype replaceStart = 0;
        QList<Candidate> candidates;
        bool files = false;
        bool folders = false;
        QList<QStringList> commands;

        [[nodiscard]] bool isEmpty() const noexcept
        {
            return candidates.isEmpty() && !files && !folders && commands.isEmpty();
        }

        friend bool operator==(const Completion&, const Completion&) = default;
    };

    explicit CommandSpecs(QString directory = QStringLiteral(":/muxora/command_specs"));
    ~CommandSpecs();

    [[nodiscard]] const QString& directory() const noexcept { return directory_; }

    // Synchronous completion (loads missing spec files on demand).
    [[nodiscard]] Completion complete(QStringView beforeCursor);

    // Non-blocking completion using only already-loaded specs. If a needed spec
    // is not yet loaded, stores its command name in `missingCommand` and returns empty.
    struct Spec;
    using LoadedSpec = std::shared_ptr<const Spec>;
    [[nodiscard]] Completion completeLoaded(QStringView beforeCursor, QString* missingCommand = nullptr) const;
    // Thread-safe: reads and parses one spec file for background loading.
    [[nodiscard]] static LoadedSpec loadSpecFile(const QString& directory, const QString& command);
    void installLoaded(const QString& command, LoadedSpec spec);

    void clear();

private:
    [[nodiscard]] const Spec* ensureLoaded(const QString& command);
    [[nodiscard]] Completion completeWith(
        QStringView beforeCursor, const std::function<const Spec*(const QString&)>& resolve) const;

    QString directory_;
    QHash<QString, LoadedSpec> specs_;
    QSet<QString> missing_;
};

} // namespace muxora
