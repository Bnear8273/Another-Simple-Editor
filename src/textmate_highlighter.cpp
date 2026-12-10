#include "textmate_highlighter.h"

#include <wx/file.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/stdpaths.h>
#include <wx/stc/stc.h>

#include "main.h"
#include "parseRawTheme.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {
wxString ReadUtf8File(const wxString& path) {
    wxFile file(path);
    wxString contents;
    if (!file.IsOpened() || !file.ReadAll(&contents, wxConvUTF8)) return {};
    return contents;
}

wxString AssetRoot() {
    const wxString executableDir = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
    const wxArrayString candidates = {
        executableDir + wxS("/assets"),
        wxStandardPaths::Get().GetResourcesDir() + wxS("/assets"),
        executableDir + wxS("/../share/another-simple-editor/assets")
    };
    for (const auto& candidate : candidates) {
        if (wxFileExists(candidate + wxS("/themes/2026-dark-combined.json")))
            return candidate;
    }
    return candidates[0];
}

}

namespace {
struct PreparedTheme {
    tml::DefaultOnigLib onig;
    std::map<std::string, std::unique_ptr<tml::IRawGrammar>> rawGrammars;
    std::unique_ptr<tml::IRawTheme> theme;
    std::unique_ptr<tml::Registry> registry;
    std::map<std::string, tml::Grammar*> grammars;
    std::vector<std::string> colors;
};

struct PreloadCache {
    std::mutex mutex;
    std::map<std::string, std::shared_ptr<PreparedTheme>> ready;
    std::set<std::string> loading;
    std::set<std::string> failed;
    std::vector<std::thread> workers;

    ~PreloadCache() {
        for (auto& worker : workers) {
            if (worker.joinable()) worker.join();
        }
    }
};

PreloadCache& Cache() {
    // Intentionally leaked: a theme build may still be running at shutdown and
    // joining it would block the application exit.
    static PreloadCache* cache = new PreloadCache();
    return *cache;
}

std::string ThemeKey(const wxString& themeFile) {
    return themeFile.ToStdString(wxConvUTF8);
}

std::shared_ptr<PreparedTheme> FindPrepared(const wxString& themeFile) {
    auto& cache = Cache();
    std::lock_guard<std::mutex> lock(cache.mutex);
    const auto found = cache.ready.find(ThemeKey(themeFile));
    return found == cache.ready.end() ? nullptr : found->second;
}

void WarmGrammar(tml::Grammar* grammar, const std::vector<std::string>& lines) {
    tml::StackNodeArena arena;
    struct ArenaScope {
        tml::StackNodeArena& arena;
        tml::StackNodeArena* previous;
        ~ArenaScope() {
            tml::tmlSetActiveArena(previous);
            arena.clear();
        }
    } scope{arena, tml::tmlGetActiveArena()};
    tml::tmlSetActiveArena(&arena);
    tml::StateStack* state = nullptr;
    for (const auto& line : lines) {
        state = grammar->tokenizeLine2(line, state).ruleStack;
    }
}

std::shared_ptr<PreparedTheme> BuildPrepared(const wxString& themeFile) {
    const wxString root = AssetRoot();
    auto prepared = std::make_shared<PreparedTheme>();
    const wxString themeText = ReadUtf8File(root + wxS("/themes/") + themeFile);
    prepared->theme.reset(tml::parseRawTheme(themeText.ToStdString(wxConvUTF8)));
    if (!prepared->theme) throw std::runtime_error("Cannot load TextMate theme");

    const std::map<std::string, wxString> files = {
        {"source.c", wxS("c.tmLanguage.json")},
        {"source.rust", wxS("rust.tmLanguage.json")},
        {"source.cpp", wxS("cpp.tmLanguage.json")},
        {"source.cpp.embedded.macro", wxS("cpp.embedded.macro.tmLanguage.json")},
        {"source.c.platform", wxS("platform.tmLanguage.json")}
    };
    tml::RegistryOptions options;
    options.onigLib = &prepared->onig;
    options.theme = prepared->theme.get();
    PreparedTheme* preparedPtr = prepared.get();
    options.loadGrammar = [preparedPtr, root, files](const std::string& scope) -> tml::IRawGrammar* {
        const auto file = files.find(scope);
        if (file == files.end()) return nullptr;
        auto& grammar = preparedPtr->rawGrammars[scope];
        if (!grammar) {
            const wxString data = ReadUtf8File(root + wxS("/grammars/") + file->second);
            grammar.reset(tml::parseRawGrammar(data.ToStdString(wxConvUTF8)));
        }
        return grammar.get();
    };
    prepared->registry = std::make_unique<tml::Registry>(options);
    // Prepare each language independently so an unavailable or invalid
    // grammar only activates that language's built-in lexer.
    auto prepareGrammar = [&](const char* scope, const std::vector<std::string>& lines) {
        try {
            auto* grammar = prepared->registry->loadGrammar(scope);
            if (!grammar) return;
            WarmGrammar(grammar, lines);
            prepared->grammars.emplace(scope, grammar);
        } catch (...) {
            // The language falls back to its built-in lexer in SetLanguage.
        }
    };
    prepareGrammar("source.c", {
        "#include <stdio.h>",
        "int main(void) {",
        "    int value = 42; // sample",
        "    printf(\"value: %d\\n\", value);",
        "    return 0;",
        "}"
    });
    prepareGrammar("source.cpp", {
        "#include <iostream>",
        "int main() {",
        "    int a, b; // sample",
        "    std::cin >> a >> b;",
        "    std::cout << a + b << std::endl;",
        "    return 0;",
        "}"
    });
    prepareGrammar("source.rust", {
        "use std::io;",
        "fn main() {",
        "    let value: i32 = 42; // sample",
        "    println!(\"value: {}\", value);",
        "}"
    });
    prepared->colors = prepared->registry->getColorMap();
    return prepared;
}
}

