#include "server.h"

#include <cstdio>
#include <iostream>

#include "tools.h"

namespace plumemu {
namespace mcp {

namespace {

constexpr const char* kLatest = "2025-06-18";

Json errorResponse(const Json& id, int code, const std::string& message) {
    Json r = Json::object();
    r.set("jsonrpc", "2.0");
    r.set("id", id);
    Json e = Json::object();
    e.set("code", code);
    e.set("message", message);
    r.set("error", std::move(e));
    return r;
}

Json result(const Json& id, Json value) {
    Json r = Json::object();
    r.set("jsonrpc", "2.0");
    r.set("id", id);
    r.set("result", std::move(value));
    return r;
}

const char* kInstructions =
    "plumemu is a multi-console emulator (Mega Drive, Master System, Game Boy/Color/Advance, NES, SNES, PC Engine, "
    "WonderSwan, Atari, Neo Geo, Neo Geo Pocket, ColecoVision, MSX, Virtual Boy, Vectrex). Start with load_game, then "
    "step to run frames (60 per second of game time), set_input/press to push buttons for player 1 or 2, screenshot to "
    "see, read_memory/ram_search_* to study the game's RAM, save_state/load_state to go back. The emulator only runs "
    "while you call step or press: between calls the game is frozen.";

}  // namespace

std::string Server::handle(const std::string& line) {
    Json request;
    std::string error;
    if (!Json::parse(line, &request, &error)) return errorResponse(Json(), -32700, "parse error: " + error).dump();
    if (!request.isObject()) return errorResponse(Json(), -32600, "a request is an object").dump();
    const Json& id = request["id"];
    const bool notification = !request.has("id");
    const std::string method = request["method"].asString();
    const Json& params = request["params"];
    if (method.empty()) return notification ? std::string() : errorResponse(id, -32600, "missing method").dump();

    if (method == "initialize") {
        const std::string wanted = params["protocolVersion"].asString();
        Json r = Json::object();
        const bool known = wanted == "2024-11-05" || wanted == "2025-03-26" || wanted == "2025-06-18";
        r.set("protocolVersion", known ? wanted : std::string(kLatest));
        Json caps = Json::object();
        Json t = Json::object();
        t.set("listChanged", false);
        caps.set("tools", std::move(t));
        r.set("capabilities", std::move(caps));
        Json info = Json::object();
        info.set("name", "plumemu");
        info.set("version", "0.1.0");
        r.set("serverInfo", std::move(info));
        r.set("instructions", kInstructions);
        return result(id, std::move(r)).dump();
    }
    if (method == "ping") return notification ? std::string() : result(id, Json::object()).dump();
    if (method == "tools/list") {
        Json list = Json::array();
        for (const Tool& t : tools()) {
            Json item = Json::object();
            item.set("name", t.name);
            item.set("description", t.description);
            item.set("inputSchema", t.inputSchema);
            list.push(std::move(item));
        }
        Json r = Json::object();
        r.set("tools", std::move(list));
        return result(id, std::move(r)).dump();
    }
    if (method == "tools/call") {
        const std::string name = params["name"].asString();
        for (const Tool& t : tools()) {
            if (t.name != name) continue;
            const Json args = params["arguments"].isObject() ? params["arguments"] : Json::object();
            ToolResult out;
            try {
                out = t.run(session_, args);
            } catch (const std::exception& e) {
                out = ToolResult::error(std::string("internal error: ") + e.what());
            }
            return result(id, out.toJson()).dump();
        }
        return errorResponse(id, -32602, "unknown tool: " + name).dump();
    }
    // notifications/initialized, notifications/cancelled...: nothing to answer.
    if (notification || method.compare(0, 14, "notifications/") == 0) return std::string();
    return errorResponse(id, -32601, "method not found: " + method).dump();
}

int serve(Server& server) {
    std::ios::sync_with_stdio(false);
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const std::string answer = server.handle(line);
        if (!answer.empty()) {
            std::cout << answer << '\n';
            std::cout.flush();
        }
    }
    return 0;
}

}  // namespace mcp
}  // namespace plumemu
