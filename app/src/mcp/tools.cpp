#include "tools.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

#include "../core/system.h"
#include "bot.h"
#include <fstream>
#include <sstream>
#include "headless/headless_tools.h"

namespace plumemu {
namespace mcp {

namespace {
std::vector<std::filesystem::path> gRoots;

std::filesystem::path resolved(const std::string& p) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path r = fs::weakly_canonical(fs::absolute(fs::u8path(p), ec), ec);
    return ec ? fs::path() : r;
}

bool inside(const std::filesystem::path& file, const std::filesystem::path& root) {
    auto f = file.begin(), r = root.begin();
    for (; r != root.end(); ++r, ++f)
        if (f == file.end() || *f != *r) return false;
    return true;
}
}  // namespace

void setAllowedRoots(const std::vector<std::string>& roots) {
    gRoots.clear();
    for (const std::string& r : roots)
        if (!r.empty()) {
            const std::filesystem::path p = resolved(r);
            if (!p.empty()) gRoots.push_back(p);
        }
}

std::string checkPath(const std::string& path) {
    if (gRoots.empty()) return {};
    const std::filesystem::path p = resolved(path);
    if (!p.empty())
        for (const auto& root : gRoots)
            if (inside(p, root)) return {};
    return "path outside the folders this server may use (--root): " + path;
}

std::string base64(const std::vector<uint8_t>& b) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((b.size() + 2) / 3 * 4);
    for (size_t i = 0; i < b.size(); i += 3) {
        const uint32_t v = static_cast<uint32_t>(b[i]) << 16 | (i + 1 < b.size() ? b[i + 1] : 0) << 8 | (i + 2 < b.size() ? b[i + 2] : 0);
        out += t[v >> 18 & 63];
        out += t[v >> 12 & 63];
        out += i + 1 < b.size() ? t[v >> 6 & 63] : '=';
        out += i + 2 < b.size() ? t[v & 63] : '=';
    }
    return out;
}

void ToolResult::addPng(const std::vector<uint8_t>& png) { content.push_back({true, base64(png), "image/png"}); }

Json ToolResult::toJson() const {
    Json out = Json::object();
    Json items = Json::array();
    for (const Content& c : content) {
        Json item = Json::object();
        if (c.image) {
            item.set("type", "image");
            item.set("data", c.text);
            item.set("mimeType", c.mimeType);
        } else {
            item.set("type", "text");
            item.set("text", c.text);
        }
        items.push(std::move(item));
    }
    out.set("content", std::move(items));
    if (isError) out.set("isError", true);
    return out;
}

namespace {

// ---- Schemas ----
Json prop(const char* type, const char* description) {
    Json p = Json::object();
    p.set("type", type);
    p.set("description", description);
    return p;
}
Json arrayOf(const char* itemType, const char* description) {
    Json p = prop("array", description);
    Json items = Json::object();
    items.set("type", itemType);
    p.set("items", std::move(items));
    return p;
}
Json schema(std::initializer_list<std::pair<const char*, Json>> props, std::initializer_list<const char*> required = {}) {
    Json s = Json::object();
    s.set("type", "object");
    Json p = Json::object();
    for (const auto& kv : props) p.set(kv.first, kv.second);
    s.set("properties", std::move(p));
    Json r = Json::array();
    for (const char* name : required) r.push(name);
    s.set("required", std::move(r));
    return s;
}

// ---- Arguments ----
// An address or a count as a number or as text ("0xFF00", "$FF00", "65280").
bool number(const Json& v, long long* out) {
    if (v.isNumber()) {
        *out = v.asInt();
        return true;
    }
    if (!v.isString() || v.asString().empty()) return false;
    std::string s = v.asString();
    int base = 10;
    if (s[0] == '$') s = s.substr(1), base = 16;
    else if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s = s.substr(2), base = 16;
    char* end = nullptr;
    const long long n = std::strtoll(s.c_str(), &end, base);
    if (end == s.c_str() || *end) return false;
    *out = n;
    return true;
}

long long intArg(const Json& args, const char* key, long long fallback) {
    long long n = fallback;
    if (args.has(key)) number(args[key], &n);
    return n;
}

std::string hex(uint32_t v, int digits) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%0*X", digits, v);
    return buf;
}