void TextMateHighlighter::Preload(const wxString& themeFile) {
    if (themeFile.empty()) return;
    auto& cache = Cache();
    const std::string key = ThemeKey(themeFile);
    std::lock_guard<std::mutex> lock(cache.mutex);
    if (cache.ready.count(key) || cache.loading.count(key) || cache.failed.count(key)) return;
    cache.loading.insert(key);
    cache.workers.emplace_back([key, themeFile]() {
        std::shared_ptr<PreparedTheme> prepared;
        try {
            prepared = BuildPrepared(themeFile);
        } catch (...) {
        }
        auto& cache = Cache();
        std::lock_guard<std::mutex> workerLock(cache.mutex);
        cache.loading.erase(key);
        if (prepared) cache.ready.emplace(key, std::move(prepared));
        else cache.failed.insert(key);
    });
}

bool TextMateHighlighter::IsThemeReady(const wxString& themeFile) {
    return static_cast<bool>(FindPrepared(themeFile));
}

bool TextMateHighlighter::IsThemeFailed(const wxString& themeFile) {
    auto& cache = Cache();
    std::lock_guard<std::mutex> lock(cache.mutex);
    return cache.failed.count(ThemeKey(themeFile)) != 0;
}

struct TextMateHighlighter::Impl {
    wxStyledTextCtrl* editor;
    std::shared_ptr<PreparedTheme> prepared;
    tml::Grammar* grammar = nullptr;
    tml::StackNodeArena arena;
    std::vector<tml::StateStackImpl*> lineStates;
    std::vector<std::string> colors;
    std::map<unsigned, int> styles;
    std::map<int, TokenContext> styleContexts;

    explicit Impl(wxStyledTextCtrl* control) : editor(control) {}
    ~Impl() { Reset(); }

    void ResetDocument() {
        lineStates.clear();
        arena.clear();
        grammar = nullptr;
        styles.clear();
        styleContexts.clear();
    }

    void Reset() {
        ResetDocument();
        prepared.reset();
        colors.clear();
    }

