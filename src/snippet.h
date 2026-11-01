#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

struct Snippet {
    struct Field { int number; std::size_t start, end; bool optionalVariadic = false; };
    std::string text;
    std::vector<Field> fields;
};

// Expand LSP snippet placeholders. Function completions may contain a single
// clangd placeholder for the fixed argument and the variadic ellipsis.
Snippet ExpandSnippet(std::string_view text, bool splitVariadicArguments = false);
