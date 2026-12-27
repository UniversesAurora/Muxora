#pragma once

#include <QDateTime>
#include <QRegularExpression>
#include <QString>
#include <optional>
#include <vector>

namespace muxora {

// Which files are meant, in the way WinSCP writes it: "*.log; *.tmp" for
// several, after "|" those that are not, "build/" for folders only, "src/*.cpp"
// for a path, and "*.iso >1G" or ">=2026-01-01", "<2D" and ">today" for size
// and age. A ";", "," or "|" of a name is written twice.
class FileMasks {
public:
    struct Item {
        QString name;
        QString folder; // That it is in, below where the masks are for, with "/".
        bool isFolder = false;
        quint64 size = 0;
        std::optional<qint64> modified; // Seconds since 1970, UTC.
    };

    // Nothing, with an error for the user, when it cannot be understood.
    [[nodiscard]] static std::optional<FileMasks> parse(const QString& text, QString* error);
    // Treats a plain list like "*.tmp; .git/" as exclusions ("| *.tmp; .git/")
    // while keeping an explicit "|" expression as written.
    [[nodiscard]] static QString asExclude(const QString& text);

    // Whether any is about folders, or about files.
    [[nodiscard]] bool namesAny(bool folders) const { return !in_[folders].empty() || !out_[folders].empty(); }
    [[nodiscard]] bool includesAny(bool folders) const { return !in_[folders].empty(); }
    // All are meant of a kind that no mask is about.
    [[nodiscard]] bool matches(const Item& item, const QDateTime& now = QDateTime::currentDateTime()) const;
    // Whether an explicit exclusion mask after "|" rejects `item`.
    [[nodiscard]] bool excludes(const Item& item, const QDateTime& now = QDateTime::currentDateTime()) const;

private:
    struct Condition {
        bool less = false;
        bool orEqual = false;
        char16_t unit = 0; // Of time; none: a size.
        qint64 amount = 0;
        QDate date; // Instead of an amount.
        QTime time;

        [[nodiscard]] bool holds(const Item& item, const QDateTime& now) const;
    };
    struct Mask {
        QRegularExpression name;
        std::optional<QRegularExpression> folder;
        std::vector<Condition> conditions;

        [[nodiscard]] bool matches(const Item& item, const QDateTime& now) const;
    };

    static std::optional<Condition> parseCondition(const QRegularExpressionMatch& written);

    std::vector<Mask> in_[2], out_[2]; // For files and for folders.
};

} // namespace muxora