    int StyleFor(unsigned metadata) {
        const unsigned key = metadata & (tml::EncodedTokenDataConsts::FOREGROUND_MASK |
                                          tml::EncodedTokenDataConsts::FONT_STYLE_MASK |
                                          tml::EncodedTokenDataConsts::TOKEN_TYPE_MASK);
        const auto found = styles.find(key);
        if (found != styles.end()) return found->second;
        int style = static_cast<int>(styles.size());
        if (style >= wxSTC_STYLE_DEFAULT) style += wxSTC_STYLE_LASTPREDEFINED - wxSTC_STYLE_DEFAULT + 1;
        if (style > 255) return wxSTC_STYLE_DEFAULT;
        const int foreground = tml::EncodedTokenAttributesHelper::getForeground(metadata);
        if (foreground > 0 && foreground < static_cast<int>(colors.size())) {
            const wxColour color(wxString::FromUTF8(colors[foreground]));
            if (color.IsOk()) editor->StyleSetForeground(style, color);
        }
        const int fontStyle = tml::EncodedTokenAttributesHelper::getFontStyle(metadata);
        editor->StyleSetItalic(style, (fontStyle & 1) != 0);
        editor->StyleSetBold(style, (fontStyle & 2) != 0);
        editor->StyleSetUnderline(style, (fontStyle & 4) != 0);
        styles.emplace(key, style);
        const auto type = tml::EncodedTokenAttributesHelper::getTokenType(metadata);
        styleContexts[style] = type == tml::StandardTokenType::Comment ? TokenContext::Comment :
            type == tml::StandardTokenType::String ? TokenContext::String : TokenContext::Code;
        return style;
    }
};

TextMateHighlighter::TextMateHighlighter(wxStyledTextCtrl* editor)
    : impl_(std::make_unique<Impl>(editor)) {}
TextMateHighlighter::~TextMateHighlighter() = default;

