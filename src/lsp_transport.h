#pragma once

#include <wx/arrstr.h>
#include <wx/string.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lsp {
// Start and Stop must be called on the GUI thread. Pipe I/O happens on worker
// threads; callers consume messages from the GUI thread via Drain().
class Transport {
public:
    Transport();
    ~Transport();
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

    void SetWakeup(std::function<void()> wakeup);
    bool Start(const wxArrayString& arguments, const wxString& workingDirectory);
    bool Send(std::string json);
    std::vector<std::string> Drain();
    std::string DrainErrors();
    bool Running() const;
    void Stop();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace lsp