std::vector<std::string> stringList(const Json& v) {
    std::vector<std::string> out;
    if (v.isArray())
        for (const Json& i : v.items()) out.push_back(i.asString());
    else if (v.isString()) {
        // "right+a", "right, a" or "right a"
        std::string cur;
        for (char c : v.asString() + " ") {
            if (c == '+' || c == ',' || c == ' ') {
                if (!cur.empty()) out.push_back(cur);
                cur.clear();
            } else cur += c;
        }
    }
    return out;
}

const ToolResult kNoGame = ToolResult::error("no game is loaded: call load_game first");

#define NEED_GAME() \
    if (!s.loaded()) return kNoGame

// ---- Tools ----
Json describe(Session& s) {
    Json j = Json::object();
    GameConsole& c = s.console();
    j.set("file", s.path());
    j.set("console", systemName(c.system()));
    j.set("frame", c.base().frames());
    j.set("refresh_hz", c.refreshRate());
    j.set("width", c.frame().width);
    j.set("height", c.frame().height);
    j.set("crc32", hex(s.gameCrc(), 8));
    Json players = Json::object();
    for (int i = 0; i < 2; ++i) {
        Json p = Json::object();
        p.set("controller", s.player(i).kind());
        Json held = Json::array();
        if (ManualController* m = s.manual(i))
            for (const std::string& b : pressedButtons(m->held())) held.push(b);
        p.set("holding", std::move(held));
        players.set(std::to_string(i + 1), std::move(p));
    }
    j.set("players", std::move(players));
    Json slots = Json::array();
    for (const std::string& n : s.stateSlots()) slots.push(n);
    j.set("state_slots", std::move(slots));
    return j;
}

ToolResult loadGame(Session& s, const Json& a) {
    const std::string path = a["path"].asString();
    if (path.empty()) return ToolResult::error("path is required");
    LoaderOptions& o = s.loaderOptions();
    o.neoGeoBios = a["neogeo_bios"].asString();
    o.neoGeoBiosKind = a["neogeo_bios_kind"].asString();
    o.colecoBios = a["coleco_bios"].asString();
    o.vectrexBios = a["vectrex_bios"].asString();
    o.atari5200Bios = a["atari5200_bios"].asString();
    o.lynxBoot = a["lynx_boot"].asString();
    o.pceSystemCard = a["system_card"].asString();
    std::string error;
    for (const char* key : {"path", "neogeo_bios", "coleco_bios", "vectrex_bios", "atari5200_bios", "lynx_boot", "system_card"})
        if (a.has(key) && !(error = checkPath(a[key].asString())).empty()) return ToolResult::error(error);
    if (!s.load(path, &error)) return ToolResult::error("cannot load the game: " + error);
    // One frame so there is a picture to see.
    s.step(1);
    return ToolResult::text(describe(s).dump());
}

ToolResult getInfo(Session& s, const Json&) {
    NEED_GAME();
    return ToolResult::text(describe(s).dump());
}

ToolResult stepResult(Session& s, const StepResult& r, bool picture, int scale) {
    Json j = Json::object();
    j.set("frame", r.frame);
    j.set("frames_run", r.ran);
    j.set("picture_hash", hex(r.pictureHash, 8));
    j.set("audio_peak", r.audioPeak);
    ToolResult out = ToolResult::text(j.dump());
    if (picture) {
        std::vector<uint8_t> png;
        int w = 0, h = 0;
        std::string error;
        if (s.screenshot(scale, &png, &w, &h, &error)) out.addPng(png);
        else out.addText(error);
    }
    return out;
}

ToolResult step(Session& s, const Json& a) {
    NEED_GAME();
    const long long frames = intArg(a, "frames", 1);
    if (frames < 0 || frames > 100000) return ToolResult::error("frames must be between 0 and 100000");
    const StepResult r = s.step(static_cast<long>(frames));
    return stepResult(s, r, a["screenshot"].asBool(false), static_cast<int>(intArg(a, "scale", 1)));
}