bool TextMateHighlighter::SetLanguage(SyntaxLanguage language,
                                      const wxString& themeFile, bool dark) {
    impl_->ResetDocument();
    impl_->editor->ClearDocumentStyle();
    if (language == SyntaxLanguage::PlainText) {
        impl_->editor->SetLexer(wxSTC_LEX_NULL);
        // The null lexer may use style 0 for newly inserted text.
        impl_->editor->StyleSetForeground(0, impl_->editor->StyleGetForeground(wxSTC_STYLE_DEFAULT));
        impl_->editor->StyleSetBold(0, impl_->editor->StyleGetBold(wxSTC_STYLE_DEFAULT));
        impl_->editor->StyleSetItalic(0, impl_->editor->StyleGetItalic(wxSTC_STYLE_DEFAULT));
        impl_->editor->StyleSetUnderline(0, impl_->editor->StyleGetUnderline(wxSTC_STYLE_DEFAULT));
        impl_->editor->StartStyling(0);
        impl_->editor->SetStyling(impl_->editor->GetLength(), wxSTC_STYLE_DEFAULT);
        return true;
    }

#ifdef __WXMSW__
    // Building the TextMate registry inside the editor is not reliable on
    // Windows: the theme can end up without a usable colour table, which leaves
    // every token black. Use the built-in lexers there instead.
    std::shared_ptr<PreparedTheme> prepared;
#else
    auto prepared = FindPrepared(themeFile);
    if (!prepared && !IsThemeFailed(themeFile)) {
        Preload(themeFile);
        prepared = FindPrepared(themeFile);
    }
#endif
    const char* scope = language == SyntaxLanguage::C ? "source.c" :
                        language == SyntaxLanguage::Cpp ? "source.cpp" : "source.rust";
    if (prepared && prepared->grammars.count(scope) && prepared->grammars.at(scope)) {
        impl_->prepared = std::move(prepared);
        impl_->grammar = impl_->prepared->grammars.at(scope);
        impl_->colors = impl_->prepared->colors;
        impl_->editor->SetLexer(wxSTC_LEX_CONTAINER);
        impl_->editor->Colourise(0, -1);
        return true;
    }

    if (language == SyntaxLanguage::Rust) {
        impl_->editor->SetLexer(wxSTC_LEX_RUST);
        impl_->editor->SetKeyWords(0, wxS(
            "as async await break const continue crate dyn else enum extern false fn for "
            "if impl in let loop match mod move mut pub ref return self Self static struct "
            "super trait true type unsafe use where while abstract become box do final macro "
            "override priv try typeof unsized virtual yield"));
        const wxColour keyword = dark ? wxColour(255, 123, 114) : wxColour(175, 45, 40);
        const wxColour comment = dark ? wxColour(139, 148, 158) : wxColour(95, 105, 115);
        const wxColour string = dark ? wxColour(165, 214, 255) : wxColour(0, 95, 145);
        impl_->editor->StyleSetForeground(wxSTC_RUST_WORD, keyword);
        for (int style : {wxSTC_RUST_COMMENTBLOCK, wxSTC_RUST_COMMENTLINE,
                          wxSTC_RUST_COMMENTBLOCKDOC, wxSTC_RUST_COMMENTLINEDOC})
            impl_->editor->StyleSetForeground(style, comment);
        for (int style : {wxSTC_RUST_STRING, wxSTC_RUST_STRINGR, wxSTC_RUST_CHARACTER,
                          wxSTC_RUST_BYTESTRING, wxSTC_RUST_BYTESTRINGR, wxSTC_RUST_BYTECHARACTER})
            impl_->editor->StyleSetForeground(style, string);
        impl_->editor->StyleSetForeground(wxSTC_RUST_NUMBER,
            dark ? wxColour(121, 192, 255) : wxColour(0, 88, 150));
        impl_->editor->Colourise(0, -1);
        return false;
    }

    {
        // Keep basic C/C++ highlighting available if the grammar assets are
        // missing or unreadable.
        impl_->editor->SetLexer(wxSTC_LEX_CPP);
        const wxString keywords = language == SyntaxLanguage::C ? wxS(
            "alignas alignof auto bool break case char const constexpr continue "
            "default do double else enum extern false float for goto if inline int "
            "long nullptr register restrict return short signed sizeof static "
            "static_assert struct switch thread_local true typedef typeof typeof_unqual "
            "union unsigned void volatile while _Alignas _Alignof _Atomic _BitInt "
            "_Bool _Complex _Generic _Imaginary _Noreturn _Static_assert _Thread_local") : wxS(
            "alignas alignof and and_eq asm auto bitand bitor bool break case catch "
            "char char8_t char16_t char32_t class compl concept const consteval "
            "constexpr constinit const_cast continue co_await co_return co_yield "
            "decltype default delete do double dynamic_cast else enum explicit export "
            "extern false float for friend goto if inline int long mutable namespace "
            "new noexcept not not_eq nullptr operator or or_eq private protected public "
            "register reinterpret_cast requires return short signed sizeof static "
            "static_assert static_cast struct switch template this thread_local throw "
            "true try typedef typeid typename union unsigned using virtual void volatile "
            "wchar_t while xor xor_eq");
        impl_->editor->SetKeyWords(0, keywords);
        impl_->editor->StyleSetForeground(wxSTC_C_WORD,
            dark ? wxColour(255, 123, 114) : wxColour(175, 45, 40));
        impl_->editor->StyleSetForeground(wxSTC_C_COMMENT,
            dark ? wxColour(139, 148, 158) : wxColour(95, 105, 115));
        impl_->editor->StyleSetForeground(wxSTC_C_COMMENTLINE,
            dark ? wxColour(139, 148, 158) : wxColour(95, 105, 115));
        impl_->editor->StyleSetForeground(wxSTC_C_STRING,
            dark ? wxColour(165, 214, 255) : wxColour(0, 95, 145));
        impl_->editor->StyleSetForeground(wxSTC_C_NUMBER,
            dark ? wxColour(121, 192, 255) : wxColour(0, 88, 150));
        impl_->editor->Colourise(0, -1);
        return false;
    }
}

void TextMateHighlighter::InvalidateFrom(int position) {
    if (!impl_->grammar) return;
    const int line = impl_->editor->LineFromPosition(position);
    if (line >= 0 && static_cast<size_t>(line) < impl_->lineStates.size())
        impl_->lineStates.resize(line);
}

