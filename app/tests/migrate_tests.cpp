// plumemu takes in plumsg's and plumnin's data the first time it starts (frontend/migrate.h).
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

#include "frontend/migrate.h"
#include "frontend/settings.h"

namespace fs = std::filesystem;
using namespace plumemu;

static int failures = 0;
#define CHECK(c)                                                          \
    do {                                                                  \
        if (!(c)) {                                                       \
            std::fprintf(stderr, "%s:%d: falla %s\n", __FILE__, __LINE__, #c); \
            ++failures;                                                   \
        }                                                                 \
    } while (0)

static void write(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
static std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

int main(int argc, char** argv) {
    const fs::path root = fs::u8path(argc > 1 ? argv[1] : "migrate_test");
    fs::remove_all(root);
    // ~/.local/share/<org>/<app>, as SDL_GetPrefPath makes them.
    const fs::path sg = root / "plumsg" / "plumsg", nin = root / "plumnin" / "plumnin", emu = root / "plumemu" / "plumemu";
    write(sg / "plumsg.ini", "[library]\nfolder = /juegos/sega\n\n[console]\nregion = europe\npad2 = 3\n");
    write(sg / "states" / "Sonic.s0", "sonic");
    write(sg / "cheats" / "Sonic.txt", "si ABCD-EFGH\n");
    write(sg / "covers" / "Sonic.png", "png");
    write(sg / "sound" / "Sonic.instruments", "a");
    write(nin / "plumnin.ini",
          "[audio]\nsynth = yes\nsynth_chip = 20\n\n[library]\nfolder = /juegos/nintendo\nfolder = /juegos/sega\n\n"
          "[console]\npad2 = none\n");
    write(nin / "states" / "Mario.s0", "mario");
    write(nin / "states" / "Sonic.s0", "otro");  // plumsg's wins
    write(nin / "covers" / "NES" / "Mario.png", "png");
    fs::create_directories(emu);
    const std::string dir = (emu / "").u8string(), ini = (emu / "plumemu.ini").u8string();

    const std::vector<OldProgram> old = oldPrograms(dir);
    CHECK(old.size() == 2);
    CHECK(old.size() == 2 && !old[0].nintendo && old[1].nintendo);

    const Migration m = migrateOldData(dir, ini, old);
    CHECK(m.from.size() == 2);
    CHECK(m.files == 6);
    CHECK(read(emu / "states" / "Sonic.s0") == "sonic");
    CHECK(read(emu / "states" / "Mario.s0") == "mario");
    CHECK(fs::exists(emu / "covers" / "NES" / "Mario.png"));
    CHECK(fs::exists(emu / "sound" / "Sonic.instruments"));
    CHECK(!fs::exists(emu / "plumsg.ini") && !fs::exists(emu / "plumnin.ini"));

    // plumsg's settings, with plumnin's folder and second pad.
    const Settings s = Settings::load(ini);
    CHECK(s.region == Region::EuropePal);
    CHECK(s.portsOf(ConsoleSystem::MegaDrive)[1] == Device::Pad3);
    CHECK(s.portsOf(ConsoleSystem::MasterSystem)[1] == Device::SmsPad);
    CHECK(s.portsOf(ConsoleSystem::Nes)[1] == Device::None);
    CHECK(s.portsOf(ConsoleSystem::Snes)[1] == Device::None);
    CHECK(s.libraryFolders.size() == 2);
    CHECK(s.libraryFolders.size() == 2 && s.libraryFolders[1] == "/juegos/nintendo");
    CHECK(!s.synth);  // plumsg's sound settings win

    // Once there is a plumemu.ini, nothing again.
    write(nin / "states" / "Zelda.s0", "zelda");
    CHECK(migrateOldData(dir, ini, old).from.empty());
    CHECK(!fs::exists(emu / "states" / "Zelda.s0"));

    // Only plumnin: its settings under plumemu's names.
    fs::remove_all(emu);
    fs::remove_all(root / "plumsg");
    fs::create_directories(emu);
    const Migration n = migrateOldData(dir, ini, oldPrograms(dir));
    CHECK(n.from.size() == 1);
    const Settings t = Settings::load(ini);
    CHECK(t.synth);
    CHECK(t.chipMix == 20);
    CHECK(t.portsOf(ConsoleSystem::Nes)[1] == Device::None);
    CHECK(t.portsOf(ConsoleSystem::MegaDrive)[1] == Device::Pad6);

    // Neither: no plumemu.ini written.
    fs::remove_all(root);
    fs::create_directories(emu);
    CHECK(migrateOldData(dir, ini, oldPrograms(dir)).from.empty());
    CHECK(!fs::exists(emu / "plumemu.ini"));
    fs::remove_all(root);

    // Each console's ports in plumemu.ini: written and read back, and only what each takes.
    {
        Settings p;
        p.portsOf(ConsoleSystem::MegaDrive) = {Device::Pad3, Device::Justifier};
        p.portsOf(ConsoleSystem::MasterSystem) = {Device::LightPhaser, Device::Paddle};
        p.portsOf(ConsoleSystem::Snes)[1] = Device::SuperScope;
        p.portsOf(ConsoleSystem::PcEngine)[0] = Device::Pad;
        std::stringstream text;
        p.write(text);
        Settings q;
        Settings::parse(text, q);
        CHECK(q.ports == p.ports);
        std::istringstream wrong("[console]\nports_snes = pad, zapper\nports_32x = 3, menacer\nports_gameboy = none\n"
                                 "ports_mastersystem = pad, phaser\n");
        Settings r;
        Settings::parse(wrong, r);
        CHECK(r.portsOf(ConsoleSystem::Snes)[1] == Device::Pad);       // the Zapper is the NES's
        CHECK(r.portsOf(ConsoleSystem::Mega32X)[0] == Device::Pad3);
        CHECK(r.portsOf(ConsoleSystem::Mega32X)[1] == Device::Pad6);   // no light gun on the 32X
        CHECK(r.ports[static_cast<size_t>(ConsoleSystem::GameBoy)] == defaultPorts()[static_cast<size_t>(ConsoleSystem::GameBoy)]);
        CHECK(r.portsOf(ConsoleSystem::MasterSystem)[0] == Device::SmsPad);
        CHECK(r.portsOf(ConsoleSystem::MasterSystem)[1] == Device::LightPhaser);
        // The old keys, onto the consoles they were for.
        std::istringstream old("[console]\npad1 = phaser\npad2 = menacer\nnintendo_pad2 = zapper\n");
        Settings o;
        Settings::parse(old, o);
        CHECK(o.portsOf(ConsoleSystem::MasterSystem)[0] == Device::LightPhaser);
        CHECK(o.portsOf(ConsoleSystem::MegaDrive)[0] == Device::Pad6);
        CHECK(o.portsOf(ConsoleSystem::MegaDrive)[1] == Device::Menacer);
        CHECK(o.portsOf(ConsoleSystem::Nes)[1] == Device::Zapper);
        CHECK(o.portsOf(ConsoleSystem::Snes)[1] == Device::Pad);
        // What a handheld has, and that the Game Boy takes nothing in a port.
        CHECK(consoleControls(ConsoleSystem::GameBoy).realPorts == 0 && !hasPortChoices(ConsoleSystem::GameBoy));
        CHECK(consoleControls(ConsoleSystem::GameBoy).buttons[static_cast<size_t>(PadSlot::X)] == nullptr);
        CHECK(hasPortChoices(ConsoleSystem::Nes) && hasPortChoices(ConsoleSystem::PcEngine));
        CHECK(consoleControls(ConsoleSystem::Atari5200).realPorts == 4);
    }

    if (failures) std::fprintf(stderr, "%d fallos\n", failures);
    else std::printf("migración: todo bien\n");
    return failures ? 1 : 0;
}
