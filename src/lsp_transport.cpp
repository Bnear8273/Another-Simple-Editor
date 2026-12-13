#include "lsp_transport.h"
#include "lsp_framing.h"

#include <wx/process.h>
#include <wx/stream.h>
#include <wx/utils.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#ifndef __WXMSW__
#include <pthread.h>
#include <signal.h>
#endif

namespace lsp {
namespace {
constexpr std::size_t MaxQueuedBytes = 64 * 1024 * 1024;
constexpr std::size_t MaxErrorBytes = 1024 * 1024;

class ChildProcess final : public wxProcess {
public:
    void OnTerminate(int, int) override {
        exited = true;
        if (deleteWhenTerminated_) delete this;
    }
    void Retire() {
        Detach();
        if (exited) delete this;
        else deleteWhenTerminated_ = true;
    }
    std::atomic<bool> exited{false};
private:
    bool deleteWhenTerminated_ = false;
};
}

struct Transport::Impl {
    std::unique_ptr<ChildProcess> process;
    long pid = 0;
    std::atomic<bool> running{false};
    std::thread reader;
    std::thread writer;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::string> outgoing;
    std::vector<std::string> incoming;
    std::string errors;
    std::size_t outgoingBytes = 0;
    std::size_t incomingBytes = 0;
    MessageFramer framer;
    std::function<void()> wakeup;

    void ReadLoop() {
        char buffer[65536];
        while (running) {
            bool available = false;
            bool shouldWake = false;
            std::string bytes;
            while (running && process->IsInputAvailable() && bytes.size() < 1048576) {
                auto* stream = process->GetInputStream();
                stream->Read(buffer, sizeof(buffer));
                const std::size_t count = stream->LastRead();
                if (count == 0) break;
                bytes.append(buffer, count);
                available = true;
            }
            if (!bytes.empty()) {
                std::vector<std::string> messages;
                if (!framer.Append(bytes, messages)) { running = false; wake.notify_all(); break; }
                if (!messages.empty()) {
                    std::lock_guard<std::mutex> lock(mutex);
                    for (auto& message : messages) {
                        if (message.size() > MaxQueuedBytes - incomingBytes) {
                            running = false; wake.notify_all(); break;
                        }
                        incomingBytes += message.size();
                        incoming.push_back(std::move(message));
                    }
                    shouldWake = true;
                }
            }
            std::string log;
            while (running && process->IsErrorAvailable() && log.size() < 1048576) {
                auto* stream = process->GetErrorStream();
                stream->Read(buffer, sizeof(buffer));
                const std::size_t count = stream->LastRead();
                if (count == 0) break;
                log.append(buffer, count);
                available = true;
            }
            if (!log.empty()) {
                std::lock_guard<std::mutex> lock(mutex);
                if (log.size() >= MaxErrorBytes) errors = log.substr(log.size() - MaxErrorBytes);
                else {
                    if (errors.size() > MaxErrorBytes - log.size()) errors.erase(0, errors.size() - (MaxErrorBytes - log.size()));
                    errors += log;
                }
            }
            if (shouldWake && wakeup) wakeup();
            if (process->exited) {
                running = false; wake.notify_all();
                if (wakeup) wakeup();
                break;
            }
            if (!available) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    void WriteLoop() {
#ifndef __WXMSW__
        // A server can exit while a message is being written. Keep SIGPIPE
        // local to this worker so a broken pipe cannot terminate the editor.
        sigset_t blocked;
        sigemptyset(&blocked); sigaddset(&blocked, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &blocked, nullptr);
#endif
        while (running) {
            std::string message;
            {
                std::unique_lock<std::mutex> lock(mutex);
                wake.wait(lock, [this] { return !running || !outgoing.empty(); });
                if (!running) return;
                message = std::move(outgoing.front()); outgoing.pop_front();
                outgoingBytes -= message.size();
            }
            auto* stream = process->GetOutputStream();
            stream->Write(message.data(), message.size());
            if (stream->LastWrite() != message.size() || !stream->IsOk()) {
                running = false; wake.notify_all(); return;
            }
        }
    }
};

Transport::Transport() : impl_(std::make_unique<Impl>()) {}
Transport::~Transport() { Stop(); }
void Transport::SetWakeup(std::function<void()> wakeup) { impl_->wakeup = std::move(wakeup); }

bool Transport::Start(const wxArrayString& arguments, const wxString& workingDirectory) {
    Stop();
    if (arguments.empty()) return false;
    std::vector<std::wstring> storage;
    std::vector<const wchar_t*> argv;
    storage.reserve(arguments.size()); argv.reserve(arguments.size() + 1);
    for (const auto& argument : arguments) storage.push_back(argument.ToStdWstring());
    for (const auto& argument : storage) argv.push_back(argument.c_str());
    argv.push_back(nullptr);
    impl_->process = std::make_unique<ChildProcess>();
    impl_->process->Redirect();
    wxExecuteEnv env; env.cwd = workingDirectory;
    impl_->pid = wxExecute(argv.data(), wxEXEC_ASYNC | wxEXEC_MAKE_GROUP_LEADER, impl_->process.get(), &env);
    if (!impl_->pid) { impl_->process.reset(); return false; }
    impl_->running = true;
    impl_->reader = std::thread([this] { impl_->ReadLoop(); });
    impl_->writer = std::thread([this] { impl_->WriteLoop(); });
    return true;
}

bool Transport::Send(std::string json) {
    auto framed = FrameMessage(json);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->running || framed.size() > MaxQueuedBytes - impl_->outgoingBytes) return false;
    impl_->outgoingBytes += framed.size();
    impl_->outgoing.push_back(std::move(framed));
    impl_->wake.notify_one(); return true;
}

std::vector<std::string> Transport::Drain() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto messages = std::move(impl_->incoming); impl_->incoming.clear(); impl_->incomingBytes = 0;
    return messages;
}
std::string Transport::DrainErrors() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto errors = std::move(impl_->errors); impl_->errors.clear(); return errors;
}
bool Transport::Running() const { return impl_->running && impl_->process && !impl_->process->exited; }
void Transport::Stop() {
    impl_->running = false;
    impl_->wake.notify_all();
    if (impl_->process && !impl_->process->exited && impl_->pid)
        wxProcess::Kill(static_cast<int>(impl_->pid), wxSIGKILL, wxKILL_CHILDREN);
    if (impl_->reader.joinable()) impl_->reader.join();
    if (impl_->writer.joinable()) impl_->writer.join();
    // wxExecute still holds this handler until its exit notification arrives.
    // Deleting it now can deliver an old exit to a newly allocated process at
    // the same address. Workers are joined; the handler can retire on exit.
    if (auto* process = impl_->process.release()) process->Retire();
    impl_->pid = 0;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->outgoing.clear(); impl_->incoming.clear(); impl_->errors.clear();
    impl_->outgoingBytes = impl_->incomingBytes = 0; impl_->framer.Reset();
}
} // namespace lsp