void TextMateHighlighter::StyleNeeded(wxStyledTextEvent& event) {
    auto* editor = impl_->editor;
    if (!impl_->grammar) return;
    int firstLine = editor->LineFromPosition(editor->GetEndStyled());
    firstLine = std::min(firstLine, static_cast<int>(impl_->lineStates.size()));
    const int lastLine = editor->LineFromPosition(event.GetPosition());
    if (firstLine > lastLine) return;
    editor->StartStyling(editor->PositionFromLine(firstLine));
    tml::StateStack* state = firstLine ? impl_->lineStates[firstLine - 1] : nullptr;
    auto* oldArena = tml::tmlGetActiveArena();
    struct ActiveArenaScope {
        tml::StackNodeArena* previous;
        ~ActiveArenaScope() { tml::tmlSetActiveArena(previous); }
    };
    {
        ActiveArenaScope activeArenaScope{oldArena};
        tml::tmlSetActiveArena(&impl_->arena);
        for (int line = firstLine; line <= lastLine && line < editor->GetLineCount(); ++line) {
            const int lineStart = editor->PositionFromLine(line);
            const int lineEnd = line + 1 < editor->GetLineCount() ? editor->PositionFromLine(line + 1)
                                                                  : editor->GetLength();
            const wxString text = editor->GetLine(line);
            const auto utf8 = text.utf8_str();
            std::string input(utf8.data(), utf8.length());
            while (!input.empty() && (input.back() == '\n' || input.back() == '\r')) input.pop_back();
            const auto result = impl_->grammar->tokenizeLine2(input, state);
            state = result.ruleStack;
            if (static_cast<size_t>(line) < impl_->lineStates.size()) impl_->lineStates.resize(line);
            impl_->lineStates.push_back(static_cast<tml::StateStackImpl*>(state));
            int styled = 0;
            for (size_t i = 0; i + 1 < result.tokens.size(); i += 2) {
                const int start = std::min<int>(result.tokens[i], input.size());
                const int end = i + 2 < result.tokens.size() ? std::min<int>(result.tokens[i + 2], input.size())
                                                             : static_cast<int>(input.size());
                if (start > styled) editor->SetStyling(start - styled, wxSTC_STYLE_DEFAULT);
                if (end > start) editor->SetStyling(end - start, impl_->StyleFor(result.tokens[i + 1]));
                styled = std::max(styled, end);
            }
            if (lineEnd - lineStart > styled)
                editor->SetStyling(lineEnd - lineStart - styled, wxSTC_STYLE_DEFAULT);
        }
    }
    impl_->arena.sweepKeeping(impl_->lineStates);
}

TokenContext TextMateHighlighter::ContextAt(int position) {
    auto* editor = impl_->editor;
    if (position < 0 || position >= editor->GetTextLength()) return TokenContext::Unknown;
    if (impl_->grammar) {
        if (editor->GetEndStyled() <= position) editor->Colourise(editor->GetEndStyled(), position + 1);
        if (editor->GetEndStyled() <= position) return TokenContext::Unknown;
        const auto found = impl_->styleContexts.find(editor->GetStyleAt(position));
        return found == impl_->styleContexts.end() ? TokenContext::Unknown : found->second;
    }
    if (editor->GetLexer() != wxSTC_LEX_CPP) return TokenContext::Unknown;
    if (editor->GetEndStyled() <= position) editor->Colourise(editor->GetEndStyled(), position + 1);
    switch (editor->GetStyleAt(position)) {
    case wxSTC_C_COMMENT: case wxSTC_C_COMMENTLINE: case wxSTC_C_COMMENTDOC:
    case wxSTC_C_COMMENTLINEDOC: case wxSTC_C_COMMENTDOCKEYWORD: case wxSTC_C_COMMENTDOCKEYWORDERROR:
        return TokenContext::Comment;
    case wxSTC_C_STRING: case wxSTC_C_CHARACTER: case wxSTC_C_STRINGEOL: case wxSTC_C_STRINGRAW:
        return TokenContext::String;
    default: return TokenContext::Code;
    }
}
