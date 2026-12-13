#pragma once

#include "lsp_protocol.h"
#include "lsp_transport.h"
#include <functional>

namespace lsp {
// Poll and all other methods are called on the GUI thread. The transport owns
// the background pipe threads and never invokes user callbacks from them.
class Session {
public:
    enum class State { Stopped, Starting, Ready, Failed };
    using CompletionCallback = std::function<void(std::vector<CompletionItem>, bool)>;

    void SetWakeup(std::function<void()> wakeup) { transport_.SetWakeup(std::move(wakeup)); }
    bool Start(const wxArrayString& command, const wxString& workingDirectory,
               std::string uri, std::string language, std::string text,
               std::string configuration = {});
    void Stop();
    void Poll();
    void Change(std::string text);
    void Complete(std::size_t utf8Offset, CompletionCallback callback,
                  CompletionTriggerKind kind = CompletionTriggerKind::Invoked,
                  std::string trigger = {});
    void CancelCompletion();
    State GetState() const { return state_; }
    bool IsCompletionTrigger(std::string_view character) const;
    bool CompletionPending() const { return completionId_ != 0 || static_cast<bool>(retryCallback_); }
    std::string DrainErrors() { return transport_.DrainErrors(); }

private:
    void SendOpen();
    Transport transport_;
    State state_ = State::Stopped;
    std::string uri_, language_, text_, configuration_;
    int version_ = 1;
    std::uint64_t nextId_ = 1, initializeId_ = 0, completionId_ = 0;
    int completionVersion_ = 0;
    int analyzedVersion_ = 0, retryVersion_ = 0;
    std::size_t completionOffset_ = 0, retryOffset_ = 0;
    CompletionTriggerKind completionKind_ = CompletionTriggerKind::Invoked, retryKind_ = CompletionTriggerKind::Invoked;
    std::string completionTrigger_, retryTrigger_;
    bool completionNeedsAnalysis_ = false;
    CompletionCallback retryCallback_;
    std::vector<std::string> completionTriggers_;
    bool opened_ = false;
    CompletionCallback callback_;
};
} // namespace lsp
