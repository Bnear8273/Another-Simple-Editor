#pragma once
#include <wx/arrstr.h>
#include <wx/process.h>
#include <memory>
#include <string>
#include <vector>

// The owner calls Start, Poll and Stop on the GUI thread. Pipe input is written
// on a worker so a program that does not read stdin cannot freeze the editor.
class ChildProcess {
public:
    struct Output { bool error; std::string bytes; };
    ChildProcess();
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;
    bool Start(const wxArrayString& args, const wxString& directory);
    bool Send(std::string bytes);
    void EndInput();
    std::vector<Output> Poll();
    bool Finished() const;
    int ExitCode() const;
    void Stop();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
