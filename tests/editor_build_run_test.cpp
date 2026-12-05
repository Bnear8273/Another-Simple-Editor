#include <wx/wx.h>
#include <wx/app.h>
#include <wx/config.h>
#include <wx/stc/stc.h>
#include <wx/notebook.h>
#include <wx/splitter.h>
#include <wx/uiaction.h>
#include <wx/timer.h>
#include <wx/evtloop.h>
#include "../src/editor_frame.h"
#include "../src/build_run.h"
#include "../src/build_config.h"
#include <cstdio>
#include <vector>
#include <filesystem>
#include <cstdlib>

class BuildRunTest final : public wxApp {
    EditorFrame* frame = nullptr;
    wxStyledTextCtrl *editor = nullptr, *build = nullptr, *run = nullptr;
    wxTimer timer{this};
    wxString source;
    int phase = -1, ticks = 0, result = 1;
    int initialSash = 0, draggedHeight = 0;
    wxSplitterWindow* splitter = nullptr;
    wxWindow* runDialog = nullptr;
    wxUIActionSimulator mouse;
    void Find(wxWindow* window, std::vector<wxStyledTextCtrl*>& result) {
        if (auto* control = dynamic_cast<wxStyledTextCtrl*>(window)) result.push_back(control);
        for (auto* child : window->GetChildren()) Find(child, result);
    }
    void Fail(const char* reason) { std::fprintf(stderr, "FAIL: %s; phase=%d\nbuild=%s\nrun=%s\n", reason, phase, build->GetText().ToUTF8().data(), run->GetText().ToUTF8().data()); result = 1; timer.Stop(); wxEventLoopBase::GetActive()->Exit(1); }
    void Tick(wxTimerEvent&) {
        if (++ticks > 500) { Fail("timed out"); return; }
        switch (phase) {
        case -1: {
            if (ticks < 10) break;
            initialSash = splitter->GetSashPosition();
            const auto start = splitter->ClientToScreen(wxPoint(splitter->GetClientSize().x / 2, initialSash + 2));
            if (!mouse.MouseDragDrop(start, start - wxPoint(0, 90))) { Fail("could not drag output divider"); return; }
            phase = -2; break;
        }
        case -2: {
            if (ticks < 20) break;
            if (splitter->GetSashPosition() > initialSash - 40) { Fail("dragging did not resize output"); return; }
            draggedHeight = splitter->GetClientSize().y - splitter->GetSashPosition();
            auto* close = wxWindow::FindWindowByLabel("Close", build->GetParent());
            if (!close) { Fail("build output close button unavailable"); return; }
            wxCommandEvent click(wxEVT_BUTTON, close->GetId()); click.SetEventObject(close); close->GetEventHandler()->ProcessEvent(click);
            if (splitter->IsSplit()) { Fail("output did not close"); return; }
            frame->buildRun_->ShowOutputs();
            const int reopenedHeight = splitter->GetClientSize().y - splitter->GetSashPosition();
            if (!splitter->IsSplit() || std::abs(reopenedHeight - draggedHeight) > 10) { Fail("output height was not restored"); return; }
            phase = 0; break;
        }
        case 0:
            editor->SetText("#include <stdio.h>\nint main(void) { int n; if (scanf(\"%d\", &n) == 1) printf(\"value=%d\\n\", n); return 0; }\n");
            frame->filePath_ = source; frame->syntaxLanguage_ = SyntaxLanguage::Cpp; frame->manualLanguageSelection_ = true;
            frame->buildRun_->Start(true); phase = 1; break;
        case 1:
            if (!run->IsShownOnScreen()) break;
            if (run->GetReadOnly()) { Fail("run input is read-only"); return; }
            run->AddText("42");
            { wxKeyEvent enter(wxEVT_KEY_DOWN); enter.m_keyCode = WXK_RETURN; enter.SetEventObject(run); run->GetEventHandler()->ProcessEvent(enter); }
            phase = 2; break;
        case 2:
            if (!run->GetText().Contains("value=42")) break;
            editor->SetText("int main() { missing_symbol; }\n");
            frame->buildRun_->Start(false); phase = 3; break;
        case 3:
            if (!build->GetText().Contains("Build finished")) break;
            if (!build->GetText().Contains("missing_symbol")) { Fail("compiler error not displayed"); return; }
            editor->SetIndicatorCurrent(8);
            if (!editor->IndicatorValueAt(8, editor->FindText(0, editor->GetTextLength(), "missing_symbol"))) { Fail("compiler error not marked"); return; }
            editor->AppendText("\n");
            if (editor->IndicatorValueAt(8, editor->FindText(0, editor->GetTextLength(), "missing_symbol"))) { Fail("stale diagnostic remains"); return; }
            {
                FileBuildConfig settings; settings.standard = wxS("c++17"); settings.arguments = wxS("a b");
                BuildConfigStore::SetFile(source, SyntaxLanguage::Cpp, settings);
                const auto saved = BuildConfigStore::File(source, SyntaxLanguage::Cpp);
                if (!saved.standard || *saved.standard != wxS("c++17") || !saved.arguments || *saved.arguments != wxS("a b")) { Fail("file settings did not persist"); return; }
                wxConfig config(wxS("SingleCode")); config.Write(wxS("/Run/Mode"), 1L); config.Flush();
            }
            editor->SetText("#include <stdio.h>\nint main(){ while(getchar()!=EOF){} puts(\"EOF-received\"); }\n");
            frame->buildRun_->Start(true); phase = 4; break;
        case 4:
            if (!run->IsShownOnScreen() || !run->GetParent()->GetParent()->IsKindOf(CLASSINFO(wxDialog))) break;
            run->AddText("discard-me");
            { wxKeyEvent eof(wxEVT_KEY_DOWN); eof.m_keyCode = 'D'; eof.SetControlDown(true); eof.SetEventObject(run); run->GetEventHandler()->ProcessEvent(eof); }
            phase = 5; break;
        case 5:
            if (!run->GetText().Contains("EOF-received")) break;
            if (run->GetText().Contains("discard-me")) { Fail("EOF did not discard unsent input"); return; }
            {
                wxConfig config(wxS("SingleCode")); config.Write(wxS("/Run/Mode"), 0L); config.Flush();
            }
            frame->buildRun_->ShowOutputs();
            if (run->GetParent()->GetParent()->IsKindOf(CLASSINFO(wxDialog))) { Fail("could not return to bottom panel"); return; }
            editor->SetText("int main() { bad_name; }\n"); frame->buildRun_->Start(true);
            if (run->IsShownOnScreen()) { Fail("old run output remained visible while compiling"); return; }
            phase = 6; break;
        case 6:
            if (!build->GetText().Contains("Build finished")) break;
            if (!build->GetText().Contains("bad_name") || run->IsShownOnScreen()) { Fail("failed build opened run output"); return; }
            {
                FileBuildConfig settings; settings.standard = wxString(); settings.arguments = wxString::FromUTF8("甲 乙");
                BuildConfigStore::SetFile(source, SyntaxLanguage::C, settings);
            }
            frame->syntaxLanguage_ = SyntaxLanguage::C;
            editor->SetText("#define _DEFAULT_SOURCE\n#include <stdio.h>\n#include <unistd.h>\nint main(int argc, char** argv){ unsigned char u[]={0xe4,0xb8,0xad}; printf(\"%s\", argv[1]); fwrite(u,1,1,stdout); fflush(stdout); usleep(60000); fwrite(u+1,1,2,stdout); fprintf(stderr,\"stderr-check\"); return 3; }\n");
            frame->buildRun_->Start(true); phase = 7; break;
        case 7:
            if (!run->GetText().Contains("Program exited with code 3")) break;
            if (!run->GetText().Contains(wxString::FromUTF8("甲 乙中"))) { Fail("Unicode argument or split output corrupted"); return; }
            {
                const int pos = run->FindText(0, run->GetTextLength(), "stderr-check");
                if (pos < 0 || run->GetStyleAt(pos) != 1) { Fail("stderr was not distinguished"); return; }
            }
            if (!build->GetText().Contains("-std=c")) { Fail("automatic C standard was not detected"); return; }
            editor->SetText("int main(void){ for(;;){} }\n");
            frame->buildRun_->Start(true); phase = 8; break;
        case 8:
            if (!run->IsShownOnScreen()) break;
            {
                auto* stop = dynamic_cast<wxButton*>(wxWindow::FindWindowByLabel("Stop", run->GetParent()));
                if (!stop || !stop->IsEnabled()) break;
                run->AddText(wxString('x', 262144));
                wxKeyEvent enter(wxEVT_KEY_DOWN); enter.m_keyCode = WXK_RETURN; enter.SetEventObject(run); run->GetEventHandler()->ProcessEvent(enter);
                wxCommandEvent click(wxEVT_BUTTON, stop->GetId()); click.SetEventObject(stop); stop->GetEventHandler()->ProcessEvent(click);
            }
            if (!run->GetText().Contains("Program stopped.")) { Fail("stopping program did not update output"); return; }
            {
                wxConfig config(wxS("SingleCode")); config.Write(wxS("/Run/OutputLimit"), 65536L); config.Flush();
            }
            editor->SetText("#include <stdio.h>\nint main(void){ for(int i=0;i<140000;i++) putchar('a'); puts(\"OUTPUT-END\"); }\n");
            frame->buildRun_->Start(true); phase = 9; break;
        case 9:
            if (!run->GetText().Contains("OUTPUT-END")) break;
            if (run->GetTextLength() > 65536) { Fail("run output exceeded configured limit"); return; }
            {
                auto* hint = wxWindow::FindWindowByLabel("Earlier output was truncated.", run->GetParent());
                if (!hint || !hint->IsShown()) { Fail("output truncation was not indicated"); return; }
            }
            {
                wxConfig config(wxS("SingleCode")); config.Write(wxS("/Run/Mode"), 1L); config.Flush();
            }
            editor->SetText("#include <stdio.h>\nint main(void){ for(;;){} }\n");
            frame->buildRun_->Start(true); phase = 10; ticks = 0; break;
        case 10: {
            // Let the new top-level window finish mapping before closing it;
            // closing during the initial map otherwise races with GTK.
            if (ticks < 10) break;
            auto* dialog = run->GetParent()->GetParent();
            if (!run->IsShownOnScreen() || !dialog->IsKindOf(CLASSINFO(wxDialog))) break;
            runDialog = dialog;
            wxCloseEvent close(wxEVT_CLOSE_WINDOW, dialog->GetId());
            close.SetEventObject(dialog);
            dialog->GetEventHandler()->ProcessEvent(close);
            phase = 11; ticks = 0; break;
        }
        case 11:
            if (ticks < 5) break;
            if (!run->GetText().Contains("Program stopped.")) { Fail("closing the run window did not stop the program"); return; }
            if (runDialog && runDialog->IsShown()) { Fail("run window stayed visible after closing"); return; }
            {
                wxConfig config(wxS("SingleCode")); config.Write(wxS("/Run/Mode"), 0L); config.Flush();
            }
            {
                const int view = frame->GetMenuBar()->FindMenu("View");
                if (view == wxNOT_FOUND) { Fail("view menu unavailable"); return; }
                const int output = frame->GetMenuBar()->GetMenu(view)->FindItem("Output");
                if (output == wxNOT_FOUND) { Fail("output menu item unavailable"); return; }
                wxCommandEvent show(wxEVT_MENU, output);
                frame->GetEventHandler()->ProcessEvent(show);
            }
            if (!splitter->IsSplit()) { Fail("view menu did not reopen the output"); return; }
            if (run->GetParent()->GetParent()->IsKindOf(CLASSINFO(wxDialog))) { Fail("run output stayed in the separate window"); return; }
            phase = 12; break;
        case 12: {
            if (ticks < 3) break;
            auto* close = wxWindow::FindWindowByLabel("Close", build->GetParent());
            if (!close) { Fail("build output close button unavailable"); return; }
            wxCommandEvent click(wxEVT_BUTTON, close->GetId());
            click.SetEventObject(close);
            close->GetEventHandler()->ProcessEvent(click);
            if (splitter->IsSplit()) { Fail("closing the output panel left it split"); return; }
            const int view = frame->GetMenuBar()->FindMenu("View");
            const int output = frame->GetMenuBar()->GetMenu(view)->FindItem("Output");
            wxCommandEvent show(wxEVT_MENU, output);
            frame->GetEventHandler()->ProcessEvent(show);
            if (!splitter->IsSplit()) { Fail("view menu did not reopen the closed output panel"); return; }
            phase = 13; ticks = 0; break;
        }
        case 13:
            if (ticks < 5) break;
            {
                auto* notebook = wxDynamicCast(build->GetParent()->GetParent(), wxNotebook);
                if (!splitter->IsSplit() || !notebook || notebook->FindPage(build->GetParent()) == wxNOT_FOUND) {
                    Fail("build output page was not restored"); return;
                }
            }
            std::fprintf(stderr, "PASS: C/C++, input, UTF-8, diagnostics, file settings, window modes, EOF, stop, output limit, window close and view menu\n");
            result = 0; timer.Stop(); wxEventLoopBase::GetActive()->Exit(0); break;
        }
    }
public:
    bool OnInit() override {
        wxConfig config("SingleCode"); config.Write("/Completion/Mode", 2L); config.Write("/Completion/CppStandard", "c++17"); config.Flush();
        source = wxFileName::CreateTempFileName("ase-build-test-");
        if (source.empty()) return false;
        frame = new EditorFrame(); frame->Show(); SetTopWindow(frame);
        std::vector<wxStyledTextCtrl*> controls; Find(frame, controls);
        if (controls.size() < 3) return false;
        const int viewIndex = frame->GetMenuBar()->FindMenu("View");
        if (viewIndex == wxNOT_FOUND || frame->GetMenuBar()->GetMenu(viewIndex)->GetMenuItemCount() != 1 ||
            frame->GetMenuBar()->GetMenu(viewIndex)->FindItem("Output") == wxNOT_FOUND) return false;
        editor = controls[0]; build = controls[1]; run = controls[2];
        const int outputId = frame->GetMenuBar()->GetMenu(viewIndex)->FindItem("Output");
        wxCommandEvent showOutput(wxEVT_MENU, outputId); frame->GetEventHandler()->ProcessEvent(showOutput);
        auto* outputTabs = dynamic_cast<wxNotebook*>(build->GetParent()->GetParent());
        if (!outputTabs || outputTabs->GetPageCount() != 1 || run->IsShownOnScreen()) return false;
        splitter = dynamic_cast<wxSplitterWindow*>(outputTabs->GetParent());
        if (!splitter || !splitter->IsSplit()) return false;
        Bind(wxEVT_TIMER, &BuildRunTest::Tick, this, timer.GetId()); timer.Start(20);
        return true;
    }
    int OnExit() override { if (frame) { frame->editor_->SetSavePoint(); frame->Destroy(); } wxRemoveFile(source); return result; }
};
wxIMPLEMENT_APP_NO_MAIN(BuildRunTest);
int main(int argc, char** argv) {
    char path[] = "/tmp/ase-test-config-XXXXXX";
    if (!mkdtemp(path)) return 1;
    setenv("HOME", path, 1); setenv("XDG_CONFIG_HOME", path, 1);
    const int result = wxEntry(argc, argv);
    std::error_code error; std::filesystem::remove_all(path, error); return result;
}
