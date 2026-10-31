#include "lsp_framing.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <system_error>

namespace lsp {
namespace {
constexpr std::size_t MaxHeaderBytes = 8192;
constexpr std::size_t MaxMessageBytes = 32 * 1024 * 1024;

std::string_view Trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t'))
        text.remove_suffix(1);
    return text;
}

bool IsContentLength(std::string_view name) {
    constexpr std::string_view expected = "content-length";
    if (name.size() != expected.size()) return false;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (static_cast<char>(std::tolower(static_cast<unsigned char>(name[i]))) != expected[i])
            return false;
    }
    return true;
}
} // namespace

std::string FrameMessage(std::string_view json) {
    std::string framed = "Content-Length: " + std::to_string(json.size()) + "\r\n\r\n";
    framed.append(json.data(), json.size());
    return framed;
}

bool MessageFramer::Append(std::string_view bytes, std::vector<std::string>& messages) {
    buffer_.append(bytes.data(), bytes.size());
    for (;;) {
        if (!readingBody_) {
            const auto end = buffer_.find("\r\n\r\n");
            if (end == std::string::npos) return buffer_.size() <= MaxHeaderBytes;
            if (end > MaxHeaderBytes) return false;
            const std::string_view header(buffer_.data(), end);
            bool foundLength = false;
            std::size_t start = 0;
            while (start <= header.size()) {
                auto lineEnd = header.find("\r\n", start);
                if (lineEnd == std::string_view::npos) lineEnd = header.size();
                const auto line = header.substr(start, lineEnd - start);
                const auto colon = line.find(':');
                if (colon == std::string_view::npos) return false;
                if (IsContentLength(Trim(line.substr(0, colon)))) {
                    if (foundLength) return false;
                    const auto value = Trim(line.substr(colon + 1));
                    std::size_t length = 0;
                    const auto result = std::from_chars(value.data(), value.data() + value.size(), length);
                    if (value.empty() || result.ec != std::errc() ||
                        result.ptr != value.data() + value.size() || length > MaxMessageBytes)
                        return false;
                    contentLength_ = length;
                    foundLength = true;
                }
                if (lineEnd == header.size()) break;
                start = lineEnd + 2;
            }
            if (!foundLength) return false;
            buffer_.erase(0, end + 4);
            readingBody_ = true;
        }
        if (buffer_.size() < contentLength_) return true;
        messages.emplace_back(buffer_.substr(0, contentLength_));
        buffer_.erase(0, contentLength_);
        readingBody_ = false;
        contentLength_ = 0;
        if (buffer_.empty()) return true;
    }
}

void MessageFramer::Reset() {
    buffer_.clear();
    contentLength_ = 0;
    readingBody_ = false;
}
} // namespace lsp
