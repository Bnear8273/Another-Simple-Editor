#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// LSP uses byte counts, so the payload and parser operate on UTF-8 bytes.
namespace lsp {
std::string FrameMessage(std::string_view json);

class MessageFramer {
public:
    // A false result means the stream is invalid and must be restarted.
    bool Append(std::string_view bytes, std::vector<std::string>& messages);
    void Reset();

private:
    std::string buffer_;
    std::size_t contentLength_ = 0;
    bool readingBody_ = false;
};
} // namespace lsp
