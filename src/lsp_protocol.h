#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lsp {
struct Position {
    std::uint32_t line = 0;
    std::uint32_t character = 0; // UTF-16 code units
};

struct Range { Position start; Position end; };
struct TextEdit { Range range; std::string text; };

struct CompletionItem {
    std::string label;
    std::string detail;
    std::string filterText;
    std::string sortText;
    std::string insertText;
    int kind = 0;
    bool snippet = false;
    std::optional<TextEdit> textEdit;
    std::vector<TextEdit> additionalTextEdits;
    std::vector<std::string> commitCharacters;
};

// Offsets are UTF-8 byte offsets in the document. Invalid UTF-8 or positions
// inside a code point / surrogate pair have no corresponding position.
std::optional<Position> PositionFromOffset(std::string_view text, std::size_t offset);
std::optional<std::size_t> OffsetFromPosition(std::string_view text, Position position);

std::string InitializeRequest(std::uint64_t id);
std::string InitializedNotification();
std::string OpenNotification(std::string_view uri, std::string_view language,
                             std::string_view text, int version);
std::string ChangeNotification(std::string_view uri, std::string_view text, int version);
std::string CloseNotification(std::string_view uri);
enum class CompletionTriggerKind { Invoked = 1, TriggerCharacter = 2, Incomplete = 3 };
std::string CompletionRequest(std::uint64_t id, std::string_view uri, Position position,
                              CompletionTriggerKind kind = CompletionTriggerKind::Invoked,
                              std::string_view trigger = {});
std::string CancelNotification(std::uint64_t id);

// Returns false for malformed/error responses or if id doesn't match. An
// empty result is valid. A list's isIncomplete flag is returned separately.
bool ParseCompletionResponse(std::string_view json, std::uint64_t id,
                             std::vector<CompletionItem>& items, bool& incomplete);
} // namespace lsp
