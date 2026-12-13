#pragma once

#include <wx/string.h>
#include <functional>
#include <memory>
#include <vector>

class wxStyledTextCtrl;

// A persistent native window: changing candidates never remaps the popup.
class CompletionPopup {
public:
    CompletionPopup(wxStyledTextCtrl* editor, std::function<void(int)> accept);
    ~CompletionPopup();
    bool Update(const std::vector<wxString>& labels, int prefixStart);
    void Reposition(int prefixStart);
    void Hide();
    bool Active() const;
    bool OwnsFocus() const;
    int Selected() const;
    void MoveSelection(int amount);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
