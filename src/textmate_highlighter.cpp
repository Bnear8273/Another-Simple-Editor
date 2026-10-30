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
#include <string>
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
        if (wxFileExists(candidate + wxS("/grammars/c.tmLanguage.json")))
            return candidate;
    }
    return candidates[0];
}

bool IsC(const wxString& ext) { return ext == wxS("c"); }
bool IsCpp(const wxString& ext) {
    return ext == wxS("h") || ext == wxS("cc") || ext == wxS("hh") ||
           ext == wxS("cpp") || ext == wxS("hpp") || ext == wxS("cxx") ||
           ext == wxS("hxx") || ext == wxS("c++") || ext == wxS("h++");
}
}

struct TextMateHighlighter::Impl {
    wxStyledTextCtrl* editor;
    tml::DefaultOnigLib onig;
    std::map<std::string, std::unique_ptr<tml::IRawGrammar>> rawGrammars;
    std::unique_ptr<tml::IRawTheme> theme;
    std::unique_ptr<tml::Registry> registry;
    tml::Grammar* grammar = nullptr;
    tml::StackNodeArena arena;
    std::vector<tml::StateStackImpl*> lineStates;
    std::vector<std::string> colors;
    std::map<unsigned, int> styles;

    explicit Impl(wxStyledTextCtrl* control) : editor(control) {}
    ~Impl() { Reset(); }

    void Reset() {
        lineStates.clear();
        arena.clear();
        grammar = nullptr;
        registry.reset();
        theme.reset();
        rawGrammars.clear();
        styles.clear();
        colors.clear();
    }

    int StyleFor(unsigned metadata) {
        const unsigned key = metadata & (tml::EncodedTokenDataConsts::FOREGROUND_MASK |
                                          tml::EncodedTokenDataConsts::FONT_STYLE_MASK);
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
        return style;
    }
};

TextMateHighlighter::TextMateHighlighter(wxStyledTextCtrl* editor)
    : impl_(std::make_unique<Impl>(editor)) {}
TextMateHighlighter::~TextMateHighlighter() = default;

bool TextMateHighlighter::SetLanguage(const wxString& path, bool dark) {
    impl_->Reset();
    const wxString ext = wxFileName(path).GetExt().Lower();
    if (!IsC(ext) && !IsCpp(ext)) {
        impl_->editor->SetLexer(wxSTC_LEX_NULL);
        impl_->editor->Colourise(0, -1);
        return true;
    }

    try {
        const wxString root = AssetRoot();
        const wxString themePath = root + (dark ? wxS("/themes/2026-dark-combined.json")
                                                : wxS("/themes/light_modern-combined.json"));
        const wxString themeText = ReadUtf8File(themePath);
        impl_->theme.reset(tml::parseRawTheme(themeText.ToStdString(wxConvUTF8)));
        if (!impl_->theme) throw std::runtime_error("Cannot load TextMate theme");

        const std::map<std::string, wxString> files = {
            {"source.c", wxS("c.tmLanguage.json")},
            {"source.cpp", wxS("cpp.tmLanguage.json")},
            {"source.cpp.embedded.macro", wxS("cpp.embedded.macro.tmLanguage.json")},
            {"source.c.platform", wxS("platform.tmLanguage.json")}
        };
        tml::RegistryOptions options;
        options.onigLib = &impl_->onig;
        options.theme = impl_->theme.get();
        options.loadGrammar = [this, root, files](const std::string& scope) -> tml::IRawGrammar* {
            const auto file = files.find(scope);
            if (file == files.end()) return nullptr;
            auto& grammar = impl_->rawGrammars[scope];
            if (!grammar) {
                const wxString data = ReadUtf8File(root + wxS("/grammars/") + file->second);
                grammar.reset(tml::parseRawGrammar(data.ToStdString(wxConvUTF8)));
            }
            return grammar.get();
        };
        impl_->registry = std::make_unique<tml::Registry>(options);
        impl_->grammar = impl_->registry->loadGrammar(IsC(ext) ? "source.c" : "source.cpp");
        if (!impl_->grammar) throw std::runtime_error("Cannot load TextMate grammar");
        impl_->colors = impl_->registry->getColorMap();
        impl_->editor->SetLexer(wxSTC_LEX_CONTAINER);
        impl_->editor->Colourise(0, -1);
        return true;
    } catch (const std::exception& error) {
        wxLogWarning("TextMate: %s", wxString::FromUTF8(error.what()));
        impl_->Reset();
        // Keep basic C/C++ highlighting available if the grammar assets are
        // missing or unreadable.
        impl_->editor->SetLexer(wxSTC_LEX_CPP);
        impl_->editor->SetKeyWords(0, wxS(
            "alignas alignof asm auto bool break case catch char class const "
            "constexpr continue default delete do double else enum explicit extern "
            "false float for friend if inline int long namespace new noexcept "
            "nullptr operator private protected public return short signed sizeof "
            "static struct switch template this throw true try typedef typename "
            "union unsigned using virtual void volatile while"));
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
