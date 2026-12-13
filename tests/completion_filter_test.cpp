#include "../src/completion_filter.h"
#include <rapidjson/document.h>
#include <wx/init.h>
#include <cstdio>
#include <cstdlib>

static void Check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}
static lsp::CompletionItem Item(const char* label, const char* sort = "") {
    lsp::CompletionItem item; item.label = label; item.sortText = sort; return item;
}
int main() {
    wxInitializer wx; Check(wx.IsOk(), "wx initialization");
    Check(CompletionMatchScore("c", "Console").has_value(), "prefix match");
    Check(CompletionMatchScore("c", "WebContext").has_value(), "camel case word boundary");
    Check(!CompletionMatchScore("c", "description"), "reject weak first match");
    Check(CompletionMatchScore("c", "description", {false, true}).has_value(), "optional weak first match");
    Check(CompletionMatchScore("retrun", "return").has_value(), "adjacent typo");
    Check(!CompletionMatchScore("retrun", "return", {true, false}), "typo setting disabled");
    Check(CompletionMatchScore(wxString('a', 150), wxString('a', 600)).has_value(), "long candidates remain matchable");
    Check(*CompletionMatchScore("ret", "return") > *CompletionMatchScore("ret", "recursive_timed_mutex"), "prefix outranks scattered match");
    std::vector<lsp::CompletionItem> items{Item("recursive_timed_mutex", "000"), Item("return", "999"), Item("co_return", "001")};
    auto ranked = RankCompletions(items, "ret", 3, "ret", 3, 0);
    Check(!ranked.empty() && items[ranked[0]].label == "return", "match quality outranks sortText");
    items = {Item("string_view_literals", "000"), Item("string_view", "001"), Item("stringbuf", "002"), Item("string", "999"), Item("to_string", "003")};
    ranked = RankCompletions(items, "strin", 5, "strin", 5, 0);
    Check(ranked.size() == 5 && items[ranked[0]].label == "string" && items[ranked[1]].label == "stringbuf" &&
          items[ranked[2]].label == "string_view" && items[ranked[4]].label == "to_string",
          "shorter exact-prefix candidates outrank longer prefix and non-prefix matches");
    items = {Item("include \"header\"", "include \"header\""), Item("include <header>", "include <header>")};
    items[0].kind = 15; items[0].filterText = "include";
    items[1].kind = 15; items[1].filterText = "include";
    ranked = RankCompletions(items, "#include", 8, "#include", 8, 1);
    Check(ranked.size() == 2 && items[ranked[0]].label == "include <header>", "angle-bracket include outranks quoted include");
    items = {Item("__clang_cuda_cmath.h>", "000"), Item("_mingw.h>", "001"), Item("literals", "002"), Item("abort", "999"), Item("iostream>", "998")};
    items[2].kind = 9;
    ranked = RankCompletions(items, "std::", 5, "std::", 5, 5);
    Check(ranked.size() == 5 && items[ranked[0]].label == "abort" && items[ranked[1]].label == "iostream>" &&
          items[ranked[2]].label == "literals" && items[ranked[3]].label == "_mingw.h>" &&
          items[ranked[4]].label == "__clang_cuda_cmath.h>",
          "demote compiler-internal underscore items and namespaces on empty prefix");
    items = {Item("cout"), Item("std::cout"), Item("unrelated")};
    items[0].textEdit = lsp::TextEdit{{{0,5},{0,8}}, "cout"};
    items[1].textEdit = lsp::TextEdit{{{0,0},{0,8}}, "std::cout"};
    items[2].textEdit = lsp::TextEdit{{{0,9},{0,9}}, "unrelated"};
    ranked = RankCompletions(items, "std::cou", 8, "std::cout", 9, 5);
    Check(ranked.size() == 2, "item-specific edit ranges and stale-prefix filtering");
    ranked = RankCompletions(items, "std::cou", 8, "bad::cout", 9, 5);
    Check(ranked.empty(), "do not reuse ranges after changes before the edit");
    items = {Item("cout")};
    items[0].textEdit = lsp::TextEdit{{{0,2},{0,5}}, "cout"};
    ranked = RankCompletions(items, u8"中 cou", 7, u8"中 cou", 7, 4);
    Check(ranked.size() == 1, "UTF-16 positions in edit ranges");
    const auto json = lsp::CompletionRequest(1, "file:///test.cpp", {0, 3}, lsp::CompletionTriggerKind::TriggerCharacter, ".");
    rapidjson::Document doc; doc.Parse(json.c_str());
    Check(!doc.HasParseError() && doc["params"]["context"]["triggerKind"].GetInt() == 2 &&
          std::string(doc["params"]["context"]["triggerCharacter"].GetString()) == ".", "LSP trigger context");
    std::puts("PASS: completion ranking, ranges and trigger context");
}
