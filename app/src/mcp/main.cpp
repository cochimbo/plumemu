// plumemu-mcp: plumemu as a Model Context Protocol server over stdio, so that an AI client
// (Claude Code, Claude Desktop...) can load a game, run frames, push buttons, look at the
// picture and read the console's memory. Nothing is printed on stdout but protocol lines.
//
//   claude mcp add plumemu -- /path/to/plumemu-mcp
#include <cstdio>
#include <cstring>

#include <cstdlib>
#include <string>
#include <vector>

#include "server.h"
#include "tools.h"

int main(int argc, char** argv) {
    if (argc > 1 && (std::strcmp(argv[1], "--help") == 0 || std::strcmp(argv[1], "-h") == 0)) {
        std::fputs("usage: plumemu-mcp [--root <folder>]...\n\n--root limits the files the tools may read and write to those folders (also PLUMEMU_MCP_ROOT).\nA Model Context Protocol server for plumemu: JSON-RPC lines on stdin and stdout.\n"
                   "Register it with an MCP client, e.g.  claude mcp add plumemu -- plumemu-mcp\n"
                   "See docs/mcp.md for its tools.\n", stderr);
        return 0;
    }
    // Folders the client may touch: --root <folder> (repeatable) or PLUMEMU_MCP_ROOT.
    // Without any, every path the user can reach is allowed, as before.
    std::vector<std::string> roots;
    if (const char* env = std::getenv("PLUMEMU_MCP_ROOT"); env && *env) roots.push_back(env);
    for (int i = 1; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], "--root") == 0) roots.push_back(argv[++i]);
    plumemu::mcp::setAllowedRoots(roots);
    plumemu::mcp::Server server;
    return plumemu::mcp::serve(server);
}
