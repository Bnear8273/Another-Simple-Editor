#include "lsp_protocol.h"

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

namespace lsp {
namespace {
using Writer = rapidjson::Writer<rapidjson::StringBuffer>;

bool Decode(std::string_view text, std::size_t& offset, std::uint32_t& cp) {
    if (offset >= text.size()) return false;
    const auto first = static_cast<unsigned char>(text[offset]);
    unsigned count = 0;
    if (first < 0x80) { cp = first; count = 1; }
    else if (first >= 0xc2 && first <= 0xdf) { cp = first & 0x1f; count = 2; }
    else if (first >= 0xe0 && first <= 0xef) { cp = first & 0x0f; count = 3; }
    else if (first >= 0xf0 && first <= 0xf4) { cp = first & 0x07; count = 4; }
    else return false;
    if (offset + count > text.size()) return false;
    for (unsigned i = 1; i < count; ++i) {
        const auto next = static_cast<unsigned char>(text[offset + i]);
        if ((next & 0xc0) != 0x80) return false;
        cp = (cp << 6) | (next & 0x3f);
    }
    if ((count == 3 && cp < 0x800) || (count == 4 && cp < 0x10000) ||
        (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) return false;
    offset += count;
    return true;
}

void String(Writer& w, std::string_view s) { w.String(s.data(), static_cast<rapidjson::SizeType>(s.size())); }
void Start(Writer& w, const char* method, std::optional<std::uint64_t> id = {}) {
    w.StartObject(); w.Key("jsonrpc"); w.String("2.0");
    if (id) { w.Key("id"); w.Uint64(*id); }
    w.Key("method"); w.String(method); w.Key("params"); w.StartObject();
}
std::string Finish(Writer& w, rapidjson::StringBuffer& b) {
    w.EndObject(); w.EndObject(); return {b.GetString(), b.GetSize()};
}
void Document(Writer& w, std::string_view uri) {
    w.Key("textDocument"); w.StartObject(); w.Key("uri"); String(w, uri); w.EndObject();
}
void WritePosition(Writer& w, Position p) {
    w.StartObject(); w.Key("line"); w.Uint(p.line); w.Key("character"); w.Uint(p.character); w.EndObject();
}
const rapidjson::Value* Member(const rapidjson::Value& v, const char* key) {
    if (!v.IsObject()) return nullptr;
    auto it = v.FindMember(key); return it == v.MemberEnd() ? nullptr : &it->value;
}
std::string GetString(const rapidjson::Value& v, const char* key) {
    const auto* p = Member(v, key);
    return p && p->IsString() ? std::string(p->GetString(), p->GetStringLength()) : std::string();
}
bool ParsePosition(const rapidjson::Value* v, Position& out) {
    if (!v) return false;
    const auto* line = Member(*v, "line"); const auto* ch = Member(*v, "character");
    if (!line || !line->IsUint() || !ch || !ch->IsUint()) return false;
    out = {line->GetUint(), ch->GetUint()}; return true;
}
bool ParseEdit(const rapidjson::Value& v, TextEdit& out) {
    const auto* range = Member(v, "range"); const auto* text = Member(v, "newText");
    if (!range || !text || !text->IsString() ||
        !ParsePosition(Member(*range, "start"), out.range.start) ||
        !ParsePosition(Member(*range, "end"), out.range.end)) return false;
    out.text.assign(text->GetString(), text->GetStringLength()); return true;
}
} // namespace

std::optional<Position> PositionFromOffset(std::string_view text, std::size_t offset) {
    if (offset > text.size()) return {};
    Position p;
    for (std::size_t i = 0; i < offset;) {
        std::uint32_t cp; if (!Decode(text, i, cp) || i > offset) return {};
        if (cp == '\n' || (cp == '\r' && (i >= text.size() || text[i] != '\n'))) { ++p.line; p.character = 0; }
        else if (cp != '\r') p.character += cp > 0xffff ? 2 : 1;
    }
    return p;
}

std::optional<std::size_t> OffsetFromPosition(std::string_view text, Position p) {
    std::size_t i = 0; std::uint32_t line = 0, column = 0;
    while (line < p.line && i < text.size()) {
        if (text[i] == '\r') { ++i; if (i < text.size() && text[i] == '\n') ++i; ++line; }
        else if (text[i++] == '\n') ++line;
    }
    if (line != p.line) return {};
    while (column < p.character && i < text.size() && text[i] != '\n' && text[i] != '\r') {
        std::uint32_t cp; if (!Decode(text, i, cp)) return {};
        column += cp > 0xffff ? 2 : 1;
    }
    if (column != p.character) return {};
    return i;
}

std::string InitializeRequest(std::uint64_t id) {
    rapidjson::StringBuffer b; Writer w(b); Start(w, "initialize", id);
    w.Key("processId"); w.Null(); w.Key("rootUri"); w.Null();
    w.Key("capabilities"); w.StartObject();
    w.Key("textDocument"); w.StartObject(); w.Key("completion"); w.StartObject();
    w.Key("contextSupport"); w.Bool(true);
    w.Key("completionItem"); w.StartObject(); w.Key("snippetSupport"); w.Bool(true);
    w.Key("commitCharactersSupport"); w.Bool(true); w.EndObject();
    w.EndObject(); w.EndObject(); w.EndObject(); return Finish(w, b);
}
std::string InitializedNotification() { rapidjson::StringBuffer b; Writer w(b); Start(w, "initialized"); return Finish(w, b); }
std::string OpenNotification(std::string_view uri, std::string_view language, std::string_view text, int version) {
    rapidjson::StringBuffer b; Writer w(b); Start(w, "textDocument/didOpen");
    w.Key("textDocument"); w.StartObject(); w.Key("uri"); String(w, uri); w.Key("languageId"); String(w, language);
    w.Key("version"); w.Int(version); w.Key("text"); String(w, text); w.EndObject(); return Finish(w, b);
}
std::string ChangeNotification(std::string_view uri, std::string_view text, int version) {
    rapidjson::StringBuffer b; Writer w(b); Start(w, "textDocument/didChange");
    w.Key("textDocument"); w.StartObject(); w.Key("uri"); String(w, uri); w.Key("version"); w.Int(version); w.EndObject();
    w.Key("contentChanges"); w.StartArray(); w.StartObject(); w.Key("text"); String(w, text); w.EndObject(); w.EndArray(); return Finish(w, b);
}
std::string CloseNotification(std::string_view uri) { rapidjson::StringBuffer b; Writer w(b); Start(w, "textDocument/didClose"); Document(w, uri); return Finish(w, b); }
std::string CompletionRequest(std::uint64_t id, std::string_view uri, Position p,
                              CompletionTriggerKind kind, std::string_view trigger) {
    rapidjson::StringBuffer b; Writer w(b); Start(w, "textDocument/completion", id); Document(w, uri);
    w.Key("position"); WritePosition(w, p);
    w.Key("context"); w.StartObject(); w.Key("triggerKind"); w.Int(static_cast<int>(kind));
    if (kind == CompletionTriggerKind::TriggerCharacter && !trigger.empty()) { w.Key("triggerCharacter"); String(w, trigger); }
    w.EndObject(); return Finish(w, b);
}
std::string CancelNotification(std::uint64_t id) { rapidjson::StringBuffer b; Writer w(b); Start(w, "$/cancelRequest"); w.Key("id"); w.Uint64(id); return Finish(w, b); }

bool ParseCompletionResponse(std::string_view json, std::uint64_t id, std::vector<CompletionItem>& items, bool& incomplete) {
    rapidjson::Document doc; doc.Parse(json.data(), json.size());
    if (doc.HasParseError() || !doc.IsObject()) return false;
    const auto* responseId = Member(doc, "id"); const auto* result = Member(doc, "result");
    if (!responseId || !responseId->IsUint64() || responseId->GetUint64() != id || !result) return false;
    std::vector<CompletionItem> parsed; bool isIncomplete = false;
    if (result->IsNull()) { items.clear(); incomplete = false; return true; }
    if (result->IsObject()) {
        const auto* flag = Member(*result, "isIncomplete");
        if (flag && flag->IsBool()) isIncomplete = flag->GetBool();
        result = Member(*result, "items");
    }
    if (!result || !result->IsArray()) return false;
    for (const auto& value : result->GetArray()) {
        const auto* label = Member(value, "label");
        if (!label || !label->IsString()) continue;
        CompletionItem item; item.label = GetString(value, "label"); item.detail = GetString(value, "detail");
        item.filterText = GetString(value, "filterText"); item.sortText = GetString(value, "sortText");
        item.insertText = GetString(value, "insertText");
        const auto* kind = Member(value, "kind"); if (kind && kind->IsInt()) item.kind = kind->GetInt();
        const auto* format = Member(value, "insertTextFormat"); item.snippet = format && format->IsInt() && format->GetInt() == 2;
        if (const auto* edit = Member(value, "textEdit")) { TextEdit e; if (ParseEdit(*edit, e)) item.textEdit = std::move(e); }
        if (const auto* edits = Member(value, "additionalTextEdits"); edits && edits->IsArray())
            for (const auto& edit : edits->GetArray()) { TextEdit e; if (ParseEdit(edit, e)) item.additionalTextEdits.push_back(std::move(e)); }
        if (const auto* chars = Member(value, "commitCharacters"); chars && chars->IsArray())
            for (const auto& c : chars->GetArray()) if (c.IsString()) item.commitCharacters.emplace_back(c.GetString(), c.GetStringLength());
        parsed.push_back(std::move(item));
    }
    items = std::move(parsed); incomplete = isIncomplete; return true;
}
} // namespace lsp
