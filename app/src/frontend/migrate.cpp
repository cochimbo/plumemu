#include "migrate.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <system_error>

namespace plumemu {

namespace fs = std::filesystem;

namespace {

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::vector<std::string> readLines(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

// An .ini's line "key = value" in [section]: its key and value, or false.
bool keyValue(const std::string& line, std::string* key, std::string* value) {
    const std::string t = trimmed(line);
    if (t.empty() || t[0] == '#' || t[0] == ';' || t[0] == '[') return false;
    const size_t eq = t.find('=');
    if (eq == std::string::npos) return false;
    *key = trimmed(t.substr(0, eq));
    *value = trimmed(t.substr(eq + 1));
    return true;
}

std::string sectionOf(const std::string& line) {
    const std::string t = trimmed(line);
    return t.size() > 2 && t.front() == '[' && t.back() == ']' ? t.substr(1, t.size() - 2) : std::string();
}

// plumnin.ini as plumemu reads it: its synthesizer and second pad under plumemu's names.
void nintendoKeys(std::vector<std::string>& lines) {
    std::string section;
    for (std::string& line : lines) {
        if (const std::string s = sectionOf(line); !s.empty()) section = s;
        std::string key, value;
        if (!keyValue(line, &key, &value)) continue;
        if (section == "audio" && key == "synth") line = std::string("mode = ") + (value == "yes" ? "synthesizer" : "original");
        else if (section == "audio" && key == "synth_chip") line = "chip_mix = " + value;
        else if (section == "console" && key == "pad2") line = "nintendo_pad2 = " + value;
    }
}

// Adds plumnin's library folders and second pad to plumsg's settings.
void addNintendo(std::vector<std::string>& lines, const std::vector<std::string>& nintendo) {
    std::vector<std::string> folders, have;
    std::string pad2, section;
    for (const std::string& line : nintendo) {
        if (const std::string s = sectionOf(line); !s.empty()) section = s;
        std::string key, value;
        if (!keyValue(line, &key, &value)) continue;
        if (section == "library" && key == "folder") folders.push_back(value);
        if (section == "console" && key == "pad2") pad2 = value;
    }
    section.clear();
    for (const std::string& line : lines) {
        if (const std::string s = sectionOf(line); !s.empty()) section = s;
        std::string key, value;
        if (section == "library" && keyValue(line, &key, &value) && key == "folder") have.push_back(value);
    }
    std::vector<std::string> add;
    for (const std::string& f : folders)
        if (std::find(have.begin(), have.end(), f) == have.end() && std::find(add.begin(), add.end(), f) == add.end())
            add.push_back("folder = " + f);
    // Each goes in at the end of its section (after its last key), or in a section of its
    // own at the end.
    auto insert = [&](const std::string& name, const std::vector<std::string>& extra) {
        if (extra.empty()) return;
        for (size_t i = 0; i < lines.size(); ++i)
            if (sectionOf(lines[i]) == name) {
                size_t at = i + 1;
                for (size_t j = i + 1; j < lines.size() && sectionOf(lines[j]).empty(); ++j)
                    if (!trimmed(lines[j]).empty()) at = j + 1;
                lines.insert(lines.begin() + static_cast<long>(at), extra.begin(), extra.end());
                return;
            }
        lines.push_back("[" + name + "]");
        lines.insert(lines.end(), extra.begin(), extra.end());
    };
    insert("library", add);
    if (!pad2.empty()) insert("console", {"nintendo_pad2 = " + pad2});
}

// Copies the files of `from` into `to` that `to` does not have yet, but `skip` (the old
// .ini, written on its own).
int copyTree(const fs::path& from, const fs::path& to, const fs::path& skip) {
    int copied = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(from, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code e;
        if (!it->is_regular_file(e) || fs::equivalent(it->path(), skip, e)) continue;
        const fs::path target = to / fs::relative(it->path(), from, e);
        if (e || fs::exists(target, e)) continue;
        fs::create_directories(target.parent_path(), e);
        if (fs::copy_file(it->path(), target, e) && !e) ++copied;
    }
    return copied;
}

}  // namespace

std::vector<OldProgram> oldPrograms(const std::string& dir) {
    std::vector<OldProgram> out;
    const fs::path here = fs::u8path(dir);
    // SDL_GetPrefPath's folders are <org>/<app>: plumemu/plumemu beside plumsg/plumsg.
    const fs::path prefs = (here / "").parent_path().parent_path().parent_path();
    for (const auto& [name, nintendo] : {std::pair<const char*, bool>{"plumsg", false}, {"plumnin", true}}) {
        const std::string ini = std::string(name) + ".ini";
        std::error_code ec;
        if (fs::is_regular_file(here / ini, ec)) {  // portable: in the same folder
            out.push_back({dir, ini, nintendo});
            continue;
        }
        const fs::path other = prefs / name / name;
        if (fs::is_directory(other, ec)) out.push_back({(other / "").u8string(), ini, nintendo});
    }
    return out;
}

Migration migrateOldData(const std::string& dir, const std::string& ini, const std::vector<OldProgram>& old) {
    Migration m;
    std::error_code ec;
    const fs::path iniPath = fs::u8path(ini);
    if (fs::exists(iniPath, ec)) return m;
    std::vector<std::string> settings, nintendo;
    bool haveSettings = false;
    for (const OldProgram& p : old) {
        const fs::path from = fs::u8path(p.dir);
        if (!fs::is_directory(from, ec)) continue;
        m.from.push_back(p.dir);
        const fs::path oldIni = from / fs::u8path(p.iniName);
        if (!fs::equivalent(from, fs::u8path(dir), ec)) m.files += copyTree(from, fs::u8path(dir), oldIni);
        if (!fs::is_regular_file(oldIni, ec)) continue;
        std::vector<std::string> lines = readLines(oldIni);
        if (p.nintendo) nintendo = lines;
        if (haveSettings) continue;
        if (p.nintendo) nintendoKeys(lines);
        settings = std::move(lines);
        haveSettings = true;
        nintendo.clear();  // its own settings: nothing to add
    }
    if (!haveSettings) return m;
    if (!nintendo.empty()) addNintendo(settings, nintendo);
    fs::create_directories(iniPath.parent_path(), ec);
    std::ofstream out(iniPath, std::ios::binary);
    for (const std::string& line : settings) out << line << "\n";
    return m;
}

}  // namespace plumemu
