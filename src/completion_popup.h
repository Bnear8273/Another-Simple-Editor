#pragma once

class wxStyledTextCtrl;

// Ensures a newly shown completion list is positioned near the caret. Returns
// false if the native list cannot safely be positioned on the current backend.
bool PositionCompletionPopup(wxStyledTextCtrl& editor);