// The pad of a call: player (1 or 2), buttons, aim.
bool padArgs(const Json& a, int* player, plum::PadState* pad, std::string* error) {
    const long long p = intArg(a, "player", 1);
    if (p != 1 && p != 2) {
        *error = "player must be 1 or 2";
        return false;
    }
    *player = static_cast<int>(p) - 1;
    std::string bad;
    if (!pressButtons(*pad, stringList(a["buttons"]), &bad)) {
        *error = "'" + bad + "' is not a button; the buttons are: ";
        for (const std::string& n : buttonNames()) *error += n + " ";
        return false;
    }
    if (a.has("aim_x") || a.has("aim_y")) {
        pad->aimX = static_cast<int16_t>(intArg(a, "aim_x", -1));
        pad->aimY = static_cast<int16_t>(intArg(a, "aim_y", -1));
    }
    return true;
}

ToolResult setInput(Session& s, const Json& a) {
    NEED_GAME();
    int player = 0;
    plum::PadState pad;
    std::string error;
    if (!padArgs(a, &player, &pad, &error)) return ToolResult::error(error);
    ManualController* m = s.manual(player);
    if (!m) return ToolResult::error(std::string("player ") + std::to_string(player + 1) + " is driven by " + s.player(player).kind() + ", not by the client");
    const long long frames = a.has("frames") ? intArg(a, "frames", -1) : -1;
    m->set(pad, static_cast<long>(frames));
    Json j = Json::object();
    j.set("player", player + 1);
    Json held = Json::array();
    for (const std::string& b : pressedButtons(pad)) held.push(b);
    j.set("holding", std::move(held));
    j.set("until", frames < 0 ? "changed again" : "the next " + std::to_string(frames) + " frames");
    return ToolResult::text(j.dump());
}

// Press, run, let go, run: what a person does with a button, in one call. The slow mode's move.
ToolResult press(Session& s, const Json& a) {
    NEED_GAME();
    int player = 0;
    plum::PadState pad;
    std::string error;
    if (!padArgs(a, &player, &pad, &error)) return ToolResult::error(error);
    ManualController* m = s.manual(player);
    if (!m) return ToolResult::error(std::string("player ") + std::to_string(player + 1) + " is driven by " + s.player(player).kind() + ", not by the client");
    const long long hold = intArg(a, "hold_frames", 6), wait = intArg(a, "wait_frames", 10);
    if (hold < 1 || hold > 3600 || wait < 0 || wait > 3600) return ToolResult::error("hold_frames is 1-3600 and wait_frames 0-3600");
    m->set(pad, static_cast<long>(hold));
    StepResult r = s.step(static_cast<long>(hold));
    m->release();
    if (wait > 0) {
        const StepResult w = s.step(static_cast<long>(wait));
        r.ran += w.ran;
        r.frame = w.frame;
        r.pictureHash = w.pictureHash;
        r.audioPeak = std::max(r.audioPeak, w.audioPeak);
    }
    return stepResult(s, r, a["screenshot"].asBool(true), static_cast<int>(intArg(a, "scale", 1)));
}

ToolResult screenshot(Session& s, const Json& a) {
    NEED_GAME();
    std::vector<uint8_t> png;
    int w = 0, h = 0;
    std::string error;
    if (!s.screenshot(static_cast<int>(intArg(a, "scale", 1)), &png, &w, &h, &error)) return ToolResult::error(error);
    ToolResult r = ToolResult::text("frame " + std::to_string(s.console().base().frames()) + ", " + std::to_string(w) + "x" + std::to_string(h));
    r.addPng(png);
    if (a.has("path")) {
        const std::string path = a["path"].asString();
        if (const std::string why = checkPath(path); !why.empty()) return ToolResult::error(why);
        if (!plum::headless::writeFile(path, png.data(), png.size())) return ToolResult::error("cannot write " + path);
        r.addText("saved to " + path);
    }
    return r;
}

ToolResult readMemory(Session& s, const Json& a) {
    NEED_GAME();
    long long address = 0;
    if (!number(a["address"], &address) || address < 0) return ToolResult::error("address is required (a number or \"0x...\")");
    const long long length = intArg(a, "length", 16);
    if (length < 1 || length > 65536) return ToolResult::error("length must be 1-65536");
    const std::vector<uint8_t> bytes = s.readMemory(static_cast<uint32_t>(address), static_cast<uint32_t>(length));
    if (bytes.empty()) return ToolResult::error("nothing is mapped at address 0x" + hex(static_cast<uint32_t>(address), 4) + " (addresses are RetroAchievements' for this console)");
    std::string text;
    for (size_t i = 0; i < bytes.size(); i += 16) {
        text += hex(static_cast<uint32_t>(address + i), 6) + ":";
        for (size_t k = i; k < i + 16 && k < bytes.size(); ++k) text += " " + hex(bytes[k], 2);
        text += "\n";
    }
    if (bytes.size() < static_cast<size_t>(length)) text += "(only " + std::to_string(bytes.size()) + " of " + std::to_string(length) + " bytes are mapped)\n";
    return ToolResult::text(text);
}

