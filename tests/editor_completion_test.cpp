#include "../src/editor_frame.h"

#include <wx/app.h>
#include <wx/listbox.h>
#include <wx/stc/stc.h>
#include <wx/timer.h>
#include <wx/uiaction.h>
#include <gtk/gtk.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#if wxUSE_UIACTIONSIMULATOR
namespace {
bool waylandPositionTest = false;
bool rapidSelectionTest = false;
bool memberCompletionTest = false;
bool tokenContextTest = false;
bool standardLibraryTest = false;
bool rankingTest = false;
bool rankingManualTest = false;
bool headerCompletionTest = false;
bool headerRapidTest = false;
bool variadicParametersTest = false;
bool realPrintfTest = false;
bool noVariadicArgsTest = false;
bool PopupShown(wxWindow* frame) {
    GList* windows = gtk_window_list_toplevels();
    bool found = false;
    for (GList* item = windows; item; item = item->next) {
        auto* widget = GTK_WIDGET(item->data);
        if (GTK_IS_WINDOW(widget) && gtk_window_get_window_type(GTK_WINDOW(widget)) == GTK_WINDOW_POPUP &&
            gtk_window_get_transient_for(GTK_WINDOW(widget)) == GTK_WINDOW(frame->GetHandle()) && gtk_widget_get_mapped(widget)) {
            found = true; break;
        }
    }
    g_list_free(windows);
    return found;
}
wxWindow* FindControl(wxWindow* parent, const wxClassInfo* type) {
    if (parent->IsKindOf(type)) return parent;
    for (auto* child : parent->GetChildren())
        if (auto* found = FindControl(child, type)) return found;
    return nullptr;
}

class EditorCompletionTest final : public wxApp {
    EditorFrame* frame_ = nullptr;
    wxStyledTextCtrl* editor_ = nullptr;
    wxTimer timer_{this};
    wxUIActionSimulator input_;
    int phase_ = 0, ticks_ = 0, total_ = 0, result_ = 1;
    bool popupBeforeEnter_ = false;
    int popupUnmaps_ = 0;

