#include <wx/wx.h>
#include <wx/config.h>
#include <wx/file.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/statusbr.h>
#include <wx/stdpaths.h>

#include "app_paths.h"
#include "editor_frame.h"

namespace {
// Renders non-ASCII characters as \uXXXX so that the self-test report stays
// readable in any console encoding.
wxString EscapeNonAscii(const wxString& text) {
    wxString escaped;
    for (wxUniChar ch : text) {
        const wxUint32 code = ch.GetValue();
        if (code < 128) {
            escaped << ch;
        } else {
            escaped << wxString::Format(wxS("\\u%04x"), code);
        }
    }
    return escaped;
}

wxString HexBytes(const wxString& text) {
    const wxScopedCharBuffer buffer = text.utf8_str();
    wxString hex;
    for (size_t i = 0; i < buffer.length(); ++i) {
        hex << wxString::Format(wxS("%02x"), static_cast<unsigned char>(buffer.data()[i]));
    }
    return hex;
}

// The editor reports unexpected failures through wxLog, which normally shows a
// modal dialog. Keep them in a log file instead so a restricted environment
// (no registry or temporary directory access) cannot block the user.
class EditorLog final : public wxLog {
public:
    explicit EditorLog(const wxString& path) : file_(path, wxFile::write_append) {}

protected:
    void DoLogRecord(wxLogLevel, const wxString& message, const wxLogRecordInfo&) override {
        // Settings are optional; warn once instead of once per registry access.
        if (message.Contains(wxS("Software\\SingleCode")) ||
            message.Contains(wxS("registry key"))) {
            if (settingsWarned_) return;
            settingsWarned_ = true;
            Write(wxS("settings: configuration storage is not writable; changes will not be saved"));
            return;
        }
        Write(message);
    }

private:
    void Write(const wxString& line) {
        if (!file_.IsOpened()) return;
        file_.Write(line + wxS("\n"));
        file_.Flush();
    }

    wxFile file_;
    bool settingsWarned_ = false;
};
}  // namespace

class EditorApp final : public wxApp {
public:
    bool OnInit() override {
#if defined(__WXMSW__) && wxCHECK_VERSION(3, 3, 0)
        MSWEnableDarkMode(DarkMode_Auto);
#endif
        const wxString executableDir =
            wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
        // Diagnostics go to a file rather than to modal dialogs.
        if (!logInstalled_) {
            logInstalled_ = true;
            wxLog::SetActiveTarget(
                new EditorLog(executableDir + wxS("/another-simple-editor.log")));
        }
        wxLocale::AddCatalogLookupPathPrefix(executableDir + wxS("/locale"));
        wxLocale::AddCatalogLookupPathPrefix(executableDir + wxS("/../share/locale"));

        // Select the translation catalog through wxTranslations instead of
        // wxLocale: wxLocale::Init changes the process C locale, and with a
        // non-English locale MinGW's std::istringstream blocks inside the
        // TextMate theme constructor.
        auto* translations = new wxTranslations();
        translations->SetLanguage(wxLANGUAGE_DEFAULT);
        translations->AddStdCatalog();
        translations->AddCatalog(wxS("another-simple-editor"));
        wxTranslations::Set(translations);
        localeName_ = wxLocale::GetLanguageName(wxLocale::GetSystemLanguage());

        bool selfTest = false;
        wxString reportPath;
        wxString fileToOpen;
        for (int i = 1; i < argc; ++i) {
            const wxString arg = argv[i];
            if (arg == wxS("--self-test")) {
                selfTest = true;
            } else if (arg == wxS("--report") && i + 1 < argc) {
                reportPath = argv[++i];
            } else if (!arg.StartsWith(wxS("-"))) {
                fileToOpen = arg;
            }
        }

        auto* frame = new EditorFrame;
        if (!selfTest) {
            frame->Show();
            if (!fileToOpen.empty()) frame->OpenPath(fileToOpen);
            return true;
        }

        // Windowless smoke test: the frame is constructed but never shown, so
        // nothing appears on the desktop. Report the checks and exit.
        if (reportPath.empty()) {
            reportPath = wxFileName(executableDir, wxS("self-test-report.txt")).GetFullPath();
        }
        CallAfter([this, frame, executableDir, reportPath] {
            selfTest_ = true;
            passed_ = WriteSelfTestReport(*frame, executableDir, reportPath);
            frame->Destroy();
            ExitMainLoop();
        });
        return true;
    }

