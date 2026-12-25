#include "fuzzy_match.hpp"

#include <QChar>
#include <QString>
#include <algorithm>
#include <array>
#include <vector>

namespace muxora {

namespace {

constexpr int hitScore = 10;
constexpr int consecutiveBonus = 18;
constexpr int stringStartBonus = 20;
constexpr int wordStartBonus = 15;
constexpr int camelBonus = 10;
constexpr int wordOrderBonus = 10;
constexpr int gapOpenCost = 2;
constexpr int gapCharCost = 1;
constexpr qsizetype maxLeadingPenalty = 30;
constexpr int impossibleScore = -1'000'000'000;
constexpr qsizetype longestFuzzyWord = 64;

bool isHan(QChar ch) noexcept
{
    return ch.unicode() >= 0x2e80 && ch.script() == QChar::Script_Han;
}

int boundaryBonus(QStringView original, QStringView folded, qsizetype index) noexcept
{
    if (index == 0)
        return stringStartBonus;
    const QChar prev = folded[index - 1];
    const QChar curr = folded[index];
    // Chinese has no spaces between words, so Han boundaries act as word starts.
    if (!prev.isLetterOrNumber() || isHan(curr) || isHan(prev))
        return wordStartBonus;
    const QChar origPrev = original[index - 1];
    const QChar origCurr = original[index];
    if ((origPrev.isLower() && origCurr.isUpper()) || (origPrev.isNumber() && origCurr.isLetter()))
        return camelBonus;
    return 0;
}

struct WordPlacement {
    int score = 0;
    qsizetype first = 0;
    qsizetype last = 0;
};

struct Row {
    int last = impossibleScore;
    qsizetype lastFirst = 0;
    int bestGap = impossibleScore;
    qsizetype bestGapPos = 0;
    qsizetype bestGapFirst = 0;
};

std::optional<WordPlacement> scoreWord(QStringView original,
                                       QStringView folded,
                                       QStringView word,
                                       std::vector<qsizetype>* hits)
{
    const qsizetype m = word.size();
    const qsizetype n = folded.size();
    if (m > n)
        return std::nullopt;

    if (m > longestFuzzyWord) { // Pasted, not abbreviated: to be found as it is.
        const qsizetype start = folded.indexOf(word);
        if (start < 0)
            return std::nullopt;
        for (qsizetype i = 0; hits && i < m; ++i)
            hits->push_back(start + i);
        const int score = int(m) * hitScore + int(m - 1) * consecutiveBonus + boundaryBonus(original, folded, start)
            - int(std::min(start, maxLeadingPenalty));
        return WordPlacement{score, start, start + m - 1};
    }

    qsizetype scan = 0;
    for (const QChar qch : word) {
        scan = folded.indexOf(qch, scan) + 1;
        if (scan == 0)
            return std::nullopt;
    }

    std::array<Row, longestFuzzyWord> rows{};

    std::vector<qsizetype> back;
    if (hits)
        back.resize(size_t((m - 1) * n));

    int bestEndScore = impossibleScore;
    qsizetype bestEndPos = 0;
    qsizetype bestFirstPos = 0;

    for (qsizetype k = 0; k < n; ++k) {
        const QChar ch = folded[k];
        // Descending j keeps rows[j - 1] at its state before index k.
        for (qsizetype j = m - 1; j >= 0; --j) {
            int here = impossibleScore;
            qsizetype hereFirst = 0;
            if (ch == word[j]) {
                const int bonus = boundaryBonus(original, folded, k);
                if (j == 0) {
                    here = hitScore + bonus - int(std::min(k, maxLeadingPenalty));
                    hereFirst = k;
                } else if (rows[j - 1].bestGap > impossibleScore) {
                    const Row& prev = rows[j - 1];
                    const int runScore = prev.last > impossibleScore
                        ? prev.last + hitScore + consecutiveBonus + bonus
                        : impossibleScore;
                    const int gapScore = prev.bestGap + hitScore + bonus - gapOpenCost - gapCharCost * int(k - 1);
                    qsizetype from = prev.bestGapPos;
                    if (prev.last > impossibleScore && runScore >= gapScore) {
                        here = runScore;
                        hereFirst = prev.lastFirst;
                        from = k - 1;
                    } else {
                        here = gapScore;
                        hereFirst = prev.bestGapFirst;
                    }
                    if (hits)
                        back[size_t(k * (m - 1) + (j - 1))] = from;
                }
            }
            Row& row = rows[j];
            row.last = here;
            row.lastFirst = hereFirst;
            if (here > impossibleScore) {
                if (const int gapCandidate = here + gapCharCost * int(k); gapCandidate > row.bestGap) {
                    row.bestGap = gapCandidate;
                    row.bestGapPos = k;
                    row.bestGapFirst = hereFirst;
                }
                if (j == m - 1 && here > bestEndScore) {
                    bestEndScore = here;
                    bestEndPos = k;
                    bestFirstPos = hereFirst;
                }
            }
        }
    }

    if (hits) {
        const size_t base = hits->size();
        hits->resize(base + size_t(m));
        qsizetype pos = bestEndPos;
        for (qsizetype j = m - 1; j >= 0; --j) {
            (*hits)[base + size_t(j)] = pos;
            if (j > 0)
                pos = back[size_t(pos * (m - 1) + (j - 1))];
        }
    }
    return WordPlacement{bestEndScore, bestFirstPos, bestEndPos};
}

std::optional<int> matchWords(QStringView text,
                              QStringView folded,
                              std::span<const QStringView> foldedWords,
                              std::vector<qsizetype>* hits)
{
    Q_ASSERT(folded.size() == text.size()); // Qt folds each character to one.
    int total = 0;
    qsizetype previousLast = -1;
    for (size_t i = 0; i < foldedWords.size(); ++i) {
        const auto placed = scoreWord(text, folded, foldedWords[i], hits);
        if (!placed)
            return std::nullopt;
        total += placed->score;
        if (i > 0 && placed->first > previousLast)
            total += wordOrderBonus;
        previousLast = placed->last;
    }
    return total;
}

} // namespace

QVarLengthArray<QStringView, 8> splitFuzzyWords(QStringView text)
{
    QVarLengthArray<QStringView, 8> words;
    qsizetype i = 0;
    const qsizetype n = text.size();
    while (i < n) {
        while (i < n && text[i].isSpace())
            ++i;
        const qsizetype start = i;
        while (i < n && !text[i].isSpace())
            ++i;
        if (i > start)
            words.push_back(text.sliced(start, i - start));
    }
    return words;
}

std::optional<int> fuzzyScore(QStringView text, QStringView folded, std::span<const QStringView> foldedWords)
{
    return matchWords(text, folded, foldedWords, nullptr);
}

std::optional<FuzzyMatch> fuzzyMatch(QStringView text, QStringView query)
{
    const QString foldedQuery = query.toString().toCaseFolded();
    const auto words = splitFuzzyWords(foldedQuery);
    std::vector<qsizetype> hits;
    const auto score = matchWords(text, text.toString().toCaseFolded(), {words.constData(), size_t(words.size())}, &hits);
    if (!score)
        return std::nullopt;

    std::sort(hits.begin(), hits.end());
    hits.erase(std::unique(hits.begin(), hits.end()), hits.end());
    FuzzyMatch result{*score, {}};
    for (const qsizetype hit : hits) {
        if (!result.ranges.isEmpty() && result.ranges.back().start + result.ranges.back().length == hit)
            ++result.ranges.back().length;
        else
            result.ranges.append({hit, 1});
    }
    return result;
}

} // namespace muxora
