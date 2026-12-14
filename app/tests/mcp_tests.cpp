// plumemu-mcp's tests: its JSON, the protocol and the tools, on a tiny NES program made here
// (it counts frames in RAM and copies what both pads press), without a real game.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "mcp/json.h"
#include "mcp/server.h"
#include "mcp/tools.h"

using plumemu::mcp::Json;
using plumemu::mcp::Server;

static int failures = 0;
#define CHECK(cond)                                                      \
    do {                                                                 \
        if (!(cond)) {                                                   \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            ++failures;                                                  \
        }                                                                \
    } while (0)

// A request line and the parsed answer.
static Json call(Server& server, const std::string& line) {
    const std::string answer = server.handle(line);
    Json j;
    std::string error;
    if (!Json::parse(answer, &j, &error)) {
        std::printf("not JSON: '%s' (%s)\n", answer.c_str(), error.c_str());
        ++failures;
    }
    return j;
}

static int nextId = 1;
static Json tool(Server& server, const std::string& name, const std::string& args = "{}") {
    return call(server, "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(nextId++) + ",\"method\":\"tools/call\",\"params\":{\"name\":\"" +
                            name + "\",\"arguments\":" + args + "}}");
}
static bool isError(const Json& response) { return response["result"]["isError"].asBool(false); }

static void jsonTests() {
    Json j;
    std::string error;
    CHECK(Json::parse("{\"a\":[1,2.5,\"x\\n\\u00e9\\ud83d\\ude00\"],\"b\":{\"c\":null,\"d\":true}}", &j, &error));
    CHECK(j["a"].size() == 3);
    CHECK(j["a"][1].asNumber() == 2.5);
    CHECK(j["a"][2].asString() == "x\n\xC3\xA9\xF0\x9F\x98\x80");
    CHECK(j["b"]["c"].isNull() && j["b"]["d"].asBool());
    CHECK(!j.has("zzz") && j["zzz"].isNull());
    CHECK(j.dump() == "{\"a\":[1,2.5,\"x\\n\xC3\xA9\xF0\x9F\x98\x80\"],\"b\":{\"c\":null,\"d\":true}}");
    CHECK(!Json::parse("{\"a\":", &j, &error));
    CHECK(!Json::parse("[1,2] x", &j, &error));
    CHECK(!Json::parse("{\"a\" 1}", &j, &error));
    CHECK(!Json::parse("\"\\q\"", &j, &error));
}

