#pragma once

// plumemu-mcp's protocol: Model Context Protocol over stdio, JSON-RPC 2.0 with one message
// per line. handle() takes a line and gives the line to answer with (empty for a
// notification), so tests can speak to it without a pipe.
#include <string>

#include "session.h"

namespace plumemu {
namespace mcp {

class Server {
public:
    Server() = default;
    Session& session() { return session_; }
    std::string handle(const std::string& line);

private:
    Session session_;
};

// Reads requests from stdin and answers on stdout until it closes.
int serve(Server& server);

}  // namespace mcp
}  // namespace plumemu