    int OnRun() override {
        const int code = wxApp::OnRun();
        return selfTest_ ? (passed_ ? 0 : 1) : code;
    }

private:
    bool WriteSelfTestReport(const EditorFrame& frame, const wxString& executableDir,
                             const wxString& reportPath) {
        bool ok = true;
        wxString report;
        report << wxS("self-test: running\n");

        const wxString title = frame.GetTitle();
        report << wxS("title: ") << title << wxS("\n");
        ok = ok && !title.empty();

        const wxSize size = frame.GetSize();
        report << wxS("size: ") << size.x << wxS("x") << size.y << wxS("\n");
        ok = ok && size.x > 0 && size.y > 0;

        const wxMenuBar* menuBar = frame.GetMenuBar();
        const size_t menuCount = menuBar ? menuBar->GetMenuCount() : 0;
        report << wxS("menus: ") << menuCount << wxS("\n");
        ok = ok && menuCount >= 5;

        report << wxS("visible: ") << (frame.IsShown() ? wxS("yes") : wxS("no")) << wxS("\n");
        ok = ok && !frame.IsShown();

        const wxStatusBar* statusBar = frame.GetStatusBar();
        report << wxS("statusbar: ") << (statusBar ? wxS("present") : wxS("missing")) << wxS("\n");
        ok = ok && statusBar != nullptr;

        const wxString grammar = executableDir + wxS("/assets/grammars/rust.tmLanguage.json");
        const bool assets = wxFileExists(grammar);
        report << wxS("assets: ") << (assets ? wxS("found") : wxS("missing")) << wxS("\n");
        ok = ok && assets;

        // Localization checks: these exercise the gettext catalog and the UTF-8
        // handling of source string literals on this platform.
        if (const wxMenu* fileMenu = menuBar ? menuBar->GetMenu(0) : nullptr) {
            wxString labels;
            for (const wxMenuItem* item : fileMenu->GetMenuItems()) {
                if (item->IsSeparator()) continue;
                labels << EscapeNonAscii(item->GetItemLabelText()) << wxS(" | ");
            }
            report << wxS("menu_file: ") << labels << wxS("\n");
        }
        const wxString previewText = _(wxS("Aa Bb 0123 中文"));
        report << wxS("preview_text: ") << EscapeNonAscii(previewText) << wxS("\n");
        report << wxS("locale: ") << localeName_ << wxS("\n");
        const wxString translated = wxGetTranslation(wxS("Another Simple Editor"));
        report << wxS("ui_title: ") << EscapeNonAscii(translated) << wxS("\n");
        report << wxS("ui_title_utf8: ") << HexBytes(translated) << wxS("\n");

        report << wxS("result: ") << (ok ? wxS("ok") : wxS("failed")) << wxS("\n");
        report << CheckWritableState();

        wxFile file;
        if (!file.Create(reportPath, true) && !file.Open(reportPath, wxFile::write)) {
            return false;
        }
        if (!file.Write(report) || !file.Flush()) return false;
        return ok;
    }

    // Reports whether the process may write settings and temporary files.
    // Failures are expected in a restricted environment and stay silent.
    static wxString CheckWritableState() {
        wxString report;

        long stored = 0;
        {
            wxConfig config(wxS("SingleCode"));
            config.Write(wxS("/SelfTest/Tick"), 1L);
            config.Flush();
            config.Read(wxS("/SelfTest/Tick"), &stored, 0L);
        }
        const bool configOk = stored == 1;

        const wxString tempName = CreateEditorTempPath(wxS("ase-selftest-"));
        const bool tempOk = !tempName.empty();
        if (tempOk) wxRemoveFile(tempName);

        report << wxS("config_write: ") << (configOk ? wxS("ok") : wxS("denied")) << wxS("\n");
        report << wxS("temp_create: ") << (tempOk ? wxS("ok") : wxS("denied")) << wxS("\n");
        return report;
    }

    wxString localeName_;
    static inline bool logInstalled_ = false;
    bool selfTest_ = false;
    bool passed_ = false;
};

wxIMPLEMENT_APP(EditorApp);
