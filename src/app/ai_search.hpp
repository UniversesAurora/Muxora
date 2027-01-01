#pragma once

#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace muxora {

// Those that have the most of the words, in their order. AI programs guess at
// names, and something close tells them more than nothing.
template <typename Item>
struct AiMatches {
    QList<Item> items;
    bool all = true; // They have every word.
};

[[nodiscard]] inline QStringList searchWords(const QString& query)
{
    static const QRegularExpression separator(QStringLiteral("[\\s.]+"));
    return query.split(separator, Qt::SkipEmptyParts);
}

template <typename Item, typename TextOf>
[[nodiscard]] AiMatches<Item> bestMatches(const QList<Item>& items, const QStringList& words, TextOf textOf)
{
    AiMatches<Item> best;
    qsizetype most = 1;
    for (const Item& item : items) {
        const QString text = textOf(item);
        const qsizetype found = std::ranges::count_if(words, [&](const QString& word) { return text.contains(word, Qt::CaseInsensitive); });
        if (found < most)
            continue;
        if (found > most)
            best.items.clear();
        most = found;
        best.items << item;
    }
    best.all = best.items.isEmpty() || most == words.size();
    return best;
}

inline const QString notAllWords = QStringLiteral("None has all of these words. These have the most of them.");

} // namespace muxora
