#pragma once

// The tools plumemu-mcp offers a client, each a function of the session and the arguments.
#include <functional>
#include <string>
#include <vector>

#include "json.h"
#include "session.h"

namespace plumemu {
namespace mcp {

// What a tool answers: text and pictures, or an error the client's model can read and act on.
struct ToolResult {
    struct Content {
        bool image = false;
        std::string text;      // the text, or the picture as base64
        std::string mimeType;  // for a picture
    };
    bool isError = false;
    std::vector<Content> content;

    static ToolResult text(const std::string& s) {
        ToolResult r;
        r.addText(s);
        return r;
    }
    static ToolResult error(const std::string& s) {
        ToolResult r = text(s);
        r.isError = true;
        return r;
    }
    void addText(const std::string& s) { content.push_back({false, s, ""}); }
    void addPng(const std::vector<uint8_t>& png);
    Json toJson() const;
};

// The folders the tools may read from and write to. Empty (the default) means anywhere the
// user can; with folders, a path outside them (after resolving "..", links and relative
// paths) is refused. plumemu-mcp sets them from --root and PLUMEMU_MCP_ROOT.
void setAllowedRoots(const std::vector<std::string>& roots);
// "" when `path` may be used, else why not.
std::string checkPath(const std::string& path);

struct Tool {
    std::string name, description;
    Json inputSchema;
    std::function<ToolResult(Session&, const Json&)> run;
};

const std::vector<Tool>& tools();
std::string base64(const std::vector<uint8_t>& bytes);

}  // namespace mcp
}  // namespace plumemu
