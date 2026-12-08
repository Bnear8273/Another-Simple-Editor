#pragma once

#include <wx/config.h>
#include <wx/log.h>

// Settings are stored through wxConfig, which uses the Windows registry. A
// restricted process may not be allowed to read or write there, and wxWidgets
// reports that with wxLogError, which shows a modal dialog by default.
//
// Use this macro instead of constructing wxConfig directly: it declares the
// config object and a wxLogNull for the enclosing scope so that a failure never
// interrupts the user. Missing settings simply fall back to their defaults.
#define EDITOR_CONFIG(variable)      \
    wxLogNull variable##LogSilencer; \
    wxConfig variable(wxS("SingleCode"))