// An NES cartridge: waits for vblank, counts frames in $10, copies pad 1's A to $11 and pad 2's to $12.
static std::string writeNesProgram(const std::filesystem::path& dir) {
    std::vector<uint8_t> rom = {'N', 'E', 'S', 0x1A, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::vector<uint8_t> prg(16384, 0xEA);
    const uint8_t code[] = {0x78, 0xD8, 0xA2, 0xFF, 0x9A, 0xA9, 0x00, 0x8D, 0x00, 0x20, 0x8D, 0x01, 0x20,
                            0xAD, 0x02, 0x20, 0x10, 0xFB,              // wait for vblank
                            0xEE, 0x10, 0x00,                          // inc $10
                            0xA9, 0x01, 0x8D, 0x16, 0x40, 0xA9, 0x00, 0x8D, 0x16, 0x40,  // strobe
                            0xAD, 0x16, 0x40, 0x29, 0x01, 0x85, 0x11,  // $11 = pad 1 A
                            0xAD, 0x17, 0x40, 0x29, 0x01, 0x85, 0x12,  // $12 = pad 2 A
                            0x4C, 0x0D, 0x80};
    std::copy(std::begin(code), std::end(code), prg.begin());
    prg[0x3FFC] = 0x00, prg[0x3FFD] = 0x80;  // reset
    rom.insert(rom.end(), prg.begin(), prg.end());
    rom.insert(rom.end(), 8192, 0);
    const std::filesystem::path path = dir / "counter.nes";
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
    return path.string();
}

static std::string json(const std::string& s) {
    Json j(s);
    return j.dump();
}

static void protocolTests() {
    Server server;
    Json r = call(server, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-03-26\"}}");
    CHECK(r["result"]["protocolVersion"].asString() == "2025-03-26");
    CHECK(r["result"]["serverInfo"]["name"].asString() == "plumemu");
    CHECK(server.handle("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}").empty());
    CHECK(call(server, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"ping\"}")["result"].isObject());
    r = call(server, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/list\"}");
    CHECK(r["result"]["tools"].size() >= 10);
    CHECK(r["result"]["tools"][size_t(0)]["inputSchema"]["type"].asString() == "object");
    CHECK(call(server, "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"nope\"}")["error"]["code"].asInt() == -32601);
    CHECK(call(server, "garbage")["error"]["code"].asInt() == -32700);
    CHECK(call(server, "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{\"name\":\"zzz\"}}")["error"]["code"].asInt() == -32602);
    // Without a game, a tool says so as a tool error, not as a protocol one.
    CHECK(isError(tool(server, "step")));
    CHECK(isError(tool(server, "load_game", "{\"path\":\"/does/not/exist.nes\"}")));
}

static std::string firstText(const Json& response) {
    const Json& c = response["result"]["content"][size_t(0)];
    return c["text"].asString();
}

static void gameTests(const std::string& rom) {
    Server server;
    Json r = tool(server, "load_game", "{\"path\":" + json(rom) + "}");
    CHECK(!isError(r));
    Json info;
    CHECK(Json::parse(firstText(r), &info, nullptr));
    CHECK(info["console"].asString() == "NES");
    CHECK(info["width"].asInt() == 256);

    // Frames run, and RAM shows it.
    r = tool(server, "step", "{\"frames\":10}");
    Json stepped;
    CHECK(Json::parse(firstText(r), &stepped, nullptr));
    CHECK(stepped["frame"].asInt() == 11);
    r = tool(server, "read_memory", "{\"address\":\"0x10\",\"length\":3}");
    CHECK(!isError(r));
    CHECK(firstText(r).find("000010: 0A") == 0 || firstText(r).find("000010: 0B") == 0 || firstText(r).find("000010: 09") == 0);

    // Player 1 and player 2 are different pads.
    CHECK(!isError(tool(server, "set_input", "{\"player\":2,\"buttons\":[\"a\"]}")));
    tool(server, "step", "{\"frames\":3}");
    r = tool(server, "read_memory", "{\"address\":\"0x11\",\"length\":2}");
    CHECK(firstText(r).find("000011: 00 01") == 0);
    CHECK(!isError(tool(server, "set_input", "{\"player\":2,\"buttons\":[]}")));
    // A timed press lets go by itself; press runs, lets go and runs again.
    CHECK(!isError(tool(server, "set_input", "{\"player\":1,\"buttons\":\"a\",\"frames\":2}")));
    tool(server, "step", "{\"frames\":2}");
    r = tool(server, "read_memory", "{\"address\":\"0x11\",\"length\":2}");
    CHECK(firstText(r).find("000011: 01 00") == 0);
    tool(server, "step", "{\"frames\":2}");
    r = tool(server, "read_memory", "{\"address\":\"0x11\",\"length\":1}");
    CHECK(firstText(r).find("000011: 00") == 0);
    r = tool(server, "press", "{\"player\":1,\"buttons\":[\"a\"],\"hold_frames\":3,\"wait_frames\":2}");
    CHECK(!isError(r));
    CHECK(r["result"]["content"].size() == 2 && r["result"]["content"][1]["type"].asString() == "image");
    CHECK(isError(tool(server, "press", "{\"buttons\":[\"turbo\"]}")));
    CHECK(isError(tool(server, "set_input", "{\"player\":3}")));

    // A picture is a PNG.
    r = tool(server, "screenshot", "{\"scale\":2}");
    CHECK(r["result"]["content"][1]["mimeType"].asString() == "image/png");
    CHECK(r["result"]["content"][1]["data"].asString().compare(0, 8, "iVBORw0K") == 0);

    // Poking RAM: it holds for the frames asked, and a save state goes back in time.
    CHECK(!isError(tool(server, "poke_memory", "{\"address\":\"0x40\",\"bytes\":[7,8]}")));
    tool(server, "step", "{\"frames\":1}");
    r = tool(server, "read_memory", "{\"address\":\"0x40\",\"length\":2}");
    CHECK(firstText(r).find("000040: 07 08") == 0);
    CHECK(!isError(tool(server, "save_state", "{\"slot\":\"a\"}")));
    tool(server, "step", "{\"frames\":20}");
    r = tool(server, "get_info");
    Json now;
    Json::parse(firstText(r), &now, nullptr);
    CHECK(!isError(tool(server, "load_state", "{\"slot\":\"a\"}")));
    r = tool(server, "get_info");
    Json back;
    Json::parse(firstText(r), &back, nullptr);
    CHECK(back["frame"].asInt() == now["frame"].asInt() - 20);
    CHECK(isError(tool(server, "load_state", "{\"slot\":\"missing\"}")));

    // A bot plays player 2 on its own: A on the frames whose counter is odd, so $12 follows $10's low bit.
    const std::string spec = "{\"vars\":{\"n\":{\"address\":16}},\"rules\":[{\"when\":[{\"var\":\"n\",\"op\":\"&\",\"value\":1}],\"press\":[\"a\"]}]}";
    CHECK(!isError(tool(server, "define_bot", "{\"name\":\"odd\",\"spec\":" + spec + "}")));
    CHECK(isError(tool(server, "define_bot", "{\"name\":\"bad\",\"spec\":{\"rules\":[{\"press\":[\"a\"],\"when\":[{\"var\":\"zz\",\"op\":\"==\",\"value\":1}]}]}}")));
    CHECK(isError(tool(server, "set_bot", "{\"bot\":\"nope\"}")));
    CHECK(!isError(tool(server, "set_bot", "{\"player\":2,\"bot\":\"odd\"}")));
    CHECK(isError(tool(server, "set_input", "{\"player\":2,\"buttons\":[\"a\"]}")));
    int agree = 0, pressedFrames = 0;
    for (int i = 0; i < 12; ++i) {
        tool(server, "step", "{\"frames\":1}");
        r = tool(server, "read_memory", "{\"address\":16,\"length\":3}");
        const std::string t = firstText(r);
        const int counter = std::stoi(t.substr(8, 2), nullptr, 16), a2 = std::stoi(t.substr(14, 2), nullptr, 16);
        // The bot decided from the counter before the frame, the program read the pad during it.
        if (a2 == (((counter - 1) & 1))) ++agree;
        pressedFrames += a2;
    }
    CHECK(agree == 12);
    CHECK(pressedFrames > 3 && pressedFrames < 9);
    r = tool(server, "bot_status");
    CHECK(firstText(r).find("bot:odd") != std::string::npos && firstText(r).find("\"n\":") != std::string::npos);
    CHECK(!isError(tool(server, "set_bot", "{\"player\":2,\"bot\":\"manual\"}")));

    // Searching RAM: only the frame counter changes every frame.
    CHECK(!isError(tool(server, "ram_search_start", "{\"address\":0,\"length\":2048}")));
    tool(server, "step", "{\"frames\":1}");
    r = tool(server, "ram_search_filter", "{\"mode\":\"changed\"}");
    CHECK(firstText(r).find("0x0010") != std::string::npos);
    tool(server, "step", "{\"frames\":1}");
    r = tool(server, "ram_search_filter", "{\"mode\":\"increased\"}");
    CHECK(firstText(r).find("1 candidate(s) left") == 0);
    CHECK(isError(tool(server, "ram_search_filter", "{\"name\":\"nope\",\"mode\":\"changed\"}")));

    CHECK(!isError(tool(server, "reset", "{\"power_cycle\":true}")));
}

// With --root, paths outside the allowed folders are refused, ".." included.
static void rootTests(const std::filesystem::path& dir) {
    using namespace plumemu::mcp;
    const std::filesystem::path inner = dir / "allowed";
    std::filesystem::create_directories(inner);
    setAllowedRoots({inner.string()});
    CHECK(checkPath((inner / "a.png").string()).empty());
    CHECK(!checkPath((dir / "b.png").string()).empty());
    CHECK(!checkPath((inner / ".." / "b.png").string()).empty());
    CHECK(!checkPath("/etc/passwd").empty());
    setAllowedRoots({});
    CHECK(checkPath("/etc/passwd").empty());
}

int main() {
    jsonTests();
    protocolTests();
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "plumemu_mcp_test";
    std::filesystem::create_directories(dir);
    rootTests(dir);
    gameTests(writeNesProgram(dir));
    std::filesystem::remove_all(dir);
    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::puts("mcp tests passed");
    return 0;
}
