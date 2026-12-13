#include "completion_manager.h"
#include "app_config.h"
#include "app_paths.h"
#include "build_config.h"
#include "completion_popup.h"
#include "editor_frame.h"
#include "snippet.h"

#include <wx/config.h>
#include <wx/file.h>
#include <wx/filedlg.h>
#include <wx/notebook.h>
#include <wx/display.h>
#include <wx/scrolwin.h>
#include <wx/spinctrl.h>
#include <wx/filefn.h>
#include <wx/filesys.h>
#include <wx/filename.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/tokenzr.h>
#include <wx/utils.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>
#include <algorithm>

#ifdef FindExecutable
// <shellapi.h> maps FindExecutable to FindExecutableA/W on Windows, which
// would collide with CompletionManager::FindExecutable.
#undef FindExecutable
#endif

namespace {
std::string Utf8(const wxString& text) {
    const wxScopedCharBuffer b = text.utf8_str();
    return b.data() ? std::string(b.data(), b.length()) : std::string();
}
wxString Wx(std::string_view text) { return wxString::FromUTF8(text.data(), text.size()); }
bool WordByte(int c) { return c >= 128 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
wxString CompletionKind(int kind) {
    switch (kind) {
    case 2: return _("Method"); case 3: return _("Function"); case 4: return _("Constructor");
    case 5: return _("Field"); case 6: return _("Variable"); case 7: return _("Class");
    case 8: return _("Interface"); case 9: return _("Module"); case 10: return _("Property");
    case 12: return _("Value"); case 13: return _("Enum"); case 14: return _("Keyword");
    case 15: return _("Snippet"); case 17: return _("File"); case 19: return _("Folder");
    case 20: return _("Enum member"); case 21: return _("Constant"); case 22: return _("Struct");
    case 24: return _("Operator"); case 25: return _("Type parameter"); default: return {};
    }
}
std::string CompletionKey(const lsp::CompletionItem& item) {
    return item.label + '\0' + item.insertText + '\0' +
           (item.textEdit ? item.textEdit->text : std::string()) + '\0' + std::to_string(item.kind);
}
void JsonString(rapidjson::Writer<rapidjson::StringBuffer>& w, const wxString& s) {
    const auto u = Utf8(s); w.String(u.data(), static_cast<rapidjson::SizeType>(u.size()));
}

}

CompletionManager::CompletionManager(EditorFrame* frame, wxStyledTextCtrl* editor, TextMateHighlighter* highlighter)
    : frame_(frame), editor_(editor), highlighter_(highlighter), timer_(this) {
    Load();
    Bind(wxEVT_TIMER, &CompletionManager::OnTimer, this, timer_.GetId());
    frame_->Bind(wxEVT_ACTIVATE, &CompletionManager::OnFrameActivate, this);
    frame_->Bind(wxEVT_SIZE, &CompletionManager::OnFrameSize, this);
    frame_->Bind(wxEVT_MOVE, &CompletionManager::OnFrameMove, this);
    editor_->Bind(wxEVT_STC_ZOOM, &CompletionManager::OnEditorZoom, this);
    editor_->Bind(wxEVT_KILL_FOCUS, &CompletionManager::OnEditorFocusLost, this);
    popup_ = std::make_unique<CompletionPopup>(editor_, [this](int index) { Accept(index); });
    session_.SetWakeup([this] { CallAfter([this] { PollSession(); }); });
    timer_.Start(25);
}
CompletionManager::~CompletionManager() {
    frame_->Unbind(wxEVT_ACTIVATE, &CompletionManager::OnFrameActivate, this);
    frame_->Unbind(wxEVT_SIZE, &CompletionManager::OnFrameSize, this);
    frame_->Unbind(wxEVT_MOVE, &CompletionManager::OnFrameMove, this);
    editor_->Unbind(wxEVT_STC_ZOOM, &CompletionManager::OnEditorZoom, this);
    editor_->Unbind(wxEVT_KILL_FOCUS, &CompletionManager::OnEditorFocusLost, this);
    timer_.Stop(); Stop();
}
void CompletionManager::Load() {
    EDITOR_CONFIG(c); long mode = 0;
    c.Read(wxS("/Completion/Mode"), &mode, 0L); mode_ = static_cast<int>(wxClip(mode, 0L, 2L));
    c.Read(wxS("/Completion/Clangd"), &clangd_); c.Read(wxS("/Completion/CCompiler"), &compilerC_);
    c.Read(wxS("/Completion/CppCompiler"), &compilerCpp_); c.Read(wxS("/Completion/CStandard"), &standardC_);
    c.Read(wxS("/Completion/CppStandard"), &standardCpp_); c.Read(wxS("/Completion/CFlags"), &flagsC_);
    c.Read(wxS("/Completion/CppFlags"), &flagsCpp_); c.Read(wxS("/Completion/AddIncludes"), &addIncludes_, true);
    c.Read(wxS("/Completion/MatchWordStart"), &filterOptions_.wordStartOnly, true);
    c.Read(wxS("/Completion/AllowTypos"), &filterOptions_.allowTypos, true);
    c.Read(wxS("/Completion/InComments"), &suggestInComments_, false);
    c.Read(wxS("/Completion/InStrings"), &suggestInStrings_, false);
}
void CompletionManager::Save() {
    EDITOR_CONFIG(c); c.Write(wxS("/Completion/Mode"), static_cast<long>(mode_));
    c.Write(wxS("/Completion/Clangd"), clangd_); c.Write(wxS("/Completion/CCompiler"), compilerC_);
    c.Write(wxS("/Completion/CppCompiler"), compilerCpp_); c.Write(wxS("/Completion/CStandard"), standardC_);
    c.Write(wxS("/Completion/CppStandard"), standardCpp_); c.Write(wxS("/Completion/CFlags"), flagsC_);
    c.Write(wxS("/Completion/CppFlags"), flagsCpp_); c.Write(wxS("/Completion/AddIncludes"), addIncludes_);
    c.Write(wxS("/Completion/MatchWordStart"), filterOptions_.wordStartOnly);
    c.Write(wxS("/Completion/AllowTypos"), filterOptions_.allowTypos);
    c.Write(wxS("/Completion/InComments"), suggestInComments_);
    c.Write(wxS("/Completion/InStrings"), suggestInStrings_); c.Flush();
}
wxString CompletionManager::FindExecutable(const wxString& name) const {
    if (name.empty()) return {};
    if (wxFileName(name).IsAbsolute() || name.Find('/') != wxNOT_FOUND || name.Find('\\') != wxNOT_FOUND) {
        if (!wxFileName::IsFileExecutable(name)) return {};
        wxFileName file(name); file.MakeAbsolute(); return file.GetFullPath();
    }
    wxString path, found; wxGetEnv(wxS("PATH"), &path);
    if (wxFindFileInPath(&found, path, name) && wxFileName::IsFileExecutable(found)) return found;
#ifdef __WXMSW__
    if (wxFindFileInPath(&found, path, name + wxS(".exe")) && wxFileName::IsFileExecutable(found)) return found;
#endif
    return {};
}
wxString CompletionManager::CompilerPath() const {
    const bool c = language_ == SyntaxLanguage::C;
    const wxString configured = BuildConfigStore::Effective(path_, language_).compiler;
    if (!configured.empty()) return FindExecutable(configured);
    auto path = FindExecutable(c ? wxS("gcc") : wxS("g++"));
    if (path.empty()) path = FindExecutable(c ? wxS("clang") : wxS("clang++"));
    return path;
}
bool CompletionManager::SupportsService() const {
    // Service availability follows registered language capabilities.
    struct LanguageService { SyntaxLanguage language; const char* service; };
    static const LanguageService languages[] = {{SyntaxLanguage::C, "clangd"}, {SyntaxLanguage::Cpp, "clangd"}};
    return std::any_of(std::begin(languages), std::end(languages), [this](const auto& entry) { return entry.language == language_; });
}
std::string CompletionManager::CurrentText() const { return Utf8(editor_->GetText()); }
void CompletionManager::SetStatus(const wxString& status) {
    auto* bar = frame_->GetStatusBar();
    if (!bar) return;
    const int widths[] = {-1, status.empty() ? 0 : frame_->FromDIP(160), frame_->FromDIP(112), frame_->FromDIP(170)};
    bar->SetStatusWidths(4, widths); bar->SetStatusText(status, 1);
    bar->SendSizeEvent();
}
void CompletionManager::UpdateStatus() {
    if (mode_ != 0 || !SupportsService()) { SetStatus(wxEmptyString); return; }
    if (probe_) { SetStatus(_("clangd starting")); return; }
    switch (session_.GetState()) {
    case lsp::Session::State::Starting: SetStatus(_("clangd starting")); break;
    case lsp::Session::State::Ready: SetStatus(compilerMissing_ ? _("Compiler unavailable") : _("clangd ready")); break;
    default: SetStatus(_("clangd unavailable")); break;
    }
}
void CompletionManager::SetDocument(SyntaxLanguage language, const wxString& path) {
    if (language == language_ && path == path_ && session_.GetState() == lsp::Session::State::Ready) { session_.Change(CurrentText()); return; }
    Stop(); language_ = language; path_ = path; retryCount_ = 0; dismissedStart_ = -1;
    if (mode_ != 2 && SupportsService()) Start(); else UpdateStatus();
}
void CompletionManager::RestartForConfiguration() {
    Stop(); retryCount_ = 0;
    if (mode_ != 2 && SupportsService()) Start(); else UpdateStatus();
}
void CompletionManager::Stop() {
    completionQueued_ = false; syntaxPending_ = false;
    recentTriggerStart_ = -1; recentTrigger_.clear();
    ClosePopup();
    if (probe_) {
        if (!probe_->done && probePid_) wxProcess::Kill(static_cast<int>(probePid_), wxSIGKILL, wxKILL_CHILDREN);
        probe_.release()->Retire(); probePid_ = 0;
    }
    if (!probeFile_.empty()) { wxRemoveFile(probeFile_); probeFile_.clear(); }
    session_.Stop(); items_.clear(); labels_.clear(); cachedItems_.clear(); placeholders_.clear(); optionalPlaceholders_.clear(); requestedDuringStartup_ = false;
    requestCaret_ = -1;
    if (!temporaryDirectory_.empty()) {
        wxFileName::Rmdir(temporaryDirectory_); temporaryDirectory_.clear();
    }
}
std::string CompletionManager::Configuration(const wxString& filename, const wxString& compiler) const {
    rapidjson::StringBuffer b; rapidjson::Writer<rapidjson::StringBuffer> w(b);
    w.StartObject(); w.Key("jsonrpc"); w.String("2.0"); w.Key("method"); w.String("workspace/didChangeConfiguration");
    w.Key("params"); w.StartObject(); w.Key("settings"); w.StartObject(); w.Key("compilationDatabaseChanges"); w.StartObject();
    JsonString(w, filename); w.StartObject(); w.Key("workingDirectory"); JsonString(w, wxFileName(filename).GetPath());
    w.Key("compilationCommand"); w.StartArray(); JsonString(w, compiler.empty() ? wxS("clang") : compiler);
    w.String("-x"); w.String(language_ == SyntaxLanguage::C ? "c" : "c++");
    const wxString standard = resolvedStandard_;
    if (!standard.empty()) JsonString(w, wxS("-std=") + standard);
    wxStringTokenizer tokens(BuildConfigStore::Effective(path_, language_).flags, wxS("\r\n"), wxTOKEN_STRTOK);
    while (tokens.HasMoreTokens()) { wxString token = tokens.GetNextToken(); token.Trim().Trim(false); if (!token.empty()) JsonString(w, token); }
    JsonString(w, filename); w.EndArray(); w.EndObject(); w.EndObject(); w.EndObject(); w.EndObject(); w.EndObject();
    return {b.GetString(), b.GetSize()};
}
void CompletionManager::Start() {
    activeClangd_ = FindExecutable(clangd_.empty() ? wxS("clangd") : clangd_);
    wxString tmp = CreateEditorTempPath(wxS("ase-lsp-"));
    if (tmp.empty()) { UpdateStatus(); return; }
    wxRemoveFile(tmp);
    if (!wxFileName::Mkdir(tmp, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) { UpdateStatus(); return; }
    temporaryDirectory_ = tmp;
    wxFileName file(path_);
    if (path_.empty()) file.Assign(tmp, language_ == SyntaxLanguage::C ? wxS("untitled.c") : wxS("untitled.cpp"));
    else file.MakeAbsolute();
    activeFilename_ = file.GetFullPath();
    activeCompiler_ = CompilerPath(); compilerMissing_ = activeCompiler_.empty();
    resolvedStandard_ = BuildConfigStore::Effective(path_, language_).standard;
    resolvedStandard_.Trim().Trim(false);
    if (resolvedStandard_.empty() && !activeCompiler_.empty()) {
        probeStandards_.Clear();
        if (language_ == SyntaxLanguage::C) {
            for (const auto* name : {"c23", "c2x", "c17", "c11", "c99", "c90"}) probeStandards_.Add(wxString::FromUTF8(name));
        } else {
            for (const auto* name : {"c++26", "c++2c", "c++23", "c++2b", "c++20", "c++2a", "c++17", "c++14", "c++11", "c++98"}) probeStandards_.Add(wxString::FromUTF8(name));
        }
        probeFile_ = wxFileName(tmp, language_ == SyntaxLanguage::C ? wxS("probe.c") : wxS("probe.cpp")).GetFullPath();
        wxFile probeFile(probeFile_, wxFile::write);
        if (probeFile.IsOpened()) { probeFile.Close(); probeIndex_ = 0; StartProbe(); UpdateStatus(); return; }
    }
    LaunchClangd();
}
void CompletionManager::StartProbe() {
    if (probeIndex_ >= probeStandards_.size()) { LaunchClangd(); return; }
    std::vector<std::wstring> arguments;
    for (const wxString& arg : std::vector<wxString>{activeCompiler_, wxS("-std=") + probeStandards_[probeIndex_], wxS("-fsyntax-only"), probeFile_})
        arguments.push_back(arg.ToStdWstring());
    std::vector<const wchar_t*> argv;
    for (const auto& arg : arguments) argv.push_back(arg.c_str());
    argv.push_back(nullptr);
    probe_ = std::make_unique<CompilerProbe>(); probe_->Redirect();
    probePid_ = wxExecute(argv.data(), wxEXEC_ASYNC | wxEXEC_MAKE_GROUP_LEADER, probe_.get());
    if (!probePid_) { probe_.reset(); LaunchClangd(); }
}
void CompletionManager::LaunchClangd() {
    if (!probeFile_.empty()) { wxRemoveFile(probeFile_); probeFile_.clear(); }
    if (mode_ != 0 || activeClangd_.empty()) {
        if (!temporaryDirectory_.empty()) { wxFileName::Rmdir(temporaryDirectory_); temporaryDirectory_.clear(); }
    } else {
        wxArrayString args; args.Add(activeClangd_); args.Add(wxS("--background-index=0"));
        args.Add(wxS("--enable-config=0")); args.Add(wxS("--compile-commands-dir=") + temporaryDirectory_);
        args.Add(wxS("--header-insertion-decorators=0"));
        args.Add(wxS("--completion-style=detailed")); args.Add(wxS("--function-arg-placeholders=1"));
        args.Add(wxS("--limit-results=0"));
        if (!addIncludes_) args.Add(wxS("--header-insertion=never"));
        if (!activeCompiler_.empty()) args.Add(wxS("--query-driver=") + activeCompiler_);
        const auto uri = Utf8(wxFileSystem::FileNameToURL(wxFileName(activeFilename_)));
        session_.Start(args, temporaryDirectory_, uri, language_ == SyntaxLanguage::C ? "c" : "cpp", CurrentText(), Configuration(activeFilename_, activeCompiler_));
    }
    UpdateStatus();
    // Input may have arrived while the compiler was being probed. If no
    // server starts, replay that request through keyword completion now.
    if (requestedDuringStartup_ && session_.GetState() != lsp::Session::State::Starting) {
        requestedDuringStartup_ = false;
        QueueCompletion();
    }
}
void CompletionManager::Modified(const wxStyledTextEvent& event) {
    if (changing_) return;
    if (popup_->Active()) resultsStale_ = true;
    pendingKey_.clear();
    const int position = event.GetPosition(), length = event.GetLength();
    const bool inserted = (event.GetModificationType() & wxSTC_MOD_INSERTTEXT) != 0;
    if (recentTriggerStart_ >= 0 && position < recentTriggerStart_) {
        recentTriggerStart_ = -1; recentTrigger_.clear();
    }
    if (inserted) {
        int bytePosition = position;
        std::string previous;
        for (const auto character : event.GetText()) {
            const std::string bytes = Utf8(wxString(character));
            if (bytes.empty()) continue;
            const auto first = static_cast<unsigned char>(bytes[0]);
            if (!WordByte(first) && first != ' ' && first != '\t' && first != '\r' && first != '\n' && bytes != previous) {
                recentTriggerStart_ = bytePosition + static_cast<int>(bytes.size());
                recentTrigger_ = bytes;
            }
            bytePosition += static_cast<int>(bytes.size());
            previous = bytes;
        }
    }
    for (size_t i = 0; i < placeholders_.size(); ++i) {
        auto& range = placeholders_[i];
        auto transform = [&](int p, bool isEnd) {
            if (inserted) {
                if (p > position || (p == position && (i != placeholderIndex_ || isEnd))) return p + length;
                return p;
            }
            if (p >= position + length) return p - length;
            if (p > position) return position;
            return p;
        };
        range.first = transform(range.first, false); range.second = transform(range.second, true);
    }
    session_.Change(CurrentText());
    QueueCompletion();
}
void CompletionManager::QueueCompletion() {
    if (mode_ == 2 || !SupportsService()) return;
    completionQueued_ = true;
    if (completionDispatchPending_) return;
    completionDispatchPending_ = true;
    // MODIFIED fires before Scintilla finishes updating the caret. Dispatch
    // once after the edit, including deletion, paste and generated brackets.
    CallAfter([this] {
        completionDispatchPending_ = false;
        if (!completionQueued_) return;
        completionQueued_ = false;
        if (mode_ != 2 && SupportsService() && editor_->HasFocus()) Request(false);
    });
}
void CompletionManager::SyntaxReady() {
    if (syntaxPending_) { syntaxPending_ = false; QueueCompletion(); }
}
bool CompletionManager::IsSelectedPlaceholder() const {
    if (placeholders_.empty() || placeholderIndex_ >= placeholders_.size()) return false;
    const auto& range = placeholders_[placeholderIndex_];
    return range.first != range.second && editor_->GetSelectionStart() == range.first &&
           editor_->GetSelectionEnd() == range.second;
}
void CompletionManager::CursorMoved() {
    if (changing_) return;
    if (!placeholders_.empty()) {
        const auto& active = placeholders_[placeholderIndex_];
        const int caret = editor_->GetCurrentPos();
        if (caret < active.first || caret > active.second) placeholders_.clear();
    }
    if (!completionQueued_ && requestCaret_ >= 0 && editor_->GetCurrentPos() != requestCaret_) {
        session_.CancelCompletion(); requestCaret_ = -1; ClosePopup();
    }
}
void CompletionManager::Request(bool manual) {
    const int caret = editor_->GetCurrentPos();
    int start = caret;
    while (start > 0 && WordByte(editor_->GetCharAt(start - 1))) --start;
    if (!manual && dismissedStart_ == start) return;
    const bool reuseIncomplete = !manual && lastIncomplete_ && start == prefixStart_;
    if (!manual && caret > 0 && highlighter_) {
        const auto context = highlighter_->ContextAt(editor_->PositionBefore(caret));
        if (context == TokenContext::Unknown && editor_->GetLexer() == wxSTC_LEX_NULL) {
            syntaxPending_ = true; return;
        }
        const auto previous = Utf8(editor_->GetTextRange(editor_->PositionBefore(caret), caret));
        const bool triggerInString = start == caret && session_.IsCompletionTrigger(previous);
        const bool continuingTrigger = start == recentTriggerStart_ && session_.IsCompletionTrigger(recentTrigger_);
        if ((context == TokenContext::Comment && !suggestInComments_) ||
            (context == TokenContext::String && !suggestInStrings_ && !popup_->Active() && !triggerInString && !continuingTrigger)) {
            session_.CancelCompletion(); requestCaret_ = -1; ClosePopup(); return;
        }
    }
    if (popup_->Active()) {
        if (start == prefixStart_ && start < caret) RefreshVisible(caret, start);
        else ClosePopup();
    }
    if (manual) dismissedStart_ = -1;
    if (mode_ == 0 && (probe_ || session_.GetState() == lsp::Session::State::Starting)) { requestedDuringStartup_ = true; return; }
    // A fresh empty prefix only opens automatically on a trigger advertised
    // by the language server. Pair insertion and whitespace must not turn
    // Enter into an unexpected completion; Ctrl+Space still works anywhere.
    std::string trigger;
    if (!manual && start == caret) {
        if (mode_ != 0 || session_.GetState() != lsp::Session::State::Ready || caret <= 0) return;
        trigger = Utf8(editor_->GetTextRange(editor_->PositionBefore(caret), caret));
        if (!session_.IsCompletionTrigger(trigger)) return;
    }
    requestCaret_ = caret; prefixStart_ = start;
    if (mode_ == 0 && session_.GetState() == lsp::Session::State::Ready) {
        const auto kind = !trigger.empty() ? lsp::CompletionTriggerKind::TriggerCharacter :
            reuseIncomplete ? lsp::CompletionTriggerKind::Incomplete : lsp::CompletionTriggerKind::Invoked;
        session_.Complete(static_cast<size_t>(caret), [this, caret, start](std::vector<lsp::CompletionItem> items, bool incomplete) {
            if (editor_->GetCurrentPos() == caret) Show(std::move(items), caret, start, incomplete);
        }, kind, std::move(trigger));
        return;
    }
    const wxString prefix = editor_->GetTextRange(start, caret);
    if (prefix.empty() && !manual) return;
    wxString words;
    const wxString selected = resolvedStandard_.Lower();
    if (language_ == SyntaxLanguage::C) {
        words = wxS("auto break case char const continue default do double else enum extern float for goto if int long register return short signed sizeof static struct switch typedef union unsigned void volatile while");
        int rank = 2023;
        if (selected.Contains("90") || selected.Contains("89")) rank = 1990;
        else if (selected.Contains("99")) rank = 1999;
        else if (selected.Contains("11")) rank = 2011;
        else if (selected.Contains("17") || selected.Contains("18")) rank = 2017;
        if (rank >= 1999) words += wxS(" inline restrict _Bool _Complex _Imaginary");
        if (rank >= 2011) words += wxS(" _Alignas _Alignof _Atomic _Generic _Noreturn _Static_assert _Thread_local");
        if (rank >= 2023) words += wxS(" alignas alignof bool constexpr false nullptr static_assert thread_local true typeof typeof_unqual _BitInt");
    } else {
        words = wxS("asm auto bool break case catch char class const const_cast continue default delete do double dynamic_cast else enum explicit export extern false float for friend goto if inline int long mutable namespace new operator private protected public register reinterpret_cast return short signed sizeof static static_cast struct switch template this throw true try typedef typeid typename union unsigned using virtual void volatile wchar_t while and and_eq bitand bitor compl not not_eq or or_eq xor xor_eq");
        int rank = 2023;
        if (selected.Contains("98") || selected.Contains("03")) rank = 1998;
        else if (selected.Contains("11")) rank = 2011;
        else if (selected.Contains("14")) rank = 2014;
        else if (selected.Contains("17")) rank = 2017;
        else if (selected.Contains("20") || selected.Contains("2a")) rank = 2020;
        if (rank >= 2011) words += wxS(" alignas alignof char16_t char32_t constexpr decltype noexcept nullptr static_assert thread_local");
        if (rank >= 2020) words += wxS(" char8_t concept consteval constinit co_await co_return co_yield requires");
    }
    wxStringTokenizer tokens(words, wxS(" "));
    std::vector<lsp::CompletionItem> items;
    while (tokens.HasMoreTokens()) { lsp::CompletionItem i; i.label = Utf8(tokens.GetNextToken()); items.push_back(std::move(i)); }
    Show(std::move(items), caret, start);
}
void CompletionManager::ClosePopup() {
    popup_->Hide(); items_.clear(); labels_.clear(); cachedItems_.clear();
    pendingKey_.clear(); resultsStale_ = false; lastIncomplete_ = false; cachedDocument_.clear();
}
void CompletionManager::Show(std::vector<lsp::CompletionItem> items, int caret, int prefixStart, bool incomplete) {
    if (editor_->GetCurrentPos() != caret) return;
    if (items.empty() && session_.CompletionPending()) return;
    cachedItems_ = std::move(items);
    cachedDocument_ = CurrentText(); cachedCaret_ = static_cast<std::size_t>(caret);
    lastIncomplete_ = incomplete;
    resultsStale_ = false;
    RefreshVisible(caret, prefixStart);
    if (!pendingKey_.empty()) {
        const auto key = std::move(pendingKey_); pendingKey_.clear();
        auto found = std::find_if(items_.begin(), items_.end(), [&](const auto& item) { return CompletionKey(item) == key; });
        if (found != items_.end()) Accept(static_cast<int>(found - items_.begin()));
    }
}
void CompletionManager::RefreshVisible(int caret, int prefixStart) {
    const auto document = CurrentText();
    const auto ranked = RankCompletions(cachedItems_, cachedDocument_, cachedCaret_, document,
        static_cast<std::size_t>(caret), static_cast<std::size_t>(prefixStart), filterOptions_);
    items_.clear(); labels_.clear();
    for (const auto index : ranked) {
        const auto& item = cachedItems_[index];
        wxString label = Wx(item.label);
        label.Replace(wxS("\r"), wxS(" ")); label.Replace(wxS("\n"), wxS(" ")); label.Replace(wxS("\t"), wxS(" "));
        label.Trim(true).Trim(false);
        const int angle = label.Find('<');
        const int paren = label.Find('(');
        if (!item.filterText.empty() && angle > 0 && (paren == wxNOT_FOUND || angle < paren) &&
            label[static_cast<size_t>(angle - 1)] != ' ') {
            label = Wx(item.filterText);
            label.Trim(true).Trim(false);
        }
        if (!item.detail.empty()) {
            wxString detail = Wx(item.detail);
            detail.Replace(wxS("\r"), wxS(" ")); detail.Replace(wxS("\n"), wxS(" ")); detail.Replace(wxS("\t"), wxS(" "));
            detail.Trim(true).Trim(false);
            if (!detail.empty()) label += wxS("  ") + detail;
        }
        if (label.length() > 100) label = label.Left(97) + wxS("...");
        if (label.empty() || labels_.size() >= 250) continue;
        labels_.push_back(label); items_.push_back(item);
    }
    popup_->Update(labels_, prefixStart);
}
bool CompletionManager::KeyDown(wxKeyEvent& event) {
    const int key = event.GetKeyCode();
    if (event.ControlDown() && !event.AltDown() && !event.MetaDown() && key == WXK_SPACE) {
        if (mode_ == 2 || !SupportsService()) return false;
        Request(true); return true;
    }
    if (popup_->Active() && !event.ControlDown() && !event.AltDown() && !event.MetaDown()) {
        if (key == WXK_ESCAPE) { dismissedStart_ = prefixStart_; recentTriggerStart_ = -1; recentTrigger_.clear(); session_.CancelCompletion(); ClosePopup(); return true; }
        if (key == WXK_UP || key == WXK_DOWN) { popup_->MoveSelection(key == WXK_UP ? -1 : 1); return true; }
        if (key == WXK_PAGEUP || key == WXK_PAGEDOWN) { popup_->MoveSelection(key == WXK_PAGEUP ? -8 : 8); return true; }
        if (key == WXK_RETURN || key == WXK_NUMPAD_ENTER || key == WXK_TAB) { Accept(popup_->Selected()); return true; }
    }
    if (!event.ControlDown() && !event.AltDown() && !event.MetaDown() &&
        (key == WXK_BACK || key == WXK_DELETE) && placeholderIndex_ < placeholders_.size() &&
        placeholderIndex_ < optionalPlaceholders_.size() && optionalPlaceholders_[placeholderIndex_]) {
        const auto range = placeholders_[placeholderIndex_];
        wxString selected = editor_->GetSelectedText(); selected.Trim();
        if (editor_->GetSelectionStart() == range.first && editor_->GetSelectionEnd() == range.second && selected == wxS("...")) {
            int start = range.first;
            while (start > 0 && (editor_->GetCharAt(start - 1) == ' ' || editor_->GetCharAt(start - 1) == '\t')) --start;
            if (start > 0 && editor_->GetCharAt(start - 1) == ',') {
                --start;
                const int end = range.second, removed = end - start;
                changing_ = true; editor_->BeginUndoAction();
                editor_->SetSelection(start, end); editor_->ReplaceSelection(wxEmptyString);
                for (auto& field : placeholders_) {
                    auto adjust = [&](int p) { return p >= end ? p - removed : p > start ? start : p; };
                    field.first = adjust(field.first); field.second = adjust(field.second);
                }
                optionalPlaceholders_[placeholderIndex_] = false;
                editor_->SetSelection(start, start); editor_->EndUndoAction(); changing_ = false;
                session_.Change(CurrentText()); ClosePopup(); return true;
            }
        }
    }
    if (!popup_->Active() && !placeholders_.empty() && key == WXK_TAB && !event.ControlDown() && !event.AltDown()) {
        if (event.ShiftDown()) { if (placeholderIndex_ > 0) --placeholderIndex_; }
        else if (placeholderIndex_ + 1 < placeholders_.size()) ++placeholderIndex_;
        else { placeholders_.clear(); return true; }
        const auto range = placeholders_[placeholderIndex_];
        editor_->SetSelection(range.first, range.second); return true;
    }
    return false;
}
bool CompletionManager::Character(wxKeyEvent& event) {
    if (!popup_->Active() || resultsStale_ || event.ControlDown() || event.AltDown() || event.MetaDown()) return false;
    const int unicode = event.GetUnicodeKey();
    if (unicode < 32 || unicode > 126) return false;
    const int index = popup_->Selected();
    if (index < 0 || static_cast<size_t>(index) >= items_.size()) return false;
    const auto& item = items_[static_cast<size_t>(index)];
    const std::string character(1, static_cast<char>(unicode));
    if (std::find(item.commitCharacters.begin(), item.commitCharacters.end(), character) == item.commitCharacters.end()) return false;
    const auto insertion = item.textEdit ? item.textEdit->text : item.insertText;
    const bool inserted = unicode == '(' && insertion.find(character) != std::string::npos;
    Accept(index);
    return inserted;
}
void CompletionManager::Accept(int index) {
    if (index < 0 || static_cast<size_t>(index) >= items_.size()) return;
    if (resultsStale_) { pendingKey_ = CompletionKey(items_[static_cast<size_t>(index)]); return; }
    if (requestCaret_ != editor_->GetCurrentPos()) return;
    const auto item = items_[static_cast<size_t>(index)];
    popup_->Hide();
    editor_->SetFocus();
    const std::string before = CurrentText();
    struct Edit { size_t start, end; std::string text; bool main; };
    std::vector<Edit> edits;
    size_t start = static_cast<size_t>(prefixStart_), end = static_cast<size_t>(editor_->GetCurrentPos());
    std::string replacement = item.insertText.empty() ? item.label : item.insertText;
    if (item.textEdit) {
        auto a = lsp::OffsetFromPosition(before, item.textEdit->range.start);
        auto b = lsp::OffsetFromPosition(before, item.textEdit->range.end);
        if (!a || !b || *a > *b) return;
        start = *a; end = *b; replacement = item.textEdit->text;
    }
    Snippet snippet;
    if (item.snippet) snippet = ExpandSnippet(replacement, item.kind == 2 || item.kind == 3 || item.kind == 4); else snippet.text = replacement;
    edits.push_back({start, end, snippet.text, true});
    if (addIncludes_) for (const auto& extra : item.additionalTextEdits) {
        auto a = lsp::OffsetFromPosition(before, extra.range.start);
        auto b = lsp::OffsetFromPosition(before, extra.range.end);
        if (a && b && *a <= *b && (*b <= start || *a >= end)) edits.push_back({*a, *b, extra.text, false});
    }
    std::sort(edits.begin(), edits.end(), [](const auto& a, const auto& b) { return a.start > b.start; });
    size_t mainStart = start;
    for (const auto& edit : edits) if (!edit.main && edit.end <= start)
        mainStart = static_cast<size_t>(static_cast<std::ptrdiff_t>(mainStart) + static_cast<std::ptrdiff_t>(edit.text.size()) - static_cast<std::ptrdiff_t>(edit.end - edit.start));
    changing_ = true; editor_->BeginUndoAction();
    for (const auto& edit : edits) { editor_->SetSelection(static_cast<int>(edit.start), static_cast<int>(edit.end)); editor_->ReplaceSelection(Wx(edit.text)); }
    placeholders_.clear(); optionalPlaceholders_.clear();
    for (const auto& field : snippet.fields) {
        placeholders_.push_back({static_cast<int>(mainStart + field.start), static_cast<int>(mainStart + field.end)});
        optionalPlaceholders_.push_back(field.optionalVariadic);
    }
    placeholderIndex_ = 0;
    if (!placeholders_.empty()) editor_->SetSelection(placeholders_[0].first, placeholders_[0].second);
    else editor_->SetSelection(static_cast<int>(mainStart + snippet.text.size()), static_cast<int>(mainStart + snippet.text.size()));
    editor_->EndUndoAction(); changing_ = false;
    session_.Change(CurrentText()); items_.clear(); labels_.clear(); requestCaret_ = -1; dismissedStart_ = -1;
    const int caret = editor_->GetCurrentPos();
    if (mode_ == 0 && caret > 0 && editor_->GetSelectionStart() == editor_->GetSelectionEnd() &&
        session_.IsCompletionTrigger(Utf8(editor_->GetTextRange(editor_->PositionBefore(caret), caret)))) {
        QueueCompletion();
    }
}
void CompletionManager::OnEditorFocusLost(wxFocusEvent& event) {
    CallAfter([this] {
        if (!editor_->HasFocus() && !popup_->OwnsFocus()) {
            session_.CancelCompletion(); requestCaret_ = -1; ClosePopup();
        }
    });
    event.Skip();
}
void CompletionManager::OnFrameActivate(wxActivateEvent& event) {
    if (!event.GetActive()) {
        CallAfter([this] {
            if (!frame_->IsActive() && !popup_->OwnsFocus()) {
                session_.CancelCompletion(); requestCaret_ = -1; ClosePopup();
            }
        });
    }
    event.Skip();
}
void CompletionManager::OnFrameSize(wxSizeEvent& event) {
    if (popup_->Active() && prefixStart_ >= 0) {
        CallAfter([this] { if (popup_->Active() && prefixStart_ >= 0) popup_->Reposition(prefixStart_); });
    }
    event.Skip();
}
void CompletionManager::OnFrameMove(wxMoveEvent& event) {
    if (popup_->Active() && prefixStart_ >= 0) {
        CallAfter([this] { if (popup_->Active() && prefixStart_ >= 0) popup_->Reposition(prefixStart_); });
    }
    event.Skip();
}
void CompletionManager::OnEditorZoom(wxStyledTextEvent& event) {
    if (popup_->Active() && prefixStart_ >= 0) {
        CallAfter([this] { if (popup_->Active() && prefixStart_ >= 0) popup_->Reposition(prefixStart_); });
    }
    event.Skip();
}
void CompletionManager::PollSession() {
    if (probe_) return;
    const auto old = session_.GetState(); session_.Poll();
    const auto current = session_.GetState();
    if (old != current) {
        UpdateStatus();
        if (current == lsp::Session::State::Ready && requestedDuringStartup_) { requestedDuringStartup_ = false; Request(false); }
        if (current == lsp::Session::State::Failed && mode_ == 0 && SupportsService() && retryCount_++ == 0) {
            Stop(); Start();
        }
    }
}
void CompletionManager::OnTimer(wxTimerEvent&) {
    if (probe_) {
        // Consume compiler output so even an unusually verbose driver cannot block.
        for (int n = 0; n < 16384 && probe_->IsErrorAvailable(); ++n) { char c; probe_->GetErrorStream()->Read(&c, 1); }
        for (int n = 0; n < 16384 && probe_->IsInputAvailable(); ++n) { char c; probe_->GetInputStream()->Read(&c, 1); }
        if (probe_->done) {
            const bool supported = probe_->exitCode == 0;
            probe_.release()->Retire(); probePid_ = 0;
            if (supported) { resolvedStandard_ = probeStandards_[probeIndex_]; LaunchClangd(); }
            else { ++probeIndex_; StartProbe(); }
        }
        return;
    }
    PollSession();
}
void CompletionManager::Settings() {
    wxDialog dialog(frame_, wxID_ANY, _("Language and Build Settings"), wxDefaultPosition,
                    wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    auto* outer = new wxBoxSizer(wxVERTICAL);
    auto* notebook = new wxNotebook(&dialog, wxID_ANY);
    auto* scroll = new wxScrolledWindow(notebook, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL);
    scroll->SetScrollRate(0, frame_->FromDIP(12));
    auto* grid = new wxFlexGridSizer(2, frame_->FromDIP(8), frame_->FromDIP(10)); grid->AddGrowableCol(1, 1);
    auto addText = [&](const wxString& label, const wxString& value, long style = 0) {
        grid->Add(new wxStaticText(scroll, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
        auto* control = new wxTextCtrl(scroll, wxID_ANY, value, wxDefaultPosition,
            style ? frame_->FromDIP(wxSize(330, 70)) : wxDefaultSize, style);
        grid->Add(control, 1, wxEXPAND); return control;
    };
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Completion mode")), 0, wxALIGN_CENTER_VERTICAL);
    wxArrayString modes; modes.Add(_("clangd completion")); modes.Add(_("Keyword completion")); modes.Add(_("No completion"));
    auto* mode = new wxChoice(scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, modes); mode->SetSelection(mode_); grid->Add(mode, 0, wxEXPAND);
    auto addStandard = [&](const wxString& label, const wxString& value,
                           std::initializer_list<const char*> standards) {
        grid->Add(new wxStaticText(scroll, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
        auto* choice = new wxChoice(scroll, wxID_ANY);
        choice->Append(_("Compiler's highest supported standard (automatic)"));
        for (const char* standard : standards) choice->Append(wxString::FromUTF8(standard));
        wxString current = value;
        current.Trim().Trim(false);
        int selection = current.empty() ? 0 : choice->FindString(current);
        if (selection == wxNOT_FOUND) {
            choice->Append(current);
            selection = static_cast<int>(choice->GetCount()) - 1;
        }
        choice->SetSelection(selection);
        grid->Add(choice, 0, wxEXPAND);
        return choice;
    };
    auto addCompiler = [&](const wxString& label, const wxString& value, const wxString& example) {
        grid->Add(new wxStaticText(scroll, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        auto* control = new wxTextCtrl(scroll, wxID_ANY, value);
        auto* browse = new wxButton(scroll, wxID_ANY, _("Browse..."));
        browse->Bind(wxEVT_BUTTON, [&, control](wxCommandEvent&) {
            wxFileDialog picker(&dialog, _("Choose compiler executable"), wxEmptyString,
                                wxEmptyString, wxFileSelectorDefaultWildcardStr,
                                wxFD_OPEN | wxFD_FILE_MUST_EXIST);
            if (picker.ShowModal() == wxID_OK) control->SetValue(picker.GetPath());
        });
        row->Add(control, 1, wxEXPAND | wxRIGHT, frame_->FromDIP(8));
        row->Add(browse, 0);
        auto* field = new wxBoxSizer(wxVERTICAL);
        field->Add(row, 0, wxEXPAND);
        auto* hint = new wxStaticText(scroll, wxID_ANY, example);
        field->Add(hint, 0, wxTOP | wxEXPAND, frame_->FromDIP(4));
        grid->Add(field, 1, wxEXPAND);
        return control;
    };
    auto* clangd = addText(_("clangd path (empty: automatic)"), clangd_);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Automatically add headers")), 0, wxALIGN_CENTER_VERTICAL);
    auto* includes = new wxCheckBox(scroll, wxID_ANY, wxEmptyString); includes->SetValue(addIncludes_); grid->Add(includes, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Match at word starts")), 0, wxALIGN_CENTER_VERTICAL);
    auto* wordStarts = new wxCheckBox(scroll, wxID_ANY, wxEmptyString); wordStarts->SetValue(filterOptions_.wordStartOnly); grid->Add(wordStarts, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Allow small typing mistakes")), 0, wxALIGN_CENTER_VERTICAL);
    auto* typos = new wxCheckBox(scroll, wxID_ANY, wxEmptyString); typos->SetValue(filterOptions_.allowTypos); grid->Add(typos, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Suggest while typing in comments")), 0, wxALIGN_CENTER_VERTICAL);
    auto* comments = new wxCheckBox(scroll, wxID_ANY, wxEmptyString); comments->SetValue(suggestInComments_); grid->Add(comments, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Suggest while typing in strings")), 0, wxALIGN_CENTER_VERTICAL);
    auto* strings = new wxCheckBox(scroll, wxID_ANY, wxEmptyString); strings->SetValue(suggestInStrings_); grid->Add(strings, 0, wxALIGN_CENTER_VERTICAL);
    auto finishPage = [&](const wxString& label) {
        auto* pageSizer = new wxBoxSizer(wxVERTICAL);
        pageSizer->Add(grid, 0, wxALL | wxEXPAND, frame_->FromDIP(12));
        scroll->SetSizer(pageSizer);
        notebook->AddPage(scroll, label);
    };
    auto startPage = [&]() {
        scroll = new wxScrolledWindow(notebook, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                      wxVSCROLL | wxTAB_TRAVERSAL);
        scroll->SetScrollRate(0, frame_->FromDIP(12));
        grid = new wxFlexGridSizer(2, frame_->FromDIP(8), frame_->FromDIP(10));
        grid->AddGrowableCol(1, 1);
    };
    EDITOR_CONFIG(runConfig);
    long runMode = 0, exitMode = 0, buildLimit = 1048576, outputLimit = 1048576;
    runConfig.Read(wxS("/Run/Mode"), &runMode, 0L); runConfig.Read(wxS("/Run/ExitMode"), &exitMode, 0L);
    runConfig.Read(wxS("/Run/BuildLimit"), &buildLimit, 1048576L); runConfig.Read(wxS("/Run/OutputLimit"), &outputLimit, 1048576L);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Run output location")), 0, wxALIGN_CENTER_VERTICAL);
    auto* runLocation = new wxChoice(scroll, wxID_ANY); runLocation->Append(_("Bottom panel")); runLocation->Append(_("Separate window"));
    runLocation->SetSelection(wxClip(runMode, 0L, 1L)); grid->Add(runLocation, 0, wxEXPAND);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Show exit code")), 0, wxALIGN_CENTER_VERTICAL);
    auto* exitChoice = new wxChoice(scroll, wxID_ANY); exitChoice->Append(_("Only when nonzero")); exitChoice->Append(_("Always")); exitChoice->Append(_("Never"));
    exitChoice->SetSelection(wxClip(exitMode, 0L, 2L)); grid->Add(exitChoice, 0, wxEXPAND);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Build output limit (KB)")), 0, wxALIGN_CENTER_VERTICAL);
    auto* buildSize = new wxSpinCtrl(scroll, wxID_ANY); buildSize->SetRange(64, 102400); buildSize->SetValue(wxClip(buildLimit / 1024, 64L, 102400L)); grid->Add(buildSize, 0, wxEXPAND);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Run output limit (KB)")), 0, wxALIGN_CENTER_VERTICAL);
    auto* outputSize = new wxSpinCtrl(scroll, wxID_ANY); outputSize->SetRange(64, 102400); outputSize->SetValue(wxClip(outputLimit / 1024, 64L, 102400L)); grid->Add(outputSize, 0, wxEXPAND);
    finishPage(_("General"));
    startPage();
    auto* compilerC = addCompiler(_("C compiler"), compilerC_, _("e.g. gcc, clang, or a full path\nEmpty: search PATH (GCC, then Clang)"));
    auto* standardC = addStandard(_("C standard"), standardC_,
        {"c23", "c2x", "c17", "c18", "c11", "c99", "c90", "c89"});
    auto* flagsC = addText(_("C arguments (one per line)"), flagsC_, wxTE_MULTILINE);
    wxString argumentsC; runConfig.Read(wxS("/Run/CArguments"), &argumentsC);
    auto* runArgsC = addText(_("Program arguments (one per line)"), argumentsC, wxTE_MULTILINE);
    finishPage(wxS("C"));
    startPage();
    auto* compilerCpp = addCompiler(_("C++ compiler"), compilerCpp_, _("e.g. g++, clang++, or a full path\nEmpty: search PATH (GCC, then Clang)"));
    auto* standardCpp = addStandard(_("C++ standard"), standardCpp_,
        {"c++26", "c++2c", "c++23", "c++2b", "c++20", "c++2a", "c++17", "c++14", "c++11", "c++03", "c++98"});
    auto* flagsCpp = addText(_("C++ arguments (one per line)"), flagsCpp_, wxTE_MULTILINE);
    wxString argumentsCpp; runConfig.Read(wxS("/Run/CppArguments"), &argumentsCpp);
    auto* runArgsCpp = addText(_("Program arguments (one per line)"), argumentsCpp, wxTE_MULTILINE);
    finishPage(wxS("C++"));
    notebook->Bind(wxEVT_NOTEBOOK_PAGE_CHANGED, [notebook](wxBookCtrlEvent& event) {
        notebook->SetFocus();
        event.Skip();
    });
    outer->Add(notebook, 1, wxEXPAND | wxALL, frame_->FromDIP(12));
    outer->Add(new wxStaticLine(&dialog), 0, wxEXPAND | wxLEFT | wxRIGHT, frame_->FromDIP(12));
    outer->Add(dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, frame_->FromDIP(12));
    dialog.SetSizer(outer);
    dialog.SetMinSize(frame_->FromDIP(wxSize(420, 320)));
    wxSize size = frame_->FromDIP(wxSize(650, 460));
    const int display = wxDisplay::GetFromWindow(frame_);
    if (display != wxNOT_FOUND) {
        const wxSize available = wxDisplay(display).GetClientArea().GetSize();
        size.x = wxMin(size.x, available.x); size.y = wxMin(size.y, available.y);
    }
    dialog.SetSize(size); dialog.CentreOnParent();
    if (dialog.ShowModal() != wxID_OK) return;
    mode_ = mode->GetSelection(); clangd_ = clangd->GetValue(); compilerC_ = compilerC->GetValue();
    compilerCpp_ = compilerCpp->GetValue();
    standardC_ = standardC->GetSelection() == 0 ? wxString() : standardC->GetStringSelection();
    standardCpp_ = standardCpp->GetSelection() == 0 ? wxString() : standardCpp->GetStringSelection();
    flagsC_ = flagsC->GetValue(); flagsCpp_ = flagsCpp->GetValue(); addIncludes_ = includes->GetValue();
    filterOptions_.wordStartOnly = wordStarts->GetValue(); filterOptions_.allowTypos = typos->GetValue();
    suggestInComments_ = comments->GetValue(); suggestInStrings_ = strings->GetValue(); Save();
    // Reopen the config after Save(), so the two independent wxConfig objects
    // do not overwrite each other's changes from stale in-memory copies.
    EDITOR_CONFIG(runOutputConfig);
    runOutputConfig.Write(wxS("/Run/Mode"), static_cast<long>(runLocation->GetSelection()));
    runOutputConfig.Write(wxS("/Run/ExitMode"), static_cast<long>(exitChoice->GetSelection()));
    runOutputConfig.Write(wxS("/Run/BuildLimit"), static_cast<long>(buildSize->GetValue()) * 1024);
    runOutputConfig.Write(wxS("/Run/OutputLimit"), static_cast<long>(outputSize->GetValue()) * 1024);
    runOutputConfig.Write(wxS("/Run/CArguments"), runArgsC->GetValue());
    runOutputConfig.Write(wxS("/Run/CppArguments"), runArgsCpp->GetValue()); runOutputConfig.Flush();
    Stop(); retryCount_ = 0; if (mode_ != 2 && SupportsService()) Start(); else UpdateStatus();
}