ToolResult pokeMemory(Session& s, const Json& a) {
    NEED_GAME();
    long long address = 0;
    if (!number(a["address"], &address) || address < 0) return ToolResult::error("address is required");
    std::vector<uint8_t> bytes;
    const Json& v = a["bytes"];
    if (v.isArray()) {
        for (const Json& b : v.items()) {
            long long n = 0;
            if (!number(b, &n) || n < 0 || n > 255) return ToolResult::error("bytes are numbers 0-255");
            bytes.push_back(static_cast<uint8_t>(n));
        }
    } else if (v.isString()) {
        const std::string& t = v.asString();
        for (size_t i = 0; i + 1 < t.size();) {
            if (t[i] == ' ') { ++i; continue; }
            char* end = nullptr;
            const std::string pair = t.substr(i, 2);
            const long n = std::strtol(pair.c_str(), &end, 16);
            if (*end) return ToolResult::error("bytes as text are hex pairs: \"3F 00 A1\"");
            bytes.push_back(static_cast<uint8_t>(n));
            i += 2;
        }
    }
    if (bytes.empty()) return ToolResult::error("bytes is required: an array of numbers or hex pairs");
    s.poke(static_cast<uint32_t>(address), bytes, static_cast<long>(intArg(a, "frames", 1)));
    return ToolResult::text("will write " + std::to_string(bytes.size()) + " byte(s) at 0x" + hex(static_cast<uint32_t>(address), 4) + " on the next frame(s)");
}

ToolResult ramSearchStart(Session& s, const Json& a) {
    NEED_GAME();
    const std::string name = a.has("name") ? a["name"].asString() : "default";
    long long address = intArg(a, "address", 0);
    const long long length = intArg(a, "length", 0x10000);
    if (address < 0 || length < 1 || length > 0x1000000) return ToolResult::error("address >= 0 and length 1-16777216");
    std::string error;
    if (!s.searchStart(name, static_cast<uint32_t>(address), static_cast<uint32_t>(length), &error)) return ToolResult::error(error);
    return ToolResult::text("search '" + name + "' started over " + std::to_string(length) + " bytes from 0x" + hex(static_cast<uint32_t>(address), 4) +
                            ". Play on, then call ram_search_filter.");
}

ToolResult ramSearchFilter(Session& s, const Json& a) {
    NEED_GAME();
    const std::string name = a.has("name") ? a["name"].asString() : "default";
    const std::string mode = a["mode"].asString();
    Session::Filter f;
    if (mode == "changed") f = Session::Filter::Changed;
    else if (mode == "unchanged") f = Session::Filter::Unchanged;
    else if (mode == "increased") f = Session::Filter::Increased;
    else if (mode == "decreased") f = Session::Filter::Decreased;
    else if (mode == "equals") f = Session::Filter::Equals;
    else return ToolResult::error("mode is one of: changed, unchanged, increased, decreased, equals");
    const long long value = intArg(a, "value", 0);
    if (f == Session::Filter::Equals && (!a.has("value") || value < 0 || value > 255)) return ToolResult::error("equals needs value 0-255");
    std::vector<std::pair<uint32_t, uint8_t>> values;
    const long n = s.searchFilter(name, f, static_cast<int>(value), static_cast<size_t>(intArg(a, "limit", 32)), &values);
    if (n < 0) return ToolResult::error("no search called '" + name + "': call ram_search_start first");
    std::string text = std::to_string(n) + " candidate(s) left";
    if (!values.empty()) {
        text += ":\n";
        for (const auto& v : values) text += "0x" + hex(v.first, 4) + " = " + std::to_string(v.second) + "\n";
        if (static_cast<size_t>(n) > values.size()) text += "...\n";
    }
    return ToolResult::text(text);
}

