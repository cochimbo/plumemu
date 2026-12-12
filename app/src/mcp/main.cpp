// plumemu-mcp: plumemu as a Model Context Protocol server over stdio, so that an AI client
// (Claude Code, Claude Desktop...) can load a game, run frames, push buttons, look at the
// picture and read the console's memory. Nothing is printed on stdout but protocol lines.
//
//   claude mcp add plumemu -- /path/to/plumemu-mcp
#include <cstdio>
#include <cstring>

#include "server.h"

int main(int argc, char** argv) {
    if (argc > 1 && (std::strcmp(argv[1], "--help") == 0 || std::strcmp(argv[1], "-h") == 0)) {
        std::fputs("usage: plumemu-mcp\n\nA Model Context Protocol server for plumemu: JSON-RPC lines on stdin and stdout.\n"
                   "Register it with an MCP client, e.g.  claude mcp add plumemu -- plumemu-mcp\n"
                   "See docs/mcp.md for its tools.\n", stderr);
        return 0;
    }
    plumemu::mcp::Server server;
    return plumemu::mcp::serve(server);
}
