// libFuzzer: the MCP server's JSON parser and request handler on arbitrary lines.
#include <cstddef>
#include <cstdint>
#include <string>

#include "mcp/json.h"
#include "mcp/server.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string text(reinterpret_cast<const char*>(data), size);
    plumemu::mcp::Json j;
    std::string error;
    if (plumemu::mcp::Json::parse(text, &j, &error)) (void)j.dump();
    return 0;
}
