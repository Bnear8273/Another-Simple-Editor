#include "child_process.h"
#include <wx/stream.h>
#include <wx/utils.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#ifndef __WXMSW__
#include <pthread.h>
#include <signal.h>
#else
#include <wx/msw/wrapwin.h>
#endif
namespace {
class Process final : public wxProcess {
public:
    void OnTerminate(int, int status) override { exitCode = status; exited = true; if (retired) delete this; }
    void Retire() { Detach(); if (exited) delete this; else retired = true; }
    std::atomic<bool> exited{false};
    int exitCode = -1;
    bool retired = false;
};
constexpr size_t MaxQueuedInput = 1024 * 1024;
}
struct ChildProcess::Impl {
    std::unique_ptr<Process> process;
    long pid = 0;
    std::thread writer;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::string> queue;
    size_t queuedBytes = 0;
    std::atomic<bool> writing{false};
#ifdef __WXMSW__
    // Win32 thread id of the writer, captured by the thread itself so that
    // blocked writes can be cancelled regardless of the thread library.
    std::atomic<DWORD> writerThreadId{0};
#endif
    bool inputEnded = false;
    bool stopping = false;
    void WriteLoop() {
#ifndef __WXMSW__
        sigset_t blocked; sigemptyset(&blocked); sigaddset(&blocked, SIGPIPE); pthread_sigmask(SIG_BLOCK, &blocked, nullptr);
#else
        writerThreadId = GetCurrentThreadId();
#endif
        for (;;) {
            std::string bytes;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [&] { return stopping || inputEnded || !queue.empty(); });
                if (stopping) return;
                if (queue.empty()) { process->CloseOutput(); return; }
                bytes = std::move(queue.front()); queue.pop_front(); queuedBytes -= bytes.size();
                writing = true;
            }
            auto* out = process->GetOutputStream();
            if (!out) { writing = false; return; }
            out->Write(bytes.data(), bytes.size());
            const bool complete = out->IsOk() && out->LastWrite() == bytes.size();
            if (complete) out->Sync();
            const bool ok = complete && out->IsOk();
            writing = false;
            if (!ok) return;
        }
    }
};
ChildProcess::ChildProcess() : impl_(std::make_unique<Impl>()) {}
ChildProcess::~ChildProcess() { Stop(); }
bool ChildProcess::Start(const wxArrayString& args, const wxString& directory) {
    Stop(); if (args.empty()) return false;
    std::vector<std::wstring> values; std::vector<const wchar_t*> argv;
    values.reserve(args.size()); argv.reserve(args.size() + 1);
    for (const auto& arg : args) values.push_back(arg.ToStdWstring());
    for (const auto& value : values) argv.push_back(value.c_str());
    argv.push_back(nullptr);
    impl_->process = std::make_unique<Process>(); impl_->process->Redirect();
    wxExecuteEnv env; env.cwd = directory;
    impl_->pid = wxExecute(argv.data(), wxEXEC_ASYNC | wxEXEC_MAKE_GROUP_LEADER | wxEXEC_HIDE_CONSOLE, impl_->process.get(), &env);
    if (!impl_->pid) { impl_->process.reset(); return false; }
    impl_->stopping = false; impl_->inputEnded = false;
    impl_->writer = std::thread([this] { impl_->WriteLoop(); });
    return true;
}
bool ChildProcess::Send(std::string bytes) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->process || impl_->process->exited || impl_->inputEnded || impl_->stopping || bytes.size() > MaxQueuedInput - impl_->queuedBytes) return false;
    impl_->queuedBytes += bytes.size(); impl_->queue.push_back(std::move(bytes)); impl_->wake.notify_one(); return true;
}
void ChildProcess::EndInput() {
    std::lock_guard<std::mutex> lock(impl_->mutex); impl_->inputEnded = true; impl_->wake.notify_one();
}
std::vector<ChildProcess::Output> ChildProcess::Poll() {
    std::vector<Output> output;
    if (!impl_->process) return output;
    for (bool error : {false, true}) {
        auto* stream = error ? impl_->process->GetErrorStream() : impl_->process->GetInputStream();
        if (!stream) continue;
        std::string data;
        while (data.size() < 65536 && (error ? impl_->process->IsErrorAvailable() : impl_->process->IsInputAvailable())) {
            char byte; stream->Read(&byte, 1); if (stream->LastRead() != 1) break; data.push_back(byte);
        }
        if (!data.empty()) output.push_back({error, std::move(data)});
    }
    return output;
}
bool ChildProcess::Finished() const { return impl_->process && impl_->process->exited; }
int ChildProcess::ExitCode() const { return impl_->process ? impl_->process->exitCode : -1; }
void ChildProcess::Stop() {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex); impl_->stopping = true; impl_->wake.notify_all();
    }
    if (impl_->process && impl_->pid) {
#ifndef __WXMSW__
        // The leader may have exited while a descendant still holds stdin.
        // Its process group continues to exist until the last child exits.
        if (impl_->process->exited && impl_->writing) ::kill(-static_cast<pid_t>(impl_->pid), SIGKILL);
        else if (!impl_->process->exited) wxProcess::Kill(static_cast<int>(impl_->pid), wxSIGKILL, wxKILL_CHILDREN);
#else
        if (!impl_->process->exited) wxProcess::Kill(static_cast<int>(impl_->pid), wxSIGKILL, wxKILL_CHILDREN);
        // Cancel a write that is blocked on the child's stdin pipe. The handle
        // is opened from the writer thread id because std::thread::native_handle()
        // is not a Win32 HANDLE with every Windows toolchain (for example
        // MinGW-w64 with winpthreads).
        if (impl_->writer.joinable()) {
            const DWORD threadId = impl_->writerThreadId.load();
            HANDLE thread = threadId ? OpenThread(THREAD_TERMINATE, FALSE, threadId) : nullptr;
            if (thread) { CancelSynchronousIo(thread); CloseHandle(thread); }
        }
#endif
    }
    if (impl_->writer.joinable()) impl_->writer.join();
    if (auto* process = impl_->process.release()) process->Retire();
    impl_->pid = 0;
    std::lock_guard<std::mutex> lock(impl_->mutex); impl_->queue.clear(); impl_->queuedBytes = 0;
}
