#include "../src/snippet.h"
#include <cstdlib>
#include <iostream>
#include <string_view>

void Check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
std::string Field(const Snippet& snippet, std::size_t index) {
    const auto& field = snippet.fields.at(index);
    return snippet.text.substr(field.start, field.end - field.start);
}
int main() {
    auto printf = ExpandSnippet("printf(${1:const char *__restrict  _Nonnull format, ...})", true);
    Check(printf.text == "printf(const char *__restrict  _Nonnull format, ...)", "preserve clangd insertion text");
    Check(printf.fields.size() == 3, "separate variadic arguments and final stop");
    Check(Field(printf, 0) == "const char *__restrict  _Nonnull format", "first argument selected alone");
    Check(Field(printf, 1) == "..." && printf.fields[1].optionalVariadic, "variadic argument selected alone");
    Check(printf.fields[2].number == 0 && printf.fields[2].start == printf.text.size(), "implicit final stop after parenthesis");
    auto normal = ExpandSnippet("foo(${1:int a}, ${2:int b})", true);
    Check(normal.fields.size() == 3 && Field(normal, 0) == "int a" && Field(normal, 1) == "int b", "separate normal arguments");
    auto explicitFinal = ExpandSnippet("foo(${1:a})$0", true);
    Check(explicitFinal.fields.size() == 2 && explicitFinal.fields.back().start == explicitFinal.text.size(), "do not duplicate explicit final stop");
    auto nonFunction = ExpandSnippet("${1:format, ...}", false);
    Check(nonFunction.fields.size() == 2 && Field(nonFunction, 0) == "format, ...", "preserve non-function snippet grouping");
    auto templates = ExpandSnippet("f(${1:std::pair<int, int> p, ...})", true);
    Check(templates.fields.size() == 3 && Field(templates, 0) == "std::pair<int, int> p" && Field(templates, 1) == "...", "ignore commas in template types");
    auto pointer = ExpandSnippet("f(${1:void (*cb)(int, ...)})", true);
    Check(pointer.fields.size() == 2 && Field(pointer, 0) == "void (*cb)(int, ...)", "do not split function pointer types");
    auto nested = ExpandSnippet("f(${1:hello ${2:inner}, ...})", true);
    Check(nested.fields.size() == 3, "preserve nested placeholder groups");
    auto unicode = ExpandSnippet(u8"f(${1:名字, ...})", true);
    Check(Field(unicode, 0) == u8"名字" && Field(unicode, 1) == "...", "byte positions for Unicode");
    std::cout << "PASS: function argument placeholders\n";
}
