#pragma once

#include <QList>
#include <QStringView>
#include <QVarLengthArray>
#include <optional>
#include <span>

namespace muxora {

struct FuzzyRange {
    qsizetype start = 0;
    qsizetype length = 0;

    friend bool operator==(const FuzzyRange&, const FuzzyRange&) = default;
};

struct FuzzyMatch {
    int score = 0;
    QList<FuzzyRange> ranges;

    friend bool operator==(const FuzzyMatch&, const FuzzyMatch&) = default;
};

[[nodiscard]] QVarLengthArray<QStringView, 8> splitFuzzyWords(QStringView text);

// Every space-separated word in `query` must appear in `text` with its
// characters in order, ignoring case.
[[nodiscard]] std::optional<FuzzyMatch> fuzzyMatch(QStringView text, QStringView query);
// For many texts: `folded` is text.toCaseFolded(), kept by the caller.
[[nodiscard]] std::optional<int> fuzzyScore(QStringView text, QStringView folded,
                                            std::span<const QStringView> foldedWords);

} // namespace muxora
