#include "file_masks.hpp"

#include <QCoreApplication>
#include <QTimeZone>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

QRegularExpression wildcard(QStringView pattern)
{
    // As everywhere on Windows, "*.*" is all, and "*." what has no extension.
    if (pattern.isEmpty() || pattern == "*.*"_L1)
        pattern = u"*";
    if (pattern == "*."_L1)
        return QRegularExpression(u"\\A[^.]*\\z"_s);
    return QRegularExpression::fromWildcard(pattern, Qt::CaseInsensitive, QRegularExpression::NonPathWildcardConversion);
}

} // namespace

std::optional<FileMasks::Condition> FileMasks::parseCondition(const QRegularExpressionMatch& written)
{
    Condition condition{.less = written.captured(1) == u'<', .orEqual = !written.captured(2).isEmpty()};
    const QString value = written.captured(3).trimmed().toUpper();
    if (value == "TODAY"_L1 || value == "YESTERDAY"_L1) {
        condition.unit = value == "TODAY"_L1 ? u'T' : u'E';
        return condition;
    }
    if (condition.date = QDate::fromString(value.first(std::min(value.size(), qsizetype(10))), Qt::ISODate); condition.date.isValid()) {
        const QString time = value.sliced(10).trimmed();
        condition.time = time.isEmpty() ? QTime(0, 0) : QTime::fromString(time, Qt::ISODate);
        condition.unit = u'A';
        return condition.time.isValid() ? std::optional(condition) : std::nullopt;
    }
    static const QRegularExpression amount(u"\\A(\\d{1,9})([BKMGTYDHNS]?)\\z"_s);
    const auto match = amount.match(value);
    if (!match.hasMatch())
        return {};
    condition.amount = match.captured(1).toLongLong();
    const QString unit = match.captured(2);
    if (const qsizetype power = u"BKMGT"_s.indexOf(unit); power >= 0) // Also of none.
        condition.amount <<= 10 * power;
    else
        condition.unit = unit[0].unicode();
    return condition;
}

bool FileMasks::Condition::holds(const Item& item, const QDateTime& now) const
{
    qint64 actual = qint64(item.size);
    qint64 limit = amount;
    if (unit) {
        if (!item.modified)
            return false;
        actual = *item.modified;
        const auto at = [&](QDate day, QTime from) { return QDateTime(day, from, now.timeRepresentation()).toSecsSinceEpoch(); };
        switch (unit) {
        case u'A': limit = at(date, time); break;
        case u'T': limit = at(now.date(), {0, 0}); break;
        case u'E': limit = at(now.date().addDays(-1), {0, 0}); break;
        case u'Y': limit = now.addYears(-int(amount)).toSecsSinceEpoch(); break;
        case u'D': limit = now.addDays(-amount).toSecsSinceEpoch(); break;
        case u'H': limit = now.addSecs(-amount * 3600).toSecsSinceEpoch(); break;
        case u'N': limit = now.addSecs(-amount * 60).toSecsSinceEpoch(); break;
        case u'S': limit = now.addSecs(-amount).toSecsSinceEpoch(); break;
        default: Q_UNREACHABLE();
        }
    }
    return actual == limit ? orEqual : (actual < limit) == less;
}

bool FileMasks::Mask::matches(const Item& item, const QDateTime& now) const
{
    return name.matchView(item.name).hasMatch() && (!folder || folder->match(QString(u'/').append(item.folder)).hasMatch())
        && std::ranges::all_of(conditions, [&](const Condition& condition) { return condition.holds(item, now); });
}

std::optional<FileMasks> FileMasks::parse(const QString& text, QString* error)
{
    // What stands for a character of a name while the text is taken apart.
    constexpr char16_t kept[] = {u'\uE000', u'\uE001', u'\uE002'};
    QString rest = text;
    rest.replace(";;"_L1, QString(kept[0])).replace(",,"_L1, QString(kept[1])).replace("||"_L1, QString(kept[2]));

    const auto fail = [error](const QString& why) {
        *error = why;
        return std::nullopt;
    };
    FileMasks masks;
    const QStringList halves = rest.split(u'|');
    if (halves.size() > 2)
        return fail(QCoreApplication::translate("Muxora", "There can be only one “|”, before what is left out."));
    static const QRegularExpression separator(u"[;,]"_s);
    static const QRegularExpression condition(u"([<>])(=?)([^<>]*)"_s);
    for (qsizetype half = 0; half < halves.size(); ++half) {
        const QStringList parts = halves[half].split(separator);
        for (QString part : parts) {
            part = part.trimmed().replace(kept[0], u';').replace(kept[1], u',').replace(kept[2], u'|').replace(u'\\', u'/');
            if (part.isEmpty())
                continue;
            Mask mask;
            const qsizetype conditions = part.indexOf(QRegularExpression(u"[<>]"_s));
            if (conditions >= 0) {
                for (const auto& written : condition.globalMatch(part, conditions)) {
                    const auto parsed = parseCondition(written);
                    if (!parsed)
                        return fail(QCoreApplication::translate("Muxora", "“%1” is not a size as 10M, an age as 2D or a date as 2026-01-31.").arg(written.captured(3).trimmed()));
                    mask.conditions.push_back(*parsed);
                }
                part = part.first(conditions).trimmed();
            }
            const bool folders = part.endsWith(u'/');
            if (folders) {
                if (!mask.conditions.empty())
                    return fail(QCoreApplication::translate("Muxora", "Only files have a size and an age, not folders."));
                part.chop(1);
            }
            if (const qsizetype slash = part.lastIndexOf(u'/'); slash >= 0) {
                QString folder = part.first(slash);
                if (folder == u'.' || folder.startsWith("./"_L1))
                    folder.remove(0, 1);
                if (!folder.startsWith(u'*') && !folder.startsWith(u'/'))
                    folder.prepend(u'/');
                mask.folder = QRegularExpression::fromWildcard(folder, Qt::CaseInsensitive, QRegularExpression::NonPathWildcardConversion);
                part.remove(0, slash + 1);
            }
            mask.name = wildcard(part);
            if (!mask.name.isValid() || (mask.folder && !mask.folder->isValid()))
                return fail(QCoreApplication::translate("Muxora", "“%1” cannot be understood.").arg(part));
            (half == 0 ? masks.in_ : masks.out_)[folders].push_back(std::move(mask));
        }
    }
    return masks;
}

QString FileMasks::asExclude(const QString& text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return {};
    QString unescaped = trimmed;
    unescaped.replace("||"_L1, QString());
    return unescaped.contains(u'|') ? trimmed : u"| "_s + trimmed;
}

bool FileMasks::matches(const Item& item, const QDateTime& now) const
{
    const auto one = [&](const Mask& mask) { return mask.matches(item, now); };
    return (in_[item.isFolder].empty() || std::ranges::any_of(in_[item.isFolder], one)) && std::ranges::none_of(out_[item.isFolder], one);
}

bool FileMasks::excludes(const Item& item, const QDateTime& now) const
{
    return std::ranges::any_of(out_[item.isFolder], [&](const Mask& mask) { return mask.matches(item, now); });
}

} // namespace muxora
