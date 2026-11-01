#include "main.h"

#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>

namespace {
std::string Read(const char* path) {
    std::ifstream file(path);
    std::ostringstream content;
    content << file.rdbuf();
    return content.str();
}

bool HasScope(const tml::ITokenizeLineResult& result, const std::string& line,
              const std::string& text, const std::string& scope, std::size_t occurrence = 0) {
    auto pos = line.find(text);
    while (occurrence-- && pos != std::string::npos) pos = line.find(text, pos + text.size());
    if (pos == std::string::npos) return false;
    for (const auto& token : result.tokens) {
        if (token.startIndex <= static_cast<int>(pos) && token.endIndex >= static_cast<int>(pos + text.size())) {
            for (const auto& name : token.scopes) if (name.find(scope) == 0) return true;
        }
    }
    return false;
}
}

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    auto raw = std::unique_ptr<tml::IRawGrammar>(tml::parseRawGrammar(Read(argv[1])));
    if (!raw) return 1;
    tml::DefaultOnigLib onig;
    tml::RegistryOptions options;
    options.onigLib = &onig;
    options.loadGrammar = [&](const std::string& scope) { return scope == "source.rust" ? raw.get() : nullptr; };
    tml::Registry registry(options);
    auto* grammar = registry.loadGrammar("source.rust");
    if (!grammar) return 1;
    bool ok = true;
    auto check = [&](const std::string& line, const std::string& text, const std::string& scope, std::size_t occurrence = 0) {
        auto result = grammar->tokenizeLine(line, nullptr);
        if (!HasScope(result, line, text, scope, occurrence)) {
            std::cerr << "Missing " << scope << " for '" << text << "' in " << line << '\n';
            ok = false;
        }
    };
    check(u8"fn 中文函数 () { let 变量 = 1; 中文函数 (); }", u8"中文函数", "entity.name.function.rust");
    check(u8"fn 中文函数 () { let 变量 = 1; 中文函数 (); }", u8"中文函数", "entity.name.function.rust", 1);
    check(u8"fn 中文函数 () { let 变量 = 1; 中文函数 (); }", u8"变量", "variable.other.rust");
    check(u8"let café = 42;", u8"café", "variable.other.rust");
    check("fn main () { main (); }", "main", "entity.name.function.rust");
    check("fn main () { main (); }", "main", "entity.name.function.rust", 1);
    check(u8"struct 坐标 { 值: i32 }", u8"坐标", "entity.name.type.struct.rust");
    check(u8"mod_path::中文函数 ();", u8"中文函数", "entity.name.function.rust");
    check("fn r#async () { r#async (); }", "r#async", "entity.name.function.rust");
    check("fn r#async () { r#async (); }", "r#async", "entity.name.function.rust", 1);
    check("fn main", "main", "entity.name.function.rust");
    check("if (true) {}", "if", "keyword.control.rust");
    check("let s = cr#\"hello \"world\" end\"#; let n = 1;", "world", "string.quoted.double.rust");
    check("let s = cr#\"hello \"world\" end\"#; let n = 1;", "let", "keyword.other.rust", 1);
    check("let s = c\"hello\";", "c", "string.quoted.double.rust");
    check("let s = r#\"hello \"world\" end\"#;", "world", "string.quoted.double.rust");
    const std::string first = "let s = cr##\"hello";
    auto firstResult = grammar->tokenizeLine(first, nullptr);
    const std::string second = "\"world\" still string\"##; let n = 1;";
    auto secondResult = grammar->tokenizeLine(second, firstResult.ruleStack);
    if (!HasScope(secondResult, second, "world", "string.quoted.double.rust") ||
        !HasScope(secondResult, second, "let", "keyword.other.rust")) {
        std::cerr << "Multiline raw C string scopes are incorrect\n";
        ok = false;
    }
    return ok ? 0 : 1;
}
