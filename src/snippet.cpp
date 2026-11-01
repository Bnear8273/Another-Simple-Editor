#include "snippet.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace {
// Parse the placeholder forms produced by clangd, including escaped characters,
// defaults and choices. Unknown variables expand to their default (if present).
void ParseSnippetPart(std::string_view s, size_t& pos, Snippet& result, char terminator = 0) {
    while (pos < s.size()) {
        char c = s[pos++];
        if (terminator && c == terminator) return;
        if (c == '\\' && pos < s.size()) { result.text += s[pos++]; continue; }
        if (c != '$' || pos == s.size()) { result.text += c; continue; }
        if (s[pos] >= '0' && s[pos] <= '9') {
            int n = 0; while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') n = n * 10 + s[pos++] - '0';
            result.fields.push_back({n, result.text.size(), result.text.size()}); continue;
        }
        if (s[pos] != '{') { result.text += '$'; continue; }
        ++pos; int n = 0; bool numbered = false;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') { numbered = true; n = n * 10 + s[pos++] - '0'; }
        if (!numbered) while (pos < s.size() && ((s[pos] >= 'A' && s[pos] <= 'Z') || (s[pos] >= 'a' && s[pos] <= 'z') || s[pos] == '_' || (s[pos] >= '0' && s[pos] <= '9'))) ++pos;
        const size_t start = result.text.size();
        if (pos < s.size() && s[pos] == ':') { ++pos; ParseSnippetPart(s, pos, result, '}'); }
        else if (pos < s.size() && s[pos] == '|') {
            ++pos; bool first = true;
            while (pos < s.size()) {
                if (s[pos] == '\\' && pos + 1 < s.size()) { ++pos; if (first) result.text += s[pos]; ++pos; }
                else if (s[pos] == ',' && first) { first = false; ++pos; }
                else if (s[pos] == '|' && pos + 1 < s.size() && s[pos + 1] == '}') { pos += 2; break; }
                else { if (first) result.text += s[pos]; ++pos; }
            }
        } else if (pos < s.size() && s[pos] == '}') ++pos;
        if (numbered) result.fields.push_back({n, start, result.text.size()});
    }
}

// Only split the special variadic form ending in ", ...". Commas nested in
// template arguments, function pointers or brackets are not separators.
std::optional<std::pair<std::size_t, std::size_t>> VariadicSplit(const Snippet& snippet, const Snippet::Field& field) {
    const auto& text = snippet.text;
    std::size_t end = field.end;
    while (end > field.start && (text[end - 1] == ' ' || text[end - 1] == '\t')) --end;
    if (end < field.start + 3 || text.compare(end - 3, 3, "...") != 0) return {};
    const std::size_t dots = end - 3;
    std::size_t commaEnd = dots;
    while (commaEnd > field.start && (text[commaEnd - 1] == ' ' || text[commaEnd - 1] == '\t')) --commaEnd;
    if (commaEnd <= field.start || text[commaEnd - 1] != ',') return {};
    const std::size_t comma = commaEnd - 1;
    std::vector<char> stack;
    char quote = 0;
    bool escaped = false;
    for (std::size_t i = field.start; i < comma; ++i) {
        const char c = text[i];
        if (quote) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == quote) quote = 0;
        } else if (c == '\'' || c == '"') quote = c;
        else if (c == '(' || c == '[' || c == '{' || c == '<') stack.push_back(c);
        else if (c == ')' || c == ']' || c == '}' || c == '>') {
            const char open = c == ')' ? '(' : c == ']' ? '[' : c == '}' ? '{' : '<';
            if (stack.empty() || stack.back() != open) return {};
            stack.pop_back();
        }
    }
    if (quote || !stack.empty()) return {};
    std::size_t firstEnd = comma;
    while (firstEnd > field.start && (text[firstEnd - 1] == ' ' || text[firstEnd - 1] == '\t')) --firstEnd;
    if (firstEnd == field.start) return {};
    for (const auto& other : snippet.fields) {
        if (&other != &field && other.start >= field.start && other.end <= field.end) return {};
    }
    return std::pair<std::size_t, std::size_t>{firstEnd, dots};
}
} // namespace

Snippet ExpandSnippet(std::string_view text, bool splitVariadicArguments) {
    Snippet result; std::size_t pos = 0; ParseSnippetPart(text, pos, result);
    std::stable_sort(result.fields.begin(), result.fields.end(), [](const auto& a, const auto& b) {
        return (a.number == 0 ? 0x7fffffff : a.number) < (b.number == 0 ? 0x7fffffff : b.number);
    });
    if (splitVariadicArguments) {
        std::vector<Snippet::Field> fields;
        for (const auto& field : result.fields) {
            auto split = field.number == 0 ? std::nullopt : VariadicSplit(result, field);
            if (!split) fields.push_back(field);
            else {
                fields.push_back({field.number, field.start, split->first});
                fields.push_back({field.number, split->second, field.end, true});
            }
        }
        result.fields = std::move(fields);
    }
    if (!result.fields.empty() && std::none_of(result.fields.begin(), result.fields.end(),
        [](const auto& field) { return field.number == 0; }))
        result.fields.push_back({0, result.text.size(), result.text.size()});
    return result;
}
