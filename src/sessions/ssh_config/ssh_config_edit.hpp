#pragma once

#include "ssh/ssh_config_document.hpp"
#include <QByteArrayList>
#include <variant>

namespace muxora::ssh {

struct Location {
    QString file;
    qsizetype block = -1;
    qsizetype line = -1;
    bool operator==(const Location&) const = default;
};

struct Analysis {
    Location source, target;
    bool shadowed = false;
    QByteArray value;
    QList<Location> definitions, conditions;
};

Analysis analyze(const Documents& docs, const QString& alias, const QByteArray& keyword);

struct Option {
    QByteArray keyword;
    QList<QByteArray> values; // One SSH right-hand side per directive, including any quotes.
};
// What the blocks of the host itself say, as SetOption and RemoveOption change
// it. Not what comes from patterns such as "Host *".
QList<Option> ownOptions(const Documents& docs, const QString& alias);

// Whether both ssh and Muxora take it for the name of one host. A user or a
// port in it would be theirs.
[[nodiscard]] bool isAlias(const QString& alias);

struct SetOption { QString alias; Option option; };
struct RemoveOption { QString alias; QByteArray keyword; };
struct AddHost { QString alias; QList<Option> options; QString file = {}; qsizetype position = -1; };
enum class Scope { Ask, One, All };
struct RenameHost { QString from, to; Scope scope = Scope::Ask; qsizetype occurrence = 0; };
struct RemoveHost { QString alias; qsizetype occurrence = 0; };
struct SplitAlias { QString alias; qsizetype occurrence = 0; };
struct MoveBlockBefore { QString alias; Location before; qsizetype occurrence = 0; };
struct InsertInclude { QString path; };
struct RemoveMuxoraInclude { QString path = QStringLiteral("muxora/config"); };
using Operation = std::variant<SetOption, RemoveOption, AddHost, RenameHost, RemoveHost,
                               SplitAlias, MoveBlockBefore, InsertInclude, RemoveMuxoraInclude>;

enum class Issue { None, Missing, InvalidAlias, Duplicate, Protected, NeedsMove, GlobalValue,
                   ChooseScope, Unreadable, InvalidValue, Unreached };
struct Plan {
    Issue issue = Issue::None;
    qsizetype failed = -1; // The operation with the issue. Alternatives go before it, or replace it.
    QString file;
    QMap<QString, QByteArray> changes;
    QList<Location> conditions, occurrences;
    QStringList shared;
    QList<Operation> alternatives;
    QList<QByteArray> previous; // Values touched, in operation order, for optimistic writes.
};

bool protectedFile(const Documents& docs, const QString& file, const QStringList& patterns);
// First protected file that defines `alias`, or empty when all of its blocks can be written.
[[nodiscard]] QString protectedHost(const Documents& docs, const QString& alias, const QStringList& patterns);
Plan plan(Documents docs, const QList<Operation>& operations, const QStringList& protectedFiles = {});

} // namespace muxora::ssh
