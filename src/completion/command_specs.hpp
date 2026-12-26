#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QStringView>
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

    [[nodiscard]] Completion complete(QStringView beforeCursor);
    void clear();

private:
    struct Spec;

    [[nodiscard]] const Spec* ensureLoaded(const QString& command);
    [[nodiscard]] std::shared_ptr<const Spec> loadCommand(const QString& command) const;

    QString directory_;
    QHash<QString, std::shared_ptr<const Spec>> specs_;
    QSet<QString> missing_;
};

} // namespace muxora
