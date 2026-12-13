#include "completion_filter.h"

#include <algorithm>
#include <limits>

namespace {
bool Separator(wxUniChar c) {
    return c == '_' || c == '-' || c == '.' || c == ':' || c == '/' || c == '\\' ||
           c == ' ' || c == '\t' || c == '<' || c == '>' || c == '"';
}
bool Boundary(const wxString& text, const wxString& low, std::size_t pos) {
    if (pos == 0 || Separator(text[pos]) || Separator(text[pos - 1])) return true;
    return text[pos] != low[pos] && text[pos - 1] == low[pos - 1];
}

std::optional<int> Score(const wxString& query, const wxString& candidate, bool wordStartOnly) {
    if (query.empty()) return 0;
    if (query.length() > candidate.length()) return {};
    const wxString qlow = query.Lower(), low = candidate.Lower();
    // Fall back to a linear matcher for unusually long input or candidates.
    if (query.length() > 128 || candidate.length() > 512) {
        std::size_t i = 0;
        int score = 0;
        for (std::size_t j = 0; j < low.length() && i < qlow.length(); ++j) {
            if (qlow[i] != low[j] || (i == 0 && wordStartOnly && !Boundary(candidate, low, j))) continue;
            score += 10 + (Boundary(candidate, low, j) ? 5 : 0);
            ++i;
        }
        if (i != qlow.length()) return {};
        if (low.StartsWith(qlow)) score += 30;
        if (low == qlow) score += 40;
        if (candidate.StartsWith(query)) score += 4;
        score -= static_cast<int>(candidate.length() - query.length());
        return score;
    }
    const int invalid = std::numeric_limits<int>::min() / 2;
    std::vector<int> prev(candidate.length(), invalid), next(candidate.length(), invalid);
    for (std::size_t j = 0; j < candidate.length(); ++j) {
        if (qlow[0] != low[j]) continue;
        const bool boundary = Boundary(candidate, low, j);
        if (wordStartOnly && !boundary) continue;
        prev[j] = 10 + (boundary ? 12 : 0) + (j == 0 ? 20 : 0) + (query[0] == candidate[j] ? 2 : 0) - static_cast<int>(j);
    }
    for (std::size_t i = 1; i < query.length(); ++i) {
        int best = invalid;
        for (std::size_t j = 0; j < candidate.length(); ++j) {
            next[j] = invalid;
            if (j > 0 && prev[j - 1] != invalid) best = std::max(best, prev[j - 1] + static_cast<int>(j - 1));
            if (qlow[i] != low[j] || best == invalid) continue;
            const int base = 10 + (Boundary(candidate, low, j) ? 5 : 0) + (query[i] == candidate[j] ? 2 : 0);
            next[j] = best - static_cast<int>(j) + 1 + base;
            if (j > 0 && prev[j - 1] != invalid) next[j] = std::max(next[j], prev[j - 1] + base + 8);
        }
        prev.swap(next);
    }
    const int score = *std::max_element(prev.begin(), prev.end());
    if (score == invalid) return {};
    int result = score;
    if (low.StartsWith(qlow)) result += 30;
    if (low == qlow) result += 40;
    if (candidate.StartsWith(query)) result += 4;
    result -= static_cast<int>(candidate.length() - query.length());
    return result;
}
}

std::optional<int> CompletionMatchScore(const wxString& input, const wxString& candidate,
                                        CompletionFilterOptions options) {
    auto best = Score(input, candidate, options.wordStartOnly);
    if (options.allowTypos && input.length() >= 3 && input.length() <= 128) {
        // Try adjacent transpositions away from the first letter, with a penalty.
        const std::size_t limit = std::min<std::size_t>(input.length() - 1, 7);
        for (std::size_t i = 1; i < limit; ++i) {
            wxString swapped = input;
            const wxUniChar a = swapped[i], b = swapped[i + 1];
            if (a == b) continue;
            swapped[i] = b; swapped[i + 1] = a;
            auto score = Score(swapped, candidate, options.wordStartOnly);
            if (score && (!best || *score - 10 > *best)) best = *score - 10;
        }
    }
    return best;
}

std::vector<std::size_t> RankCompletions(const std::vector<lsp::CompletionItem>& items,
    const std::string& originalDocument, std::size_t originalCaret,
    const std::string& currentDocument, std::size_t currentCaret, std::size_t fallbackStart,
    CompletionFilterOptions options) {
    if (originalCaret > originalDocument.size() || currentCaret > currentDocument.size() || fallbackStart > currentCaret) return {};
    const auto originalPosition = lsp::PositionFromOffset(originalDocument, originalCaret);
    if (!originalPosition) return {};
    if (items.size() > 2000) options.allowTypos = false;
    const auto newline = originalCaret == 0 ? std::string::npos : originalDocument.find_last_of("\r\n", originalCaret - 1);
    const std::size_t lineStart = newline == std::string::npos ? 0 : newline + 1;
    const auto lineEnd = originalDocument.find_first_of("\r\n", originalCaret);
    const std::string_view line(originalDocument.data() + lineStart,
        (lineEnd == std::string::npos ? originalDocument.size() : lineEnd) - lineStart);
    const auto mismatch = std::mismatch(originalDocument.begin(), originalDocument.end(), currentDocument.begin(), currentDocument.end());
    const std::size_t shared = static_cast<std::size_t>(mismatch.first - originalDocument.begin());
    struct Match { std::size_t index; int score; wxString sort, label; };
    std::vector<Match> matches;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        std::size_t start = fallbackStart;
        if (item.textEdit) {
            const auto& range = item.textEdit->range;
            if (range.start.line != originalPosition->line || range.end.line != originalPosition->line) continue;
            const auto lineA = lsp::OffsetFromPosition(line, {0, range.start.character});
            const auto lineB = lsp::OffsetFromPosition(line, {0, range.end.character});
            if (!lineA || !lineB) continue;
            const std::size_t a = lineStart + *lineA, b = lineStart + *lineB;
            if (a > originalCaret || b < originalCaret || a > b || a > shared || a > currentCaret) continue;
            start = a;
        }
        wxString prefix = wxString::FromUTF8(currentDocument.data() + start, currentCaret - start);
        while (!prefix.empty() && (prefix[0] == ' ' || prefix[0] == '\t')) prefix.Remove(0, 1);
        const auto& filter = item.filterText.empty() ? item.label : item.filterText;
        const wxString candidate = wxString::FromUTF8(filter.data(), filter.size());
        auto score = CompletionMatchScore(prefix, candidate, options);
        if (!score) continue;
        if (!prefix.StartsWith(wxS("_"))) {
            wxString trimmed = candidate;
            trimmed.Trim(false);
            if (!trimmed.empty() && (trimmed[0] == '<' || trimmed[0] == '"' || trimmed[0] == '/')) trimmed.Remove(0, 1);
            if (trimmed.StartsWith(wxS("__"))) *score -= 200;
            else if (trimmed.StartsWith(wxS("_"))) *score -= 100;
        }
        if (prefix.empty() && item.kind == 9) *score -= 10;
        if (item.kind == 15 && item.label == "include <header>") *score += 1;
        const auto& sort = (prefix.empty() || item.sortText.empty()) ? filter : item.sortText;
        matches.push_back({i, *score, wxString::FromUTF8(sort.data(), sort.size()).Lower(),
                           wxString::FromUTF8(item.label.data(), item.label.size())});
    }
    std::stable_sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.sort != b.sort) return a.sort < b.sort;
        return a.label < b.label;
    });
    std::vector<std::size_t> result;
    result.reserve(matches.size());
    for (const auto& match : matches) result.push_back(match.index);
    return result;
}