    void Finish(int result, const char* message) {
        result_ = result;
        std::fprintf(stderr, "%s\n", message);
        timer_.Stop();
        ExitMainLoop();
    }
    void Tick(wxTimerEvent&) {
        ++ticks_; ++total_;
        if (total_ > 150) { Finish(1, "FAIL: editor interaction timed out"); return; }
        switch (phase_) {
        case 0:
            if (frame_->GetStatusBar()->GetStatusText(1) != "clangd ready") {
                if (ticks_ > 100) Finish(77, "SKIP: clangd completion is unavailable or disabled");
                return;
            }
            if (variadicParametersTest) {
                editor_->SetText(realPrintfTest ? "#include <stdio.h>\nint main () { pri" : "int main () { pri");
                editor_->GotoPos(editor_->GetTextLength()); editor_->SetFocus();
                phase_ = 40; ticks_ = 0; return;
            }
            if (headerCompletionTest) {
                editor_->SetText("#include "); editor_->GotoPos(editor_->GetTextLength()); editor_->SetFocus();
                phase_ = 32; ticks_ = 0; return;
            }
            if (rankingTest) {
                editor_->SetText("void f() { r"); editor_->GotoPos(editor_->GetTextLength()); editor_->SetFocus();
                phase_ = 30; ticks_ = 0; return;
            }
            if (standardLibraryTest) {
                editor_->SetText("#include <iostream>\nint main() { std::cou");
                editor_->GotoPos(editor_->GetTextLength()); editor_->SetFocus();
                phase_ = 22; ticks_ = 0; return;
            }
            if (tokenContextTest) {
                editor_->SetText("// ret"); editor_->GotoPos(editor_->GetTextLength()); editor_->SetFocus();
                phase_ = 14; ticks_ = 0; return;
            }
            if (memberCompletionTest) {
                editor_->SetText("struct S { int value; };\nvoid f() { S s; s");
                editor_->GotoPos(editor_->GetTextLength()); editor_->SetFocus();
                phase_ = 8; ticks_ = 0; return;
            }
            if (waylandPositionTest) {
                editor_->SetText("int main () {\n    ret\n}");
                editor_->GotoPos(editor_->PositionFromLine(1) + 7);
                editor_->SetFocus();
                phase_ = 4; ticks_ = 0;
                return;
            }
            editor_->SetText("int main () ");
            editor_->GotoPos(editor_->GetTextLength());
            editor_->SetFocus();
            phase_ = 1; ticks_ = 0;
            break;
        case 1:
            if (ticks_ < 3) return;
            if (!input_.Char('[', wxMOD_SHIFT)) { Finish(1, "FAIL: could not type opening brace"); return; }
            phase_ = 2; ticks_ = 0;
            break;
        case 2:
            if (ticks_ < 25) return;
            if (editor_->GetText() != "int main () {}") { Finish(1, "FAIL: brace pair was not inserted"); return; }
            popupBeforeEnter_ = PopupShown(frame_);
            if (!input_.Char(WXK_RETURN)) { Finish(1, "FAIL: could not type Enter"); return; }
            phase_ = 3; ticks_ = 0;
            break;
        case 4: {
            if (ticks_ < 10) return;
            if (!PopupShown(frame_)) {
                if (ticks_ > 60) Finish(1, "FAIL: no completion list for ret");
                return;
            }
            GtkWidget* frameWidget = GTK_WIDGET(frame_->GetHandle());
            GtkWidget* editorWidget = GTK_WIDGET(editor_->GetHandle());
            gint editorX = 0, editorY = 0;
            if (!GTK_IS_WINDOW(frameWidget) ||
                !gtk_widget_translate_coordinates(editorWidget, frameWidget, 0, 0, &editorX, &editorY)) {
                Finish(1, "FAIL: unable to inspect native editor window"); return;
            }
            const wxSize editorSize = editor_->GetClientSize();
            GList* windows = gtk_window_list_toplevels();
            bool found = false, intersects = false;
            int popupX = 0, popupY = 0;
            for (GList* item = windows; item; item = item->next) {
                auto* widget = GTK_WIDGET(item->data);
                if (!GTK_IS_WINDOW(widget) || gtk_window_get_window_type(GTK_WINDOW(widget)) != GTK_WINDOW_POPUP ||
                    gtk_window_get_transient_for(GTK_WINDOW(widget)) != GTK_WINDOW(frameWidget) ||
                    !gtk_widget_get_mapped(widget)) continue;
                GdkWindow* window = gtk_widget_get_window(widget);
                if (!window) continue;
                int width = 0, height = 0;
                gdk_window_get_geometry(window, &popupX, &popupY, &width, &height);
                found = true;
                intersects = popupX < editorX + editorSize.x && popupX + width > editorX &&
                             popupY < editorY + editorSize.y && popupY + height > editorY;
                if (intersects) break;
            }
            g_list_free(windows);
            if (!found) { Finish(1, "FAIL: native completion popup is not mapped"); return; }
            if (!intersects) {
                std::fprintf(stderr, "FAIL: completion popup (%d,%d) is outside the editor (%d,%d %dx%d)\n",
                    popupX, popupY, editorX, editorY, editorSize.x, editorSize.y);
                Finish(1, "FAIL: completion popup is not visible near the editor");
            } else Finish(0, "PASS: Wayland completion popup is positioned over the editor");
            break;
        }
        case 3: {
            if (ticks_ < 5) return;
            wxString actual = editor_->GetText();
            actual.Replace("\r\n", "\n");
            if (actual != "int main () {\n    \n}" || popupBeforeEnter_) {
                std::fprintf(stderr, "FAIL: Enter after paired brace: popup=%d, text=[%s]\n", popupBeforeEnter_, actual.utf8_str().data());
                Finish(1, "FAIL: expected an indented newline inside the braces");
            } else {
                if (!input_.Text("ret")) { Finish(1, "FAIL: could not type completion prefix"); return; }
                phase_ = 5; ticks_ = 0;
            }
            break;
        }
        case 5:
            if (ticks_ < 10) return;
            if (!PopupShown(frame_)) {
                if (ticks_ > 60) Finish(1, "FAIL: no completion list after typing ret");
                return;
            }
            {
                GtkWidget* frameWidget = GTK_WIDGET(frame_->GetHandle());
                GList* windows = gtk_window_list_toplevels();
                GtkWidget* popup = nullptr;
                for (GList* item = windows; item; item = item->next) {
                    GtkWidget* widget = GTK_WIDGET(item->data);
                    if (GTK_IS_WINDOW(widget) && gtk_window_get_window_type(GTK_WINDOW(widget)) == GTK_WINDOW_POPUP &&
                        gtk_window_get_transient_for(GTK_WINDOW(widget)) == GTK_WINDOW(frameWidget) && gtk_widget_get_mapped(widget)) {
                        popup = widget; break;
                    }
                }
                g_list_free(windows);
                if (!popup) { Finish(1, "FAIL: completion popup is not mapped"); return; }
                g_signal_connect(popup, "unmap", G_CALLBACK(+[](GtkWidget*, gpointer data) {
                    ++*static_cast<int*>(data);
                }), &popupUnmaps_);
                editor_->SetFocus();
                if (!input_.Char('u')) { Finish(1, "FAIL: could not extend prefix"); return; }
                if (rapidSelectionTest) {
                    if (!input_.Char(WXK_RETURN)) { Finish(1, "FAIL: could not accept completion"); return; }
                    phase_ = 6;
                } else phase_ = 7;
                ticks_ = 0;
            }
            break;
        case 40: {
            auto* list = wxDynamicCast(FindControl(editor_, wxCLASSINFO(wxListBox)), wxListBox);
            if (!PopupShown(frame_) || !list || !list->GetStringSelection().Contains("printf")) {
                if (ticks_ > 60) Finish(1, "FAIL: no printf completion");
                return;
            }
            editor_->SetFocus(); input_.Char(WXK_RETURN); phase_ = 41; ticks_ = 0; break;
        }
        case 41:
            if (ticks_ < 5) return;
            if (!editor_->GetSelectedText().Contains("format") || editor_->GetSelectedText().Contains("...") || editor_->GetSelectedText().Contains(",")) {
                std::fprintf(stderr, "Selected: [%s]\n", editor_->GetSelectedText().utf8_str().data());
                Finish(1, "FAIL: first printf argument was not selected alone"); return;
            }
            input_.Text("fmt"); phase_ = 42; ticks_ = 0; break;
        case 42:
            if (ticks_ < 5) return;
            editor_->SetFocus(); input_.Char(WXK_TAB); phase_ = 43; ticks_ = 0; break;
        case 43:
            if (ticks_ < 5) return;
            if (editor_->GetSelectedText() != "...") { Finish(1, "FAIL: variadic argument was not selected alone"); return; }
            if (noVariadicArgsTest) input_.Char(WXK_BACK); else input_.Text("x");
            phase_ = 44; ticks_ = 0; break;
        case 44:
            if (ticks_ < 5) return;
            editor_->SetFocus();
            if (PopupShown(frame_)) { input_.Char(WXK_ESCAPE); phase_ = 46; }
            else { input_.Char(WXK_TAB); phase_ = 45; }
            ticks_ = 0; break;
        case 46:
            if (ticks_ < 3) return;
            input_.Char(WXK_TAB); phase_ = 45; ticks_ = 0; break;
        case 45:
            if (ticks_ < 5) return;
            if (!editor_->GetText().EndsWith(noVariadicArgsTest ? "int main () { printf(fmt)" : "int main () { printf(fmt, x)") || editor_->GetCurrentPos() != editor_->GetTextLength()) {
                std::fprintf(stderr, "Text: [%s] caret=%d\n", editor_->GetText().utf8_str().data(), editor_->GetCurrentPos());
                Finish(1, "FAIL: printf arguments or final caret position"); return;
            }
            Finish(0, "PASS: printf arguments are separate and final caret is after parenthesis"); break;
        case 32:
            if (ticks_ < 3) return;
            editor_->SetFocus();
            if (!input_.Char(',', wxMOD_SHIFT)) { Finish(1, "FAIL: could not type include trigger"); return; }
            if (headerRapidTest) { input_.Char('i'); phase_ = 34; } else phase_ = 33;
            ticks_ = 0; break;
        case 33:
            if (!PopupShown(frame_)) { if (ticks_ > 80) Finish(1, "FAIL: no header list after trigger"); return; }
            editor_->SetFocus(); input_.Char('i'); phase_ = 34; ticks_ = 0; break;
        case 34: {
            auto* list = wxDynamicCast(FindControl(editor_, wxCLASSINFO(wxListBox)), wxListBox);
            if (PopupShown(frame_) && list) {
                for (unsigned i = 0; i < list->GetCount(); ++i) {
                    if (list->GetString(i).Contains("iostream")) { Finish(0, "PASS: standard header candidate"); return; }
                }
            }
            if (ticks_ > 80) {
                std::fprintf(stderr, "shown=%d count=%u text=%s\n", PopupShown(frame_), list ? list->GetCount() : 0, editor_->GetText().utf8_str().data());
                if (list) for (unsigned i = 0; i < list->GetCount() && i < 10; ++i) std::fprintf(stderr, "candidate %s\n", list->GetString(i).utf8_str().data());
                Finish(1, "FAIL: standard header candidate missing");
            }
            return;
        }
        case 30: {
            auto* list = wxDynamicCast(FindControl(editor_, wxCLASSINFO(wxListBox)), wxListBox);
            if (!PopupShown(frame_) || !list || !list->GetStringSelection().Contains("readTheValue")) {
                if (ticks_ > 60) Finish(1, "FAIL: initial candidate was not selected");
                return;
            }
            editor_->SetFocus();
            if (rankingManualTest) { input_.Char(WXK_DOWN); input_.Char(WXK_UP); }
            input_.Text("et"); phase_ = 31; ticks_ = 0; break;
        }
        case 31: {
            if (ticks_ < 10) return;
            auto* list = wxDynamicCast(FindControl(editor_, wxCLASSINFO(wxListBox)), wxListBox);
            const wxString expected = rankingManualTest ? "readTheValue" : "return";
            if (!PopupShown(frame_) || !list || !list->GetStringSelection().Contains(expected)) {
                if (ticks_ > 60) Finish(1, "FAIL: candidate selection after typing");
                return;
            }
            Finish(0, "PASS: highest scoring candidate selected after typing"); break;
        }
        case 14:
            if (ticks_ < 15) return;
            if (PopupShown(frame_)) { Finish(1, "FAIL: automatic completion appeared in comment"); return; }
            editor_->SetFocus();
            if (!input_.Char(WXK_SPACE, wxMOD_CONTROL)) { Finish(1, "FAIL: could not request manual completion"); return; }
            phase_ = 15; ticks_ = 0; break;
        case 15:
            if (!PopupShown(frame_)) { if (ticks_ > 40) Finish(1, "FAIL: manual completion unavailable in comment"); return; }
            editor_->SetFocus(); input_.Char(WXK_ESCAPE);
            phase_ = 16; ticks_ = 0; break;
        case 16:
            if (ticks_ < 3) return;
            editor_->SetText("const char* s = \"ret\";");
            editor_->GotoPos(editor_->GetTextLength() - 2); editor_->SetFocus();
            phase_ = 17; ticks_ = 0; break;
        case 17:
            if (ticks_ < 15) return;
            if (PopupShown(frame_)) { Finish(1, "FAIL: automatic completion appeared in string"); return; }
            editor_->SetFocus();
            if (!input_.Char(WXK_SPACE, wxMOD_CONTROL)) { Finish(1, "FAIL: could not request manual string completion"); return; }
            phase_ = 18; ticks_ = 0; break;
        case 18:
            if (!PopupShown(frame_)) { if (ticks_ > 40) Finish(1, "FAIL: manual completion unavailable in string"); return; }
            editor_->SetFocus(); input_.Char(WXK_ESCAPE); phase_ = 19; ticks_ = 0; break;
        case 19:
            if (ticks_ < 3) return;
            editor_->SetText("#include \"\""); editor_->GotoPos(editor_->GetTextLength() - 1); editor_->SetFocus();
            phase_ = 20; ticks_ = 0; break;
        case 20:
            if (!PopupShown(frame_)) { if (ticks_ > 40) Finish(1, "FAIL: quoted include trigger unavailable"); return; }
            editor_->SetFocus(); input_.Text("ret"); phase_ = 21; ticks_ = 0; break;
        case 21:
            if (ticks_ < 15) return;
            if (!PopupShown(frame_)) { Finish(1, "FAIL: include completion did not survive typing"); return; }
            Finish(0, "PASS: automatic, manual and include completion in comments and strings"); break;
        case 22: {
            auto* list = wxDynamicCast(FindControl(editor_, wxCLASSINFO(wxListBox)), wxListBox);
            if (PopupShown(frame_) && list) {
                for (unsigned i = 0; i < list->GetCount(); ++i) {
                    if (list->GetString(i).Contains("cout")) { Finish(0, "PASS: standard library cout candidate"); return; }
                }
            }
            if (ticks_ > 100) Finish(1, "FAIL: standard library cout candidate missing");
            return;
        }
        case 8:
            if (ticks_ < 15) return;
            editor_->SetFocus();
            if (PopupShown(frame_) && !input_.Char(WXK_ESCAPE)) { Finish(1, "FAIL: could not dismiss initial completion"); return; }
            phase_ = 12; ticks_ = 0; break;
        case 12:
            if (ticks_ < 3) return;
            editor_->SetFocus();
            if (!input_.Char('.')) { Finish(1, "FAIL: could not type member trigger"); return; }
            phase_ = 13; ticks_ = 0; break;
        case 13:
            if (ticks_ < 3) return;
            if (!editor_->GetText().EndsWith("s.")) { Finish(1, "FAIL: member trigger was not inserted"); return; }
            phase_ = 9; ticks_ = 0; break;
        case 9:
            if (!PopupShown(frame_)) {
                if (ticks_ > 60) Finish(1, "FAIL: no completion for member trigger");
                return;
            }
            editor_->SetFocus();
            if (!input_.Text("val")) { Finish(1, "FAIL: could not type member prefix"); return; }
            phase_ = 10; ticks_ = 0; break;
        case 10: {
            if (ticks_ < 10) return;
            auto* list = wxDynamicCast(FindControl(editor_, wxCLASSINFO(wxListBox)), wxListBox);
            if (!PopupShown(frame_) || !list || !list->GetStringSelection().Contains("value")) {
                if (ticks_ > 60) {
                    std::fprintf(stderr, "text=[%s] shown=%d list=%p selected=[%s]\n", editor_->GetText().utf8_str().data(), PopupShown(frame_), static_cast<void*>(list), list ? list->GetStringSelection().utf8_str().data() : "");
                    Finish(1, "FAIL: expected value member completion");
                }
                return;
            }
            editor_->SetFocus();
            if (!input_.Char(WXK_RETURN)) { Finish(1, "FAIL: could not accept member completion"); return; }
            phase_ = 11; ticks_ = 0; break;
        }
        case 11:
            if (ticks_ < 5) return;
            if (!editor_->GetText().Contains("s.value")) { Finish(1, "FAIL: member completion inserted wrong text"); return; }
            Finish(0, "PASS: member trigger and completion"); break;
        case 7:
            if (ticks_ < 15) return;
            if (popupUnmaps_) { Finish(1, "FAIL: completion popup disappeared while typing"); return; }
            if (!PopupShown(frame_)) { Finish(1, "FAIL: no completion after extending prefix"); return; }
            editor_->SetFocus();
            if (!input_.Char(WXK_RETURN)) { Finish(1, "FAIL: could not accept completion"); return; }
            phase_ = 6; ticks_ = 0;
            break;
        case 6:
            if (ticks_ < 5) return;
            if (!editor_->GetText().Contains("return")) {
                if (ticks_ < 60) return;
                std::fprintf(stderr, "Actual text: %s\n", editor_->GetText().utf8_str().data());
                Finish(1, "FAIL: Enter did not insert the selected completion");
            }
            else Finish(0, "PASS: brace newline and visible completion selection");
            break;
        }
    }
public:
    bool OnInit() override {
        wxLog::SetActiveTarget(new wxLogStderr);
        bool wayland = false;
#ifdef GDK_WINDOWING_WAYLAND
        wayland = GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default());
#endif
        if (waylandPositionTest != wayland) {
            result_ = 77; CallAfter([this] { ExitMainLoop(); }); return true;
        }
        frame_ = new EditorFrame;
        editor_ = wxDynamicCast(FindControl(frame_, wxCLASSINFO(wxStyledTextCtrl)), wxStyledTextCtrl);
        auto* choice = wxDynamicCast(FindControl(frame_, wxCLASSINFO(wxChoice)), wxChoice);
        if (!editor_ || !choice) return false;
        frame_->Show();
        choice->SetSelection(2);
        wxCommandEvent event(wxEVT_CHOICE, choice->GetId());
        event.SetEventObject(choice);
        choice->GetEventHandler()->ProcessEvent(event);
        Bind(wxEVT_TIMER, &EditorCompletionTest::Tick, this, timer_.GetId());
        timer_.Start(100);
        return true;
    }
    int OnRun() override { wxApp::OnRun(); return result_; }
};
}
wxIMPLEMENT_APP_NO_MAIN(EditorCompletionTest);
int main(int argc, char** argv) {
#ifdef __WXGTK__
    if (!std::getenv("DISPLAY") && !std::getenv("WAYLAND_DISPLAY")) return 77;
#endif
    // Keep the real user configuration out of these tests: tab width and other
    // editor settings must not change the expected text and indentation.
    char configPath[] = "/tmp/ase-completion-test-XXXXXX";
    if (!mkdtemp(configPath)) return 1;
    setenv("HOME", configPath, 1);
    setenv("XDG_CONFIG_HOME", configPath, 1);
    waylandPositionTest = argc > 1 && std::strcmp(argv[1], "wayland-position") == 0;
    rapidSelectionTest = argc > 1 && std::strcmp(argv[1], "rapid-selection") == 0;
    memberCompletionTest = argc > 1 && std::strcmp(argv[1], "member-completion") == 0;
    tokenContextTest = argc > 1 && std::strcmp(argv[1], "token-context") == 0;
    standardLibraryTest = argc > 1 && std::strcmp(argv[1], "standard-library") == 0;
    noVariadicArgsTest = argc > 1 && std::strcmp(argv[1], "real-printf-no-extra") == 0;
    realPrintfTest = noVariadicArgsTest || (argc > 1 && std::strcmp(argv[1], "real-printf-parameters") == 0);
    variadicParametersTest = realPrintfTest || (argc > 1 && std::strcmp(argv[1], "variadic-parameters") == 0);
    headerRapidTest = argc > 1 && std::strcmp(argv[1], "header-rapid") == 0;
    headerCompletionTest = headerRapidTest || (argc > 1 && std::strcmp(argv[1], "header-completion") == 0);
    rankingManualTest = argc > 1 && std::strcmp(argv[1], "ranking-manual") == 0;
    rankingTest = rankingManualTest || (argc > 1 && std::strcmp(argv[1], "ranking") == 0);
    int appArgc = 1;
    const int result = wxEntry(appArgc, argv);
    std::error_code error;
    std::filesystem::remove_all(configPath, error);
    return result;
}
#else
int main() { return 77; }
#endif