ToolResult stateTool(Session& s, const Json& a, bool save) {
    NEED_GAME();
    std::string error;
    const std::string slot = a.has("slot") ? a["slot"].asString() : "default";
    bool ok;
    if (a.has("path"))
        if (const std::string why = checkPath(a["path"].asString()); !why.empty()) return ToolResult::error(why);
    if (a.has("path")) ok = save ? s.saveStateFile(a["path"].asString(), &error) : s.loadStateFile(a["path"].asString(), &error);
    else ok = save ? s.saveState(slot, &error) : s.loadState(slot, &error);
    if (!ok) return ToolResult::error(error);
    return ToolResult::text(std::string(save ? "saved " : "loaded ") + (a.has("path") ? a["path"].asString() : "slot '" + slot + "'"));
}

ToolResult reset(Session& s, const Json& a) {
    NEED_GAME();
    if (a["power_cycle"].asBool(false)) s.powerCycle();
    else s.reset();
    s.step(1);
    return ToolResult::text("done; frame " + std::to_string(s.console().base().frames()));
}

ToolResult defineBot(Session& s, const Json& a) {
    const std::string name = a["name"].asString();
    if (name.empty() || name == "manual") return ToolResult::error("name is required (and is not \"manual\")");
    Json spec = a["spec"];
    for (const char* key : {"path", "save_to"})
        if (a.has(key))
            if (const std::string why = checkPath(a[key].asString()); !why.empty()) return ToolResult::error(why);
    if (a.has("path")) {
        std::ifstream in(a["path"].asString());
        std::stringstream text;
        text << in.rdbuf();
        std::string error;
        if (!in || !Json::parse(text.str(), &spec, &error)) return ToolResult::error("cannot read a bot from " + a["path"].asString() + (error.empty() ? "" : ": " + error));
    }
    BotSpec parsed;
    std::string error;
    if (!BotSpec::parse(spec, &parsed, &error)) return ToolResult::error("invalid bot: " + error);
    s.bots()[name] = spec;
    if (a.has("save_to")) {
        std::ofstream out(a["save_to"].asString());
        out << spec.dump() << "\n";
        if (!out) return ToolResult::error("cannot write " + a["save_to"].asString());
    }
    return ToolResult::text("bot '" + name + "' defined: " + std::to_string(parsed.vars.size()) + " var(s), " + std::to_string(parsed.rules.size()) + " rule(s). Give it to a player with set_bot.");
}

ToolResult setBot(Session& s, const Json& a) {
    NEED_GAME();
    const long long p = intArg(a, "player", 2);
    if (p != 1 && p != 2) return ToolResult::error("player must be 1 or 2");
    const std::string name = a["bot"].asString();
    if (name.empty() || name == "manual") {
        s.setController(static_cast<int>(p) - 1, nullptr);
        return ToolResult::text("player " + std::to_string(p) + " is driven by the client again");
    }
    const auto it = s.bots().find(name);
    if (it == s.bots().end()) return ToolResult::error("no bot called '" + name + "': call define_bot first");
    BotSpec spec;
    std::string error;
    if (!BotSpec::parse(it->second, &spec, &error)) return ToolResult::error(error);
    s.setController(static_cast<int>(p) - 1, std::make_unique<BotController>(name, std::move(spec), static_cast<uint32_t>(intArg(a, "seed", 1))));
    return ToolResult::text("player " + std::to_string(p) + " is now played by bot '" + name + "' on every frame, with no model in the loop");
}

ToolResult botStatus(Session& s, const Json& a) {
    NEED_GAME();
    const long long p = intArg(a, "player", 2);
    if (p != 1 && p != 2) return ToolResult::error("player must be 1 or 2");
    const PlayerController& c = s.player(static_cast<int>(p) - 1);
    Json j = Json::object();
    j.set("controller", c.kind());
    Json pressed = Json::array();
    for (const std::string& b : pressedButtons(c.last())) pressed.push(b);
    j.set("pressed_last_frame", std::move(pressed));
    if (const BotController* bot = dynamic_cast<const BotController*>(&c)) {
        Json vars = Json::object();
        for (size_t i = 0; i < bot->spec().vars.size() && i < bot->values().size(); ++i) vars.set(bot->spec().vars[i].name, bot->values()[i]);
        j.set("vars", std::move(vars));
    }
    Json defined = Json::array();
    for (const auto& b : s.bots()) defined.push(b.first);
    j.set("defined_bots", std::move(defined));
    return ToolResult::text(j.dump());
}

