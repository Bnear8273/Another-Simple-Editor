#include "lsp_session.h"

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace lsp {
namespace {
const rapidjson::Value* Member(const rapidjson::Value& value, const char* name) {
    if (!value.IsObject()) return nullptr;
    auto it = value.FindMember(name);
    return it == value.MemberEnd() ? nullptr : &it->value;
}

// Respond to server-to-client requests even when the optional feature is not
// implemented. Otherwise clangd can wait indefinitely for a response.
std::string ServerResponse(const rapidjson::Value& id, const rapidjson::Value& message) {
    rapidjson::StringBuffer buffer;
    rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
    writer.StartObject(); writer.Key("jsonrpc"); writer.String("2.0");
    writer.Key("id"); id.Accept(writer);
    const auto* method = Member(message, "method");
    const std::string name = method && method->IsString()
        ? std::string(method->GetString(), method->GetStringLength()) : std::string();
    if (name == "workspace/configuration") {
        writer.Key("result"); writer.StartArray();
        const auto* params = Member(message, "params");
        const auto* items = params ? Member(*params, "items") : nullptr;
        if (items && items->IsArray()) for (auto it = items->Begin(); it != items->End(); ++it) writer.Null();
        writer.EndArray();
    } else if (name == "window/workDoneProgress/create" || name == "client/registerCapability" ||
               name == "client/unregisterCapability") {
        writer.Key("result"); writer.Null();
    } else {
        writer.Key("error"); writer.StartObject(); writer.Key("code"); writer.Int(-32601);
        writer.Key("message"); writer.String("Method not supported"); writer.EndObject();
    }
    writer.EndObject(); return {buffer.GetString(), buffer.GetSize()};
}
} // namespace

bool Session::Start(const wxArrayString& command, const wxString& cwd,
                    std::string uri, std::string language, std::string text, std::string configuration) {
    Stop();
    uri_ = std::move(uri); language_ = std::move(language); text_ = std::move(text);
    version_ = 1; analyzedVersion_ = 0; configuration_ = std::move(configuration);
    if (!transport_.Start(command, cwd)) { state_ = State::Failed; return false; }
    state_ = State::Starting;
    initializeId_ = nextId_++;
    if (!transport_.Send(InitializeRequest(initializeId_))) { state_ = State::Failed; return false; }
    return true;
}

void Session::Stop() {
    CancelCompletion();
    if (opened_ && transport_.Running()) transport_.Send(CloseNotification(uri_));
    transport_.Stop();
    opened_ = false; state_ = State::Stopped; initializeId_ = 0;
    uri_.clear(); language_.clear(); text_.clear(); completionTriggers_.clear();
}

void Session::SendOpen() {
    if (!opened_ && state_ == State::Ready) {
        opened_ = transport_.Send(OpenNotification(uri_, language_, text_, version_));
        if (!opened_) state_ = State::Failed;
    }
}

void Session::Poll() {
    for (const auto& json : transport_.Drain()) {
        rapidjson::Document value; value.Parse(json.data(), json.size());
        if (value.HasParseError() || !value.IsObject()) continue;
        const auto* id = Member(value, "id");
        if (Member(value, "method") && id && (id->IsString() || id->IsInt64() || id->IsUint64())) {
            transport_.Send(ServerResponse(*id, value));
            continue;
        }
        const auto* method = Member(value, "method");
        if (method && method->IsString() &&
            std::string_view(method->GetString(), method->GetStringLength()) == "textDocument/publishDiagnostics") {
            const auto* params = Member(value, "params");
            const auto* uri = params ? Member(*params, "uri") : nullptr;
            const auto* version = params ? Member(*params, "version") : nullptr;
            // Protocol initialization is not analysis readiness. A versioned
            // notification marks completion of analysis for this document;
            // its diagnostics are not exposed by this completion-only client.
            if (uri && uri->IsString() &&
                std::string_view(uri->GetString(), uri->GetStringLength()) == uri_ &&
                version && version->IsInt() && version->GetInt() == version_)
                analyzedVersion_ = version_;
            continue;
        }
        if (!id || !id->IsUint64()) continue;
        if (state_ == State::Starting && id->GetUint64() == initializeId_) {
            const auto* result = Member(value, "result");
            if (Member(value, "error") || !result) { state_ = State::Failed; continue; }
            const auto* capabilities = Member(*result, "capabilities");
            const auto* completion = capabilities ? Member(*capabilities, "completionProvider") : nullptr;
            const auto* triggers = completion ? Member(*completion, "triggerCharacters") : nullptr;
            completionTriggers_.clear();
            if (triggers && triggers->IsArray()) {
                for (const auto& trigger : triggers->GetArray())
                    if (trigger.IsString() && trigger.GetStringLength())
                        completionTriggers_.emplace_back(trigger.GetString(), trigger.GetStringLength());
            }
            if (!transport_.Send(InitializedNotification())) { state_ = State::Failed; continue; }
            state_ = State::Ready;
            if (!configuration_.empty() && !transport_.Send(configuration_)) { state_ = State::Failed; continue; }
            SendOpen();
        } else if (completionId_ && id->GetUint64() == completionId_) {
            auto callback = std::move(callback_);
            completionId_ = 0;
            std::vector<CompletionItem> items; bool incomplete = false;
            if (callback && completionVersion_ == version_ &&
                ParseCompletionResponse(json, id->GetUint64(), items, incomplete)) {
                // clangd can return an empty text-only result while building
                // the first preamble. Refresh once analysis catches up, even
                // if the user has stopped typing. The retry itself is never
                // retried without another document change.
                if (items.empty() && completionNeedsAnalysis_) {
                    retryVersion_ = version_;
                    retryOffset_ = completionOffset_;
                    retryKind_ = completionKind_; retryTrigger_ = completionTrigger_;
                    retryCallback_ = callback;
                }
                callback(std::move(items), incomplete);
            }
        }
    }
    if (state_ != State::Stopped && !transport_.Running()) {
        state_ = State::Failed; completionId_ = 0; callback_ = {}; retryCallback_ = {};
    }
    if (state_ == State::Ready && retryCallback_ && retryVersion_ == version_ && analyzedVersion_ == version_) {
        auto callback = std::move(retryCallback_);
        const auto offset = retryOffset_;
        const auto kind = retryKind_;
        auto trigger = std::move(retryTrigger_);
        Complete(offset, std::move(callback), kind, std::move(trigger));
    }
}

void Session::Change(std::string text) {
    CancelCompletion(); text_ = std::move(text); ++version_;
    if (opened_ && state_ == State::Ready && !transport_.Send(ChangeNotification(uri_, text_, version_)))
        state_ = State::Failed;
}

void Session::Complete(std::size_t offset, CompletionCallback callback,
                       CompletionTriggerKind kind, std::string trigger) {
    CancelCompletion();
    auto position = PositionFromOffset(text_, offset);
    if (state_ != State::Ready || !opened_ || !position || !callback) return;
    completionId_ = nextId_++; completionVersion_ = version_;
    completionOffset_ = offset; completionKind_ = kind; completionTrigger_ = std::move(trigger);
    completionNeedsAnalysis_ = analyzedVersion_ != version_;
    callback_ = std::move(callback);
    if (!transport_.Send(CompletionRequest(completionId_, uri_, *position, completionKind_, completionTrigger_))) {
        completionId_ = 0; callback_ = {}; state_ = State::Failed;
    }
}

bool Session::IsCompletionTrigger(std::string_view character) const {
    for (const auto& trigger : completionTriggers_)
        if (std::string_view(trigger) == character) return true;
    return false;
}

void Session::CancelCompletion() {
    if (completionId_ && transport_.Running()) transport_.Send(CancelNotification(completionId_));
    completionId_ = 0; callback_ = {}; retryCallback_ = {}; retryVersion_ = 0;
}
} // namespace lsp
