#pragma once

#include "lsp_protocol.h"
#include <wx/string.h>
#include <optional>
#include <string>
#include <vector>

struct CompletionFilterOptions {
    bool wordStartOnly = true;
    bool allowTypos = true;
};

// The score is absent when the input does not match. Higher scores are better.
std::optional<int> CompletionMatchScore(const wxString& input, const wxString& candidate,
                                        CompletionFilterOptions options = {});

// Ranges in items refer to originalDocument. The unchanged portion before
// the edit range is checked before the range is reused for an edited document.
std::vector<std::size_t> RankCompletions(const std::vector<lsp::CompletionItem>& items,
    const std::string& originalDocument, std::size_t originalCaret,
    const std::string& currentDocument, std::size_t currentCaret, std::size_t fallbackStart,
    CompletionFilterOptions options = {});