std::vector<Tool> makeTools() {
    std::vector<Tool> t;
    auto add = [&](const char* name, const char* description, Json inputSchema, std::function<ToolResult(Session&, const Json&)> run) {
        t.push_back({name, description, std::move(inputSchema), std::move(run)});
    };
    const Json player = prop("integer", "1 or 2 (default 1).");
    const Json buttons = arrayOf("string", "Buttons: up down left right a b c x y z l r start select mode (and mouse_left/right/middle for a light gun). A console uses the ones its pad has.");
    const Json scale = prop("integer", "Picture size multiplier 1-8 (default 1).");

    add("load_game",
        "Loads a game (ROM, disc or MAME set) of any plumemu console and runs its first frame. Replaces the game being run. "
        "Firmware that is not next to the game can be given with the optional *_bios arguments.",
        schema({{"path", prop("string", "Absolute path of the game file.")},
                {"neogeo_bios", prop("string", "Neo Geo: path of neogeo.zip.")},
                {"neogeo_bios_kind", prop("string", "Neo Geo: aes (default), mvs or unibios.")},
                {"coleco_bios", prop("string", "ColecoVision: path of coleco.rom.")},
                {"vectrex_bios", prop("string", "Vectrex: path of vectrex.bin.")},
                {"atari5200_bios", prop("string", "Atari 5200: path of 5200.rom.")},
                {"lynx_boot", prop("string", "Lynx: path of the boot ROM.")},
                {"system_card", prop("string", "PC Engine CD: path of the System Card.")}},
               {"path"}),
        loadGame);
    add("get_info", "Describes the game being run: console, frame count, size of the picture, CRC-32, what each player holds and who drives them.", schema({}), getInfo);
    add("step",
        "Runs frames (one by default) with the buttons the players hold. Returns the frame number, a hash of the picture (equal pictures, equal hash) "
        "and the loudest audio sample. screenshot=true also returns the picture.",
        schema({{"frames", prop("integer", "Frames to run (default 1, at most 100000). The console runs at its own rate: 60 frames is about a second.")},
                {"screenshot", prop("boolean", "Also return the last picture.")},
                {"scale", scale}}),
        step);
    add("set_input",
        "Sets the buttons a player holds from now on (an empty list lets go of everything). With frames, they are held for that many frames of running and then released. "
        "Nothing runs: use step afterwards. For player 2 in a two-player game this is how a model plays.",
        schema({{"player", player}, {"buttons", buttons},
                {"frames", prop("integer", "Release after this many frames (default: hold until set_input is called again).")},
                {"aim_x", prop("integer", "Light gun: x in the picture's pixels.")}, {"aim_y", prop("integer", "Light gun: y.")}}),
        setInput);
    add("press",
        "Presses buttons for hold_frames frames, lets go and waits wait_frames more, then returns a screenshot: one move of a turn-based or slow game in one call. "
        "Frames are consumed, so the game keeps running in between.",
        schema({{"player", player}, {"buttons", buttons},
                {"hold_frames", prop("integer", "Frames the buttons are held (default 6).")},
                {"wait_frames", prop("integer", "Frames to run after letting go (default 10).")},
                {"screenshot", prop("boolean", "Return the picture (default true).")}, {"scale", scale}},
               {"buttons"}),
        press);
    add("screenshot", "The current picture as PNG, optionally also saved to a file.",
        schema({{"scale", scale}, {"path", prop("string", "Also write the PNG here.")}}), screenshot);
    add("read_memory",
        "Reads bytes of the console's memory, in the addresses RetroAchievements uses for that console (RAM starts at 0 on most; "
        "see its memory map). Returns a hex dump.",
        schema({{"address", prop("string", "Start, a number or \"0x1234\".")}, {"length", prop("integer", "Bytes (default 16, at most 65536).")}}, {"address"}),
        readMemory);
    add("poke_memory",
        "Writes bytes to RAM on the next frames, in the console's own CPU addresses (the ones cheat codes use, which are not always the same as read_memory's: "
        "e.g. the Mega Drive's work RAM is at 0xFF0000). The write is repeated every frame for `frames` frames, as a RAM cheat does.",
        schema({{"address", prop("string", "Where, a number or \"0x1234\".")},
                {"bytes", prop("array", "Bytes as numbers 0-255 or a string of hex pairs.")},
                {"frames", prop("integer", "Frames the write is repeated (default 1).")}},
               {"address", "bytes"}),
        pokeMemory);
    add("ram_search_start",
        "Starts a search for where the game keeps a value (lives, health, x position): takes every byte of a range as a candidate. "
        "Then play, and call ram_search_filter with how the value changed, until few candidates are left.",
        schema({{"name", prop("string", "Name of the search (default \"default\").")},
                {"address", prop("string", "First address (default 0).")}, {"length", prop("integer", "Bytes to search (default 65536).")}}),
        ramSearchStart);
    add("ram_search_filter",
        "Keeps the candidates of a search whose byte changed as asked since the last start or filter (or equals a value now).",
        schema({{"name", prop("string", "Name of the search (default \"default\").")},
                {"mode", prop("string", "changed, unchanged, increased, decreased or equals.")},
                {"value", prop("integer", "For equals: the byte, 0-255.")}, {"limit", prop("integer", "Candidates to list (default 32).")}},
               {"mode"}),
        ramSearchFilter);
    add("save_state", "Saves the whole console to a slot in memory (default slot) or to a file.",
        schema({{"slot", prop("string", "Slot name.")}, {"path", prop("string", "Write a savestate file instead.")}}),
        [](Session& s, const Json& a) { return stateTool(s, a, true); });
    add("load_state", "Goes back to a saved state (slot in memory or file).",
        schema({{"slot", prop("string", "Slot name.")}, {"path", prop("string", "Read a savestate file instead.")}}),
        [](Session& s, const Json& a) { return stateTool(s, a, false); });
    add("reset", "The console's reset button (RAM is kept), or with power_cycle a switch off and on.",
        schema({{"power_cycle", prop("boolean", "Switch off and on instead.")}}), reset);
    add("define_bot",
        "Defines a bot: a player the emulator plays by itself on every frame from the game's RAM, with no model in the loop (fast enough for fighting or platform games). "
        "spec is {vars: {name: {address, size 1-4, big_endian?, signed?}}, rules: [{when: [{var, op, value | var2 (+offset)}], press: [buttons], every?, for?, chance?}]}. "
        "op is == != < <= > >= & !&. Every rule whose conditions hold presses its buttons; every/for press only the first `for` frames of each `every`; chance is a percent. "
        "Variables use read_memory's addresses: find them with ram_search_start/filter. Example: {\"vars\":{\"me\":{\"address\":\"0x0300\",\"size\":2},\"foe\":{\"address\":\"0x0310\",\"size\":2}},"
        "\"rules\":[{\"when\":[{\"var\":\"me\",\"op\":\"<\",\"var2\":\"foe\",\"offset\":-24}],\"press\":[\"right\"]},{\"when\":[],\"press\":[\"b\"],\"every\":20,\"for\":3}]}.",
        schema({{"name", prop("string", "Name of the bot.")}, {"spec", prop("object", "The bot (see above).")},
                {"path", prop("string", "Read the spec from this JSON file instead.")}, {"save_to", prop("string", "Also write the spec to this JSON file.")}},
               {"name"}),
        defineBot);
    add("set_bot", "Gives a player to a defined bot (default player 2), which plays it on every frame during step; bot \"manual\" gives it back to set_input/press.",
        schema({{"player", player}, {"bot", prop("string", "Bot name, or \"manual\".")}, {"seed", prop("integer", "Seed of its random numbers (default 1; same seed, same game).")}}, {"bot"}),
        setBot);
    add("bot_status", "Who drives a player (default 2), what it pressed on the last frame and, for a bot, the values of its variables: to see why it does what it does.",
        schema({{"player", player}}), botStatus);
    return t;
}

}  // namespace

const std::vector<Tool>& tools() {
    static const std::vector<Tool> all = makeTools();
    return all;
}

}  // namespace mcp
}  // namespace plumemu
