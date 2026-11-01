#include "../src/lsp_session.h"

#include <wx/app.h>
#include <wx/filename.h>
#include <wx/timer.h>
#include <chrono>
#include <cstdio>

namespace {
wxString python, server;
using Clock = std::chrono::steady_clock;
const char* const cases[] = {"completion-first", "analysis-first", "cancel", "change", "still-empty", "trigger-context", "incomplete-context"};
const std::string text = "#include <iostream>\nvoid f() { std::cou";

class SessionTestApp final : public wxAppConsole {
    lsp::Session session_;
    wxTimer timer_{this};
    Clock::time_point started_, settled_;
    std::size_t scenario_ = 0;
    int callbacks_ = 0, result_ = 1;
    bool requested_ = false, settling_ = false, invalid_ = false;

    bool StartCase() {
        callbacks_ = 0; requested_ = settling_ = invalid_ = false;
        started_ = Clock::now();
        wxArrayString command;
        command.Add(python); command.Add(server); command.Add(wxString::FromUTF8(cases[scenario_]));
        return session_.Start(command, wxFileName(server).GetPath(), "file:///completion-test.cpp", "cpp", text);
    }
    void Fail(const char* reason) {
        std::fprintf(stderr, "FAIL %s: %s\n%s", cases[scenario_], reason, session_.DrainErrors().c_str());
        timer_.Stop(); session_.Stop(); ExitMainLoop();
    }
    void Tick(wxTimerEvent&) {
        session_.Poll();
        if (invalid_) { Fail("unexpected completion result or repeated retry"); return; }
        if (session_.GetState() == lsp::Session::State::Failed) { Fail("server failed"); return; }
        if (!requested_ && session_.GetState() == lsp::Session::State::Ready) {
            if (!session_.IsCompletionTrigger(".") || !session_.IsCompletionTrigger(":") ||
                session_.IsCompletionTrigger("{") || session_.IsCompletionTrigger("")) {
                Fail("incorrect completion trigger capabilities"); return;
            }
            requested_ = true;
            auto kind = scenario_ == 5 ? lsp::CompletionTriggerKind::TriggerCharacter :
                        scenario_ == 6 ? lsp::CompletionTriggerKind::Incomplete : lsp::CompletionTriggerKind::Invoked;
            session_.Complete(text.size(), [this](std::vector<lsp::CompletionItem> items, bool) {
                ++callbacks_;
                if (callbacks_ == 1) {
                    invalid_ = !items.empty();
                    if (scenario_ == 2) session_.CancelCompletion();
                    if (scenario_ == 3) session_.Change(text + " ");
                    if (scenario_ == 2 || scenario_ == 3) { settling_ = true; settled_ = Clock::now(); }
                } else if (callbacks_ == 2 && scenario_ != 2 && scenario_ != 3) {
                    invalid_ = scenario_ == 4 ? !items.empty() : (items.size() != 1 || items[0].label != "cout");
                    settling_ = true; settled_ = Clock::now();
                } else invalid_ = true;
            }, kind, scenario_ == 5 ? "." : "");
        }
        if (settling_ && Clock::now() - settled_ > std::chrono::milliseconds(200)) {
            const int expected = (scenario_ == 2 || scenario_ == 3) ? 1 : 2;
            if (callbacks_ != expected) { Fail("wrong number of callbacks"); return; }
            std::fprintf(stderr, "PASS %s\n", cases[scenario_]);
            session_.Stop();
            if (++scenario_ == sizeof(cases) / sizeof(cases[0])) {
                timer_.Stop(); result_ = 0; ExitMainLoop();
            } else if (!StartCase()) Fail("could not start fixture");
        } else if (Clock::now() - started_ > std::chrono::seconds(4)) Fail("completion did not refresh after analysis");
    }
public:
    bool OnInit() override {
        Bind(wxEVT_TIMER, &SessionTestApp::Tick, this, timer_.GetId());
        if (!StartCase()) return false;
        timer_.Start(10); return true;
    }
    int OnRun() override { wxAppConsole::OnRun(); return result_; }
};
}
wxIMPLEMENT_APP_NO_MAIN(SessionTestApp);
int main(int argc, char** argv) {
    if (argc != 3) return 2;
    python = wxString::FromUTF8(argv[1]); server = wxString::FromUTF8(argv[2]);
    int appArgc = 1;
    return wxEntry(appArgc, argv);
}
