#include "line_diff.hpp"

#include <QStringList>

#include <algorithm>
#include <vector>

using namespace Qt::StringLiterals;

namespace muxora {
namespace {

struct Entry {
    QChar mark; // ' ', '-' or '+'.
    QString line;
};

QStringList linesOf(const QString& text)
{
    QStringList lines = QString(text).remove(u'\r').split(u'\n');
    if (lines.last().isEmpty())
        lines.removeLast();
    return lines;
}

std::vector<Entry> compare(const QStringList& before, const QStringList& after)
{
    // How many lines are the same from here to the end of both.
    const auto width = size_t(after.size()) + 1;
    std::vector<int> same((size_t(before.size()) + 1) * width);
    for (qsizetype i = before.size() - 1; i >= 0; --i) {
        for (qsizetype j = after.size() - 1; j >= 0; --j) {
            same[size_t(i) * width + size_t(j)] = before[i] == after[j]
                ? same[size_t(i + 1) * width + size_t(j + 1)] + 1
                : std::max(same[size_t(i + 1) * width + size_t(j)], same[size_t(i) * width + size_t(j + 1)]);
        }
    }
    std::vector<Entry> result;
    qsizetype i = 0, j = 0;
    while (i < before.size() || j < after.size()) {
        if (i < before.size() && j < after.size() && before[i] == after[j]) {
            result.push_back({u' ', before[i++]});
            ++j;
        } else if (j == after.size()
                   || (i < before.size() && same[size_t(i + 1) * width + size_t(j)] >= same[size_t(i) * width + size_t(j + 1)])) {
            result.push_back({u'-', before[i++]});
        } else {
            result.push_back({u'+', after[j++]});
        }
    }
    return result;
}

} // namespace

QString lineDiff(const QString& before, const QString& after)
{
    constexpr size_t around = 3;
    const auto entries = compare(linesOf(before), linesOf(after));
    std::vector<bool> shown(entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].mark != u' ')
            std::fill(shown.begin() + (std::max(i, around) - around), shown.begin() + std::min(i + around + 1, entries.size()), true);
    }
    QStringList result;
    int old = 1, now = 1; // Numbers of the lines.
    for (size_t i = 0; i < entries.size(); ++i) {
        if (shown[i] && (i == 0 || !shown[i - 1])) {
            int oldCount = 0, nowCount = 0;
            for (size_t j = i; j < entries.size() && shown[j]; ++j) {
                oldCount += entries[j].mark != u'+';
                nowCount += entries[j].mark != u'-';
            }
            result << u"@@ -%1,%2 +%3,%4 @@"_s.arg(old).arg(oldCount).arg(now).arg(nowCount);
        }
        if (shown[i])
            result << entries[i].mark + entries[i].line;
        old += entries[i].mark != u'+';
        now += entries[i].mark != u'-';
    }
    return result.join(u'\n');
}

} // namespace muxora
