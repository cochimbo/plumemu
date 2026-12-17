#include "frontend/app_main.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <ctime>
#include <filesystem>

#include "../../../nintendo/src/core/gb/gb.h"
#include "../../../nintendo/src/core/gba/gba.h"
#include "../../../nintendo/src/core/test_console.h"
#include "../../../pcengine/src/core/game_file.h"
#include "../../../wonderswan/src/core/game_file.h"
#include "../../../atari/src/core/game_file.h"
#include "../../../neogeo/src/core/game_file.h"
#include "../../../ngpocket/src/core/game_file.h"
#include "../../../coleco/src/core/game_file.h"
#include "../../../msx/src/core/game_file.h"
#include "../../../virtualboy/src/core/game_file.h"
#include "../../../vectrex/src/core/game_file.h"
#include "../../../sega/src/core/level_reader.h"
#include "../../../nintendo/src/core/level_reader.h"
#include "../../../pcengine/src/core/level_reader.h"
#include "../../../msx/src/core/level_reader.h"
#include "../../../wonderswan/src/core/level_reader.h"
#include "../../../nintendo/src/core/nes/nes.h"
#include "../../../sega/src/core/cheats.h"
#include "../../../sega/src/core/system.h"
#include "../core/system.h"
#include "frontend/migrate.h"
#include "render/profile3d.h"
#include "stb_image.h"

namespace plumemu {

using plumsg::MegaDrive;
using plumsg::PadType;
using plumsg::isLightGun;
using plumsg::isMasterSystemController;

namespace {

// What a Mega Drive instrument sounds as, for the Partitura.
std::string rolandSoundName(const plumsg::RolandSound& sound, uint32_t fp) {
    const plumsg::RolandSound::Assignment a = sound.assignmentFor(fp);
    if (sound.followOnly() || a.original || a.program < 0) return tr("Sonido original");
    return plumsg::RolandSound::programName(a.program);
}

// And a Nintendo one.
std::string nintendoSoundName(const plumnin::SynthMusic& synth, uint32_t fp) {
    const plumnin::SynthMusic::Assignment a = synth.assignmentFor(fp);
    if (synth.followOnly() || a.original || a.program < 0) return tr("Sonido original");
    return plumnin::SynthMusic::programName(a.program);
}

}  // namespace

const char* const kHelp = N_(
    "plumemu [juego] [opciones]\n\n"
    "  juego                  cartucho de Mega Drive, 32X, Master System o Game Gear (.md .gen .bin .smd\n"
    "                         .32x .sms .gg), disco de Mega CD (.cue .chd .iso) o cartucho de Game Boy,\n"
    "                         Game Boy Color, NES, Super Nintendo o Game Boy Advance (.gb .gbc .nes .sfc\n"
    "                         .smc .gba), HuCard de\n"
    "                         PC Engine (.pce), disco de PC Engine CD (.cue .chd), cartucho de\n"
    "                         WonderSwan o WonderSwan Color (.ws .wsc), cartucho de Atari 2600, 7800, 5200\n"
    "                         o Lynx (.a26 .a78 .a52 .lnx), juego de Neo Geo (un .zip como los de MAME), o un .zip\n"
    "                         o .7z\n"
    "  --fullscreen           abrir a pantalla completa\n"
    "  --windowed             abrir en ventana\n"
    "  --console-mode         para jugar con mando (Steam Deck, ROG Ally...): pantalla completa,\n"
    "                         biblioteca y letra grande (--desktop-mode para no usarlo)\n"
    "  --3d / --2d            con o sin la vista pseudo-3D\n"
    "  --filter f             none, scanlines, crt o lcd\n"
    "  --upscaling u          none, xbr o anime4k (experimental)\n"
    "  --fps                  mostrar el contador de FPS con su gráfica\n"
    "  --region r             auto, jp, us o eu\n"
    "  --load-state N         cargar el estado guardado N (0-9) del juego\n"
    "  --host                 alojar una partida en red con el juego (puerto del menú Red)\n"
    "  --join direccion       unirse a la partida en red de ese anfitrión (IP:puerto)\n"
    "  --library carpeta      abrir la biblioteca de esa carpeta (se puede repetir)\n"
    "  --bios                 abrir la ventana de las BIOS (Mega CD, PC Engine CD, Lynx, Neo Geo y\n"
    "                         Game Boy Advance)\n"
    "  --list                 con --library: verla como lista en vez de cuadrícula\n"
    "  --boxes                con --library: verla como cajas 3D\n"
    "  --cheats               abrir los trucos del juego, con sus listas de internet\n"
    "  --achievements         abrir la ventana de RetroAchievements\n"
    "  --game-options         abrir las opciones propias del juego\n"
    "  --game-options controls   ...en la pestaña de sus controles\n"
    "  --controls [consola]   abrir Opciones > Controles en esa consola (megadrive, nes...) o la del juego\n"
    "  --instruments          abrir el editor de instrumentos (del juego, si se da)\n"
    "  --track f.vgm          con --instruments: abrir esa música (.vgm o .vgz)\n"
    "  --seek s               con --track: tocarla desde ese segundo\n"
    "  --score                abrir la Partitura\n"
    "  --maps                 abrir los mapas de niveles y empezar a extraerlos\n"
    "  --maps read            ...y leer del juego el nivel en el que se esté (Sonic 1, 2, 3, S&K, Super Mario Bros.)\n"
    "  --maps overlay         el mapa sobre el juego, como Jugar con el mapa\n"
    "  --maps viewer          abrir el visor de los mapas guardados\n"
    "  --maps window          el mapa en una ventana aparte\n"
    "  --test-pattern [gb|gbc|nes|snes]   abrir la imagen de prueba en vez de un juego\n"
    "  --record f.avi         grabar la partida desde el principio, en vídeo (.avi) o GIF (.gif)\n"
    "  --screenshot f.png     guardar una captura tras --frames N fotogramas y salir\n\n"
    "La pantalla completa y la región dadas aquí valen solo para esta vez. Las opciones\n"
    "en español de las versiones anteriores de plumsg (--pantalla-completa, --biblioteca...)\n"
    "siguen valiendo.");

const char* const kHelpSettingsShort = N_(
    "Opciones de ajustes (valen solo para esta vez; el fichero de ajustes no se toca):\n"
    "  --set seccion.clave=valor   cualquier ajuste del fichero plumemu.ini (se puede repetir):\n"
    "                         --set states.auto_load_on_start=yes --set speed.run_ahead=2\n"
    "  --no-sprite-limit      dibujar todos los sprites de una línea (video.no_sprite_limit)\n"
    "  --auto-save-on-exit    guardar el estado automático al cerrar el juego (states.auto_save_on_exit)\n"
    "  --auto-load            cargar el estado automático al abrir un juego (states.auto_load_on_start)\n"
    "  --auto-save-minutes N  autoguardado cíclico cada N minutos, 0 sin él (states.auto_save_minutes)\n"
    "  --volume N / --mute    volumen 0-100 / silencio (audio.volume, audio.mute)\n"
    "  --scale s              integer, fit o stretch (video.scale)\n"
    "  --window-scale N       tamaño de la ventana, 1-8 veces la pantalla (video.window_scale)\n"
    "  --run-ahead N          fotogramas de adelanto, 0-4 (speed.run_ahead)\n"
    "  --rewind S             segundos de rebobinado, 0-60 (speed.rewind_seconds)\n"
    "  --overclock N          velocidad del procesador en %, 100-400 (console.overclock)\n"
    "  --language l           es, en, fr o pt (interface.language)\n"
    "  --ui-size N            tamaño de la interfaz en %, 75-250, o auto (interface.size)\n"
    "  --help-set             la lista de todos los ajustes que acepta --set, con sus valores\n"
    "Música: la extracción a MP3 desde scripts es de plumemu-headless (--extract-songs, --rip-songs,\n"
    "--rip-mp3, --list-songs, --mp3-bitrate...; plumemu-headless --help).");

const char* const kHelpSettings = N_(
    "Ajustes que acepta --set seccion.clave=valor (los mismos que el fichero plumemu.ini, aquí con su valor\n"
    "por defecto). Valen solo para esta vez: el fichero no se toca. Los valores sí/no pueden darse como\n"
    "yes/no, 1/0 o true/false. Los mandos, el historial, los favoritos y las claves de\n"
    "las cuentas no se pueden dar así.\n"
    "Ejemplo: plumemu juego.sfc --set video.filter=crt --set states.auto_load_on_start=yes");

bool AppCommandLine::parse(const std::string& a, int& i, int argc, char** argv) {
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--bios") bios = true;
    else if (a == "--instruments") editor = true;
    else if (a == "--track") track = next();
    else if (a == "--seek") seek = std::atof(next().c_str());
    else if (a == "--score") score = true;
    else if (a == "--controls" || a == "--controles") {
        controls = true;
        // Optionally a console by its key in plumemu.ini (megadrive, nes, gameboy...).
        for (int s = 0; i + 1 < argc && s < kSystemCount; ++s)
            if (std::string(argv[i + 1]) == Settings::kSystemKeys[s]) {
                controlsSystem = s;
                ++i;
                break;
            }
    }
    else if (a == "--maps") {
        maps = true;
        if (i + 1 < argc && std::string(argv[i + 1]) == "read") readLevel = true, ++i;
        else if (i + 1 < argc && std::string(argv[i + 1]) == "overlay") mapOverlay = true, ++i;
        else if (i + 1 < argc && std::string(argv[i + 1]) == "viewer") mapViewer = true, ++i;
        else if (i + 1 < argc && std::string(argv[i + 1]) == "window") mapOverlay = mapWindow = true, ++i;
    }
    else if (a == "--test-pattern") {
        test = static_cast<int>(plumnin::ConsoleSystem::Nes);
        const std::string s = i + 1 < argc ? argv[i + 1] : "";
        if (s == "gb") test = static_cast<int>(plumnin::ConsoleSystem::GameBoy), ++i;
        else if (s == "gbc") test = static_cast<int>(plumnin::ConsoleSystem::GameBoyColor), ++i;
        else if (s == "nes") ++i;
        else if (s == "snes") test = static_cast<int>(plumnin::ConsoleSystem::Snes), ++i;
    } else return false;
    return true;
}

void newConsole(std::unique_ptr<GameConsole>& console) {
    console = std::make_unique<GameConsole>(std::make_unique<MegaDrive>());
    setFamily(Family::Sega);
}

// The PC Engine CD's System Card, from the settings (beforeLoad gives it before each game).
static std::string pceSystemCard;
// The Lynx's boot ROM, the same way.
static std::string lynxBoot;
// The Neo Geo's BIOS set (neogeo.zip; empty: the one beside the game) and which of its BIOS.
static std::string neoGeoBios;
static plumneo::BiosKind neoGeoBiosKind = plumneo::BiosKind::Aes;
// The ColecoVision's BIOS (coleco.rom; empty: the one near the game, see plumcv::findBiosBeside).
static std::string colecoBios;
// The Atari 5200's BIOS (5200.rom; empty: the one beside the game, else plumemu's own).
static std::string atari5200Bios;
// The Vectrex's BIOS (empty: vectrex.bin beside the game).
static std::string vectrexBios;

// A Vectrex game's overlay: <game>.overlay.png beside it, or <game>.png in an overlays folder
// beside it. False if it has none.
static bool loadVectrexOverlay(const std::string& game, plumvec::Vectrex& vx) {
    const std::filesystem::path p = std::filesystem::u8path(game);
    const std::string stem = p.stem().u8string();
    for (const std::filesystem::path& png : {p.parent_path() / (stem + ".overlay.png"), p.parent_path() / "overlays" / (stem + ".png")}) {
        std::vector<uint8_t> data;
        if (!readFile(png.u8string(), data) || data.empty()) continue;
        int w = 0, h = 0, n = 0;
        stbi_uc* rgba = stbi_load_from_memory(data.data(), static_cast<int>(data.size()), &w, &h, &n, 4);
        if (!rgba) continue;
        std::vector<uint32_t> pixels(static_cast<size_t>(w) * static_cast<size_t>(h));
        for (size_t i = 0; i < pixels.size(); ++i) {
            const stbi_uc* q = rgba + i * 4;
            pixels[i] = uint32_t(q[3]) << 24 | uint32_t(q[0]) << 16 | uint32_t(q[1]) << 8 | q[2];
        }
        stbi_image_free(rgba);
        vx.setOverlay(pixels, w, h);
        return true;
    }
    return false;
}

bool openConsole(std::unique_ptr<GameConsole>& console, const std::string& path, int test, std::string* error) {
    if (test < 0 && familyOf(path) == Family::PcEngine && plumpce::isCdGame(path)) {
        auto next = std::make_unique<plumpce::PcEngine>();
        if (!plumpce::openCdGame(*next, path, pceSystemCard, error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::PcEngine);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::PcEngine) {
        std::vector<uint8_t> rom;
        auto next = std::make_unique<plumpce::PcEngine>();
        if (!plumpce::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::PcEngine);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::WonderSwan) {
        std::vector<uint8_t> rom;
        auto next = std::make_unique<plumws::WonderSwan>();
        if (!plumws::readGameFile(path, rom, error)) return false;
        // A .ws on a WonderSwan, a .wsc on the Color; a game whose header asks for the Color
        // goes on one whatever its name.
        next->setColor(plumws::isColorGame(path) || plumws::readCartridgeInfo(rom).color);
        if (!next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::WonderSwan);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::Coleco) {
        std::vector<uint8_t> rom, bios;
        auto next = std::make_unique<plumcv::ColecoVision>();
        // Coleco's BIOS: the one chosen, else one near the game (coleco.rom, or a bios folder).
        // Almost every cartridge calls it, so without it they would stay on a black screen.
        const std::string biosPath = !colecoBios.empty() ? colecoBios : plumcv::findBiosBeside(path);
        if (biosPath.empty()) {
            if (error) *error = tr("los juegos de ColecoVision necesitan su BIOS (coleco.rom, 8 KB): elígela en BIOS o ponla en una carpeta bios junto a tus juegos");
            return false;
        }
        if (!readFile(biosPath, bios)) {
            if (error) *error = trf("No se pudo leer la BIOS de ColecoVision %s: elige otra en BIOS", biosPath.c_str());
            return false;
        }
        if (!next->setBios(std::move(bios), error)) return false;
        if (!plumcv::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::Coleco);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::Msx) {
        std::vector<uint8_t> rom;
        auto next = std::make_unique<plummsx::Msx>();
        if (!plummsx::readGameFile(path, rom, error)) return false;
        // An MSX2, which plays the first MSX's games too, but for a .mx1 or a game in an msx1 folder.
        next->setMsx2(plummsx::isMsx2Game(path));
        if (!next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::Msx);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::VirtualBoy) {
        std::vector<uint8_t> rom;
        auto next = std::make_unique<plumvb::VirtualBoy>();
        if (!plumvb::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::VirtualBoy);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::Vectrex) {
        std::vector<uint8_t> rom, bios;
        auto next = std::make_unique<plumvec::Vectrex>();
        // Its BIOS: the one chosen, else vectrex.bin beside the game. Its games need it.
        std::string biosPath = vectrexBios;
        if (biosPath.empty()) {
            const std::filesystem::path beside = std::filesystem::u8path(path).parent_path() / "vectrex.bin";
            std::error_code ec;
            if (std::filesystem::is_regular_file(beside, ec)) biosPath = beside.u8string();
        }
        if (biosPath.empty() || !readFile(biosPath, bios)) {
            if (error) *error = tr("la Vectrex necesita su BIOS (8 KB): elígela en BIOS o ponla al lado del juego como vectrex.bin");
            return false;
        }
        if (!next->setBios(std::move(bios), error)) return false;
        if (!plumvec::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return false;
        loadVectrexOverlay(path, *next);
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::Vectrex);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::NeoGeo && isNeoGeoPocketGame(path)) {
        std::vector<uint8_t> rom;
        auto next = std::make_unique<plumngp::NeoGeoPocket>();
        if (!plumngp::readGameFile(path, rom, error)) return false;
        // A .ngp on a black and white Neo Geo Pocket, a .ngc on the Color; a game whose header
        // asks for the Color goes on one whatever its name.
        next->setColor(plumngp::isColorGame(path) || plumngp::readCartridgeInfo(rom).color);
        if (!next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::NeoGeo);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::NeoGeo) {
        // Its BIOS first: the one chosen, else neogeo.zip beside the game (as MAME keeps it).
        const std::string biosPath = !neoGeoBios.empty() ? neoGeoBios : plumneo::findBiosBeside(path);
        plumneo::Bios bios;
        if (biosPath.empty()) {
            if (error) *error = tr("los juegos de Neo Geo necesitan su BIOS (neogeo.zip): indícala en Consola > BIOS");
            return false;
        }
        if (!plumneo::readBios(biosPath, neoGeoBiosKind, bios, error)) return false;
        plumneo::RomSet set;
        if (!plumneo::readRomSet(path, set, error)) return false;
        auto next = std::make_unique<plumneo::NeoGeo>();
        next->setBios(std::move(bios));
        next->setClock(static_cast<int64_t>(std::time(nullptr)));
        if (!next->loadGame(std::move(set), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::NeoGeo);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::Atari && plumatari::isLynxGame(path)) {
        std::vector<uint8_t> rom, boot;
        auto next = std::make_unique<plumatari::Lynx>();
        if (!lynxBoot.empty() && readFile(lynxBoot, boot)) next->setBios(boot);
        if (!plumatari::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::Atari);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::Atari && plumatari::is5200Game(path)) {
        std::vector<uint8_t> rom, bios;
        auto next = std::make_unique<plumatari::Atari5200>();
        // Atari's BIOS: the one chosen, else 5200.rom beside the game. Without it, plumemu's own.
        std::string biosPath = atari5200Bios;
        if (biosPath.empty()) {
            const std::filesystem::path beside = std::filesystem::u8path(path).parent_path() / "5200.rom";
            std::error_code ec;
            if (std::filesystem::is_regular_file(beside, ec)) biosPath = beside.u8string();
        }
        if (!biosPath.empty() && readFile(biosPath, bios) && !next->setBios(std::move(bios), error)) return false;
        if (!plumatari::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::Atari);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::Atari && plumatari::is7800Game(path)) {
        std::vector<uint8_t> rom;
        auto next = std::make_unique<plumatari::Atari7800>();
        if (!plumatari::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::Atari);
        return true;
    }
    if (test < 0 && familyOf(path) == Family::Atari) {
        std::vector<uint8_t> rom;
        auto next = std::make_unique<plumatari::Atari2600>();
        if (!plumatari::readGameFile(path, rom, error) || !next->loadRom(std::move(rom), error)) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::Atari);
        return true;
    }
    if (test >= 0 || familyOf(path) == Family::Nintendo) {
        std::unique_ptr<plumnin::Console> next;
        if (test >= 0) {
            next = std::make_unique<plumnin::TestConsole>(static_cast<plumnin::ConsoleSystem>(test));
            next->loadRomData(std::vector<uint8_t>(1, 0));
        } else {
            next = plumnin::openGame(path, error);
        }
        if (!next) return false;
        console = std::make_unique<GameConsole>(std::move(next));
        setFamily(Family::Nintendo);
        return true;
    }
    // A Sega game goes into the Mega Drive, made again after a Nintendo game. One that does
    // not open leaves a Mega Drive without a game, as plumsg did.
    if (!console || !console->sega()) console = std::make_unique<GameConsole>(std::make_unique<MegaDrive>());
    setFamily(Family::Sega);
    return console->sega()->loadRom(path, error);
}

void closeConsole(std::unique_ptr<GameConsole>& console) {
    // A Nintendo console, a PC Engine, a WonderSwan or an Atari goes with its game; the Mega Drive stays, without
    // its cheats.
    if (console && !console->sega()) {
        console = std::make_unique<GameConsole>(std::make_unique<MegaDrive>());
        setFamily(Family::Sega);
    } else if (console) {
        console->setCheats({});
    }
}

std::string consoleTitle(GameConsole& console) {
    if (MegaDrive* md = console.sega()) return md->cartridge().header().title;
    if (plumnin::Console* n = console.nintendo()) return n->title();
    if (plumatari::Atari7800* a = console.atari7800()) return a->cartridge().title();  // a .a78's header
    if (plumatari::Lynx* l = console.lynx()) return l->title();                         // a .lnx's
    if (plumatari::Atari5200* a = console.atari5200()) return a->title();               // the one the BIOS shows
    if (plumneo::NeoGeo* n = console.neoGeo()) return plumneo::setTitle(n->game().name);  // a set's, by its name
    if (plumngp::NeoGeoPocket* p = console.neoGeoPocket()) return p->info().name;  // its header's
    if (plumcv::ColecoVision* c = console.colecoVision()) return c->title();       // the one its screen shows
    if (plumvb::VirtualBoy* v = console.virtualBoy()) return v->title();            // its header's
    if (plumvec::Vectrex* v = console.vectrex()) return v->title();                 // the lines under its copyright
    return {};  // a HuCard, a WonderSwan cartridge or a 2600 one has no name in it
}

// The cheat codes of a console's games, as its core reads them.
static bool decodeCode(ConsoleSystem system, const std::string& code, std::vector<CheatPatch>* out, std::string* error) {
    return decodeCheatCodes(code, cheatDecoderFor(system), out, error);
}

std::vector<CheatPatch> decodeCheats(GameConsole& console, const std::vector<Cheat>& cheats) {
    std::vector<CheatPatch> patches;
    for (const Cheat& c : cheats) {
        std::vector<CheatPatch> p;
        if (!c.enabled) continue;
        const bool ok = console.nintendo() ? decodeCheatCodes(c.code, console.nintendo()->cheatDecoder(), &p, nullptr)
                                           : decodeCode(console.system(), c.code, &p, nullptr);
        if (ok) patches.insert(patches.end(), p.begin(), p.end());
    }
    return patches;
}

void saveBattery(GameConsole& console, const std::string& path) {
    // Atari's cartridges keep nothing, nor the ColecoVision's, the MSX's that plumemu runs or
    // the Vectrex's.
    if (console.atari2600() || console.atari7800() || console.atari5200() || console.lynx() || console.colecoVision() ||
        console.msx() || console.vectrex())
        return;
    if (plumneo::NeoGeo* ng = console.neoGeo()) {  // an MVS's backup RAM (settings, scores)
        if (ng->hasSave() && ng->saveChanged() && writeFile(path, ng->saveData())) ng->clearSaveChanged();
        return;
    }
    if (plumpce::PcEngine* pce = console.pcEngine()) {  // HuCards keep nothing; CD games, the BRAM
        if (pce->hasSave() && pce->saveChanged() && writeFile(path, pce->saveData())) pce->clearSaveChanged();
        return;
    }
    if (plumvb::VirtualBoy* v = console.virtualBoy()) {  // the cartridge's RAM, if the game used it
        if (v->hasSave() && v->saveChanged() && writeFile(path, v->saveData())) v->clearSaveChanged();
        return;
    }
    if (plumngp::NeoGeoPocket* p = console.neoGeoPocket()) {  // what it wrote to its flash
        if (p->saveChanged() && writeFile(path, p->saveData())) p->clearSaveChanged();
        return;
    }
    if (plumws::WonderSwan* ws = console.wonderSwan()) {
        if (!ws->hasSave() || !ws->saveChanged()) return;
        if (writeFile(path, ws->saveData())) ws->clearSaveChanged();
        return;
    }
    if (plumnin::Console* n = console.nintendo()) {
        if (!n->hasSaveData() || !n->saveDataChanged()) return;
        if (writeFile(path, n->saveData())) n->clearSaveDataChanged();
        return;
    }
    if (!console.sega()) return;  // a console with nothing kept (and none forgotten above)
    MegaDrive& md = *console.sega();
    if (plumsg::MegaCd* cd = md.megaCd(); cd && !md.hasMsuMd()) {
        if (cd->backupRamChanged() && writeFile(path, std::vector<uint8_t>(cd->backupRam().begin(), cd->backupRam().end())))
            cd->clearBackupRamChanged();
        return;
    }
    if (md.cartridge().hasSaveData()) md.cartridge().writeSave(path);
}

void loadBattery(GameConsole& console, const std::string& path) {
    if (console.atari2600() || console.atari7800() || console.atari5200() || console.lynx() || console.colecoVision() ||
        console.msx() || console.vectrex())
        return;
    if (plumneo::NeoGeo* ng = console.neoGeo()) {
        std::vector<uint8_t> data;
        if (ng->hasSave() && readFile(path, data)) ng->setSaveData(data);
        ng->clearSaveChanged();
        return;
    }
    if (plumpce::PcEngine* pce = console.pcEngine()) {
        std::vector<uint8_t> data;
        if (pce->hasSave() && readFile(path, data)) pce->setSaveData(data);
        pce->clearSaveChanged();
        return;
    }
    if (plumvb::VirtualBoy* v = console.virtualBoy()) {
        std::vector<uint8_t> data;
        if (readFile(path, data)) v->setSaveData(data);
        v->clearSaveChanged();
        return;
    }
    if (plumngp::NeoGeoPocket* p = console.neoGeoPocket()) {
        std::vector<uint8_t> data;
        if (readFile(path, data)) p->setSaveData(data);
        p->clearSaveChanged();
        return;
    }
    if (plumws::WonderSwan* ws = console.wonderSwan()) {
        std::vector<uint8_t> data;
        if (ws->hasSave() && readFile(path, data)) ws->setSaveData(data);
        ws->clearSaveChanged();
        return;
    }
    if (plumnin::Console* n = console.nintendo()) {
        std::vector<uint8_t> data;
        if (n->hasSaveData() && readFile(path, data)) n->loadSaveData(data);
        n->clearSaveDataChanged();
        return;
    }
    if (!console.sega()) return;  // a console with nothing kept (and none forgotten above)
    MegaDrive& md = *console.sega();
    plumsg::MegaCd* cd = md.megaCd();
    if (!cd || md.hasMsuMd()) {  // an MSU-MD game saves on its cartridge
        md.cartridge().loadSave(path);
        return;
    }
    std::vector<uint8_t> data;
    if (readFile(path, data) && data.size() == cd->backupRam().size())
        std::copy(data.begin(), data.end(), cd->backupRam().begin());
    else
        cd->formatBackupRam();
    cd->clearBackupRamChanged();
}

// The folders of plumemu's own data have English names; what plumsg and plumnin kept is
// brought over by the migration (frontend/migration.cpp), not here.
void AppMain::prepareFolders(const Paths& paths, const std::string& dir) {
    // The first time: what plumsg and plumnin kept (frontend/migrate.h).
    const Migration m = migrateOldData(dir, paths.ini, oldPrograms(dir));
    for (const std::string& from : m.from) std::fprintf(stderr, "plumemu: datos de %s\n", from.c_str());
    if (!m.from.empty()) std::fprintf(stderr, "plumemu: %d archivos copiados\n", m.files);
    // plumsg's folders and files from before they had English names, if they came with it.
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path base = fs::u8path(dir);
    static const std::pair<const char*, const char*> kFolders[] = {
        {"perfiles", "profiles"}, {"trucos", "cheats"}, {"caratulas", "covers"}, {"fichas", "game-info"},
        {"sonido", "sound"}, {"grabaciones", "recordings"}, {"fallos", "crash-reports"}, {"sound/pistas", "sound/tracks"}};
    for (const auto& [es, en] : kFolders) {
        const fs::path from = base / fs::u8path(es), to = base / fs::u8path(en);
        if (fs::is_directory(from, ec) && !fs::exists(to, ec)) fs::rename(from, to, ec);
    }
    static const std::array<std::array<const char*, 3>, 3> kFiles = {{{"states", ".logros", ".achievements"},
                                                                       {"sound", ".efectos", ".effects"},
                                                                       {"crash-reports", "ultimo-fallo.txt", "last-crash.txt"}}};
    for (const auto& [folder, es, en] : kFiles) {
        for (fs::directory_iterator it(base / folder, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = it->path().filename().u8string();
            const std::string old = es;
            if (name.size() < old.size() || name.compare(name.size() - old.size(), old.size(), old) != 0) continue;
            const fs::path to = it->path().parent_path() / fs::u8path(name.substr(0, name.size() - old.size()) + en);
            std::error_code e;
            if (!fs::exists(to, e)) fs::rename(it->path(), to, e);
        }
        ec.clear();
    }
}

void AppMain::settingsLoaded(const Paths& paths) {
    // The Nintendo cartridges' firmware folder, made empty at the first run so that it is
    // there to put the files in.
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(paths.firmware), ec);
    plumnin::Console::setFirmwareFolders({paths.firmware});
}

void AppMain::setup(MainContext& m) {
    m_ = &m;
    editor_ = std::make_unique<plumsg::InstrumentEditor>(m.paths.sound);
    m.ui.setEditor(editor_.get());
    m.ui.setSoundfonts(m.paths.soundfont, m.paths.sound + "soundfonts/");
    m.ui.musicBatch().setFolder(m.paths.sound);
    m.ui.setSynth(synth_.get(), m.paths.sound);
    m.ui.levelMaps().setFolder(m.paths.maps);
    // Each console's own buttons, beside plumemu.ini in controls/.
    m.ui.setConsoleButtonsFolder(
        (std::filesystem::u8path(m.paths.ini).parent_path() / "controls").u8string() +
        static_cast<char>(std::filesystem::path::preferred_separator));
    m.ui.mapViewer().setFolder(m.paths.maps);
}

MegaDrive* AppMain::sega() const { return m_->app.console ? m_->app.console->sega() : nullptr; }
plumnin::Console* AppMain::nintendo() const { return m_->app.console ? m_->app.console->nintendo() : nullptr; }

void AppMain::allNotesOff() {
    roland_->allNotesOff();
    if (plumnin::Console* n = nintendo(); n && n->synth()) n->synth()->allNotesOff();
}

void AppMain::applyConsole() {
    const Settings& settings = m_->settings;
    // The BIOS the next Neo Geo game starts with: the game's own choice, now that its options apply.
    neoGeoBiosKind = settings.neoGeoBiosKind;
    GameConsole& console = *m_->app.console;
    if (plumneo::NeoGeo* neo = console.neoGeo())
        neo->setDipSwitches(static_cast<uint8_t>((settings.neoGeoDipSetting ? plumneo::NeoGeo::kDipSettingMode : 0) |
                                                 (settings.neoGeoFreePlay ? plumneo::NeoGeo::kDipFreePlay : 0)));
    console.setRegion(settings.region);
    // The Game Boy it is played on: a new model starts the game again (the console's reset follows this).
    if (plumnin::Console* n = console.nintendo())
        if (plumnin::GameBoy* gb = dynamic_cast<plumnin::GameBoy*>(n)) {
            gb->setModel(settings.gbModel);
            gb->setPalette(settings.gbPalette, settings.gbCustom);
        }
    // What is plugged into the ports of this console (each takes only its own: controllers.h).
    const ConsoleSystem system = console.system();
    const PortDevices& ports = settings.portsOf(system);
    if (MegaDrive* md = console.sega()) {
        // A Game Gear has its pad built in.
        const bool own = hasPortChoices(system);
        md->setPadType(0, own ? segaPadType(ports[0]) : PadType::SixButton);
        md->setPadType(1, own ? segaPadType(ports[1]) : PadType::SixButton);
        md->setMasterSystemFm(settings.smsFm);
    } else if (plumpce::PcEngine* pce = console.pcEngine()) {
        // The multitap, so that the second pad is there for the games that take two.
        pce->setMultitap(ports[0] == Device::Multitap);
    } else if (console.wonderSwan() || console.atari2600() || console.atari7800() || console.atari5200() || console.lynx() ||
               console.neoGeo() ||
               console.neoGeoPocket() || console.colecoVision() || console.msx()) {
        // A WonderSwan, a Lynx and a Neo Geo Pocket have one player; Atari's two joysticks, the
        // Neo Geo's, the ColecoVision's and the MSX's, always there: nothing to set.
    } else if (plumvb::VirtualBoy* vb = console.virtualBoy()) {
        // Its one controller is always there; how its two eyes are shown.
        vb->setStereo(settings.vbStereo);
    } else if (plumvec::Vectrex* vx = console.vectrex()) {
        // Its two controllers are always there; its overlay, if it has one.
        vx->setShowOverlay(settings.vectrexOverlay);
    } else {
        // The NES and the Super Nintendo take a light gun or nothing in the second port; the
        // handhelds have their pad built in.
        console.nintendo()->setPadType(0, plumnin::PadType::Pad);
        console.nintendo()->setPadType(1, hasPortChoices(system) ? nintendoPadType(ports[1]) : plumnin::PadType::Pad);
    }
}

// ---- Sega: the Roland sound, its instrument editor and the Partitura.

bool AppMain::loadSoundfont() {
    const Settings& settings = m_->settings;
    const std::string path = settings.soundfont.empty() ? m_->paths.soundfont : settings.soundfont;
    if (path == rolandFont_) return rolandFontOk_;
    rolandFont_ = path;
    std::vector<uint8_t> data;
    rolandFontOk_ = readFile(path, data) && roland_->loadSoundfont(data);
    if (!rolandFontOk_ && !m_->capturing)
        m_->ui.showError(trf("No se pudo abrir el SoundFont %s.\nSe oye el sonido original.", path.c_str()));
    return rolandFontOk_;
}

// The game's instruments: those chosen by hand, and its sound effects.
void AppMain::applyInstruments(const std::string& path) {
    MegaDrive* md = sega();
    if (!md) return;
    const std::string& sound = m_->paths.sound;
    App& app = m_->app;
    roland_->setAssignments(plumsg::InstrumentEditor::assignmentsFor(sound, path));
    roland_->setSoundEffects(plumsg::InstrumentEditor::effectsFor(sound, path), m_->settings.effectsOriginal);
    // Its songs: what was chosen for each alone, and how the game asks for them, for the
    // console to tell which one it plays.
    std::vector<plumsg::SongRequest> ways;
    roland_->setSongs(plumsg::InstrumentEditor::songsFor(sound, path, &ways));
    md->setSongRequests(app.romLoaded && path == app.romPath ? std::move(ways) : std::vector<plumsg::SongRequest>{});
}

void AppMain::applySound() {
    MegaDrive* md = sega();
    if (!md) {
        applySynth();
        return;
    }
    const Settings& settings = m_->settings;
    // A Mega CD disc's music is CD audio, already better than a SoundFont: there the
    // FM and PSG only play sound effects, which stay as they are. So for an MSU-MD
    // cartridge, which plays its music from CD tracks too.
    const bool on = settings.synth && !md->megaCd() && loadSoundfont();
    // With the chips' own sound, the notes are still followed for the Partitura and
    // to switch instruments off.
    const bool follow = !on && !md->megaCd() && (m_->ui.scoreOpen() || !gameSilenced_.empty());
    roland_->setFollowOnly(follow);
    roland_->setEffects(settings.reverb, settings.chorus);
    roland_->setEqualizer(settings.equalizer);
    roland_->setTimbreMatching(settings.compareSound && on);
    md->setRoland(on || follow ? roland_.get() : nullptr, follow ? 0 : settings.chipMix);
}

void AppMain::gameOptionsUsed(const std::string& path) {
    gameSilenced_.clear();
    roland_->setListening(0, {});
    synth_->setListening(0, {});
    applySound();
    applyInstruments(path);
}

void AppMain::stopRecording() {
    if (!recording_) return;
    recording_ = false;
    MegaDrive* md = sega();
    if (!md) return;
    md->setVgmWriter(nullptr);
    editor_->saveRecording(recorder_.finish(md->masterClocks(), withoutExtension(fileName(m_->app.romPath))), m_->app.romPath);
}

void AppMain::beforeLoad(const std::string& path) {
    stopRecording();
    allNotesOff();
    pceSystemCard = m_->settings.pceSystemCard;
    lynxBoot = m_->settings.lynxBoot;
    colecoBios = m_->settings.colecoBios;
    atari5200Bios = m_->settings.atari5200Bios;
    vectrexBios = m_->settings.vectrexBios;
    neoGeoBios = m_->settings.neoGeoBios;
    neoGeoBiosKind = m_->settings.neoGeoBiosKind;
    plumnin::GameBoyAdvance::setBiosFile(m_->settings.gbaBios);
    plumnin::GameBoy::setNextModel(m_->settings.gbModel);
    if (familyOf(path) != Family::Sega) return;
    const plumsg::ConsoleSystem system = plumsg::detectSystem(path);
    if (system == plumsg::ConsoleSystem::MegaCD || !plumsg::msuMdCue(path).empty()) {
        // Discs boot with the BIOS of their region, from the files the user chose, and
        // MSU-MD cartridges with any of them. (The Mega Drive is the one the game goes in:
        // made here if a Nintendo game was running.)
        std::unique_ptr<GameConsole>& console = m_->app.console;
        if (!console || !console->sega()) console = std::make_unique<GameConsole>(std::make_unique<MegaDrive>());
        static const plumsg::Region regions[3] = {plumsg::Region::JapanNtsc, plumsg::Region::UsaNtsc, plumsg::Region::EuropePal};
        for (size_t i = 0; i < 3; ++i) {
            std::vector<uint8_t> bios;
            if (m_->settings.cdBios[i].empty() || !readFile(m_->settings.cdBios[i], bios) || bios.size() != 0x20000)
                bios.clear();
            console->sega()->setCdBios(regions[i], std::move(bios));
        }
    }
}

void AppMain::loadBot(const std::string& path, bool announce) {
    std::string error;
    std::unique_ptr<mcp::BotController> next = mcp::loadBotFile(path, &error);
    if (!next) {
        if (announce) m_->ui.showError(trf("No se pudo cargar el bot %s:\n%s", path.c_str(), error.c_str()));
        return;
    }
    bot_ = std::move(next);
    botPlays_ = false;
    if (announce) m_->ui.notify(trf("Bot cargado: %s", bot_->name().c_str()));
}

PadState AppMain::playerTwo(const PadState& polled, bool allowed) {
    if (!botPlays_ || !bot_ || !allowed || !m_->app.console) return polled;
    return bot_->next(m_->app.console->base());
}

void AppMain::loaded(const std::string& path) {
    // A bot beside the game (game.bot.json) is loaded with it; it plays when the player asks.
    bot_.reset();
    botPlays_ = false;
    {
        std::filesystem::path p = std::filesystem::u8path(path);
        p.replace_extension(".bot.json");
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) loadBot(p.u8string(), false);
    }
    m_->applyConsole();
    applySound();            // now it is known whether it is a disc
    applyInstruments(path);  // the console's song requests, now that it has the game
    applySynth();
}

void AppMain::loadNotices() {
    Ui& ui = m_->ui;
    if (plumnin::Console* n = nintendo()) {
        if (!n->loadNotice().empty()) ui.notify(n->loadNotice());
        return;
    }
    if (plumvec::Vectrex* vx = m_->app.console ? m_->app.console->vectrex() : nullptr) {
        if (vx->halfBios() && vx->callsMineStorm())
            ui.notify(tr("Este juego usa la mitad de la BIOS de la Vectrex que trae Mine Storm: con la BIOS de 4 KB se "
                         "quedará en negro; elige la de 8 KB en Consola > BIOS"));
        return;
    }
    if (plumneo::NeoGeo* neo = m_->app.console ? m_->app.console->neoGeo() : nullptr) {
        if (!neo->mvs() && (m_->settings.neoGeoDipSetting || m_->settings.neoGeoFreePlay))
            ui.notify(tr("Los DIP y el botón de test solo valen en una MVS: este juego va en AES"));
        return;
    }
    if (!sega()) return;
    MegaDrive& console = *sega();
    if (isLightGun(console.padType(1)) && !isLightGun(console.chosenPadType(1)))
        ui.notify(console.padType(1) == PadType::Menacer
                      ? tr("Este juego usa la pistola Menacer: ya está en el puerto 2 (apunta con el ratón)")
                      : tr("Este juego usa la pistola Justifier: ya está en el puerto 2 (apunta con el ratón)"));
    if (!console.loadNotice().empty()) ui.notify(console.loadNotice());
    else if (console.hasMsuMd()) ui.notify(tr("Música en CD (MSU-MD)"));
}

void AppMain::loadFailed(const std::string& path) {
    const std::string& lastError = m_->app.lastError;
    // A missing BIOS already says what to do, and so does a console not emulated yet;
    // anything else is the file's fault.
    const bool bios = lastError.find("BIOS") != std::string::npos;
    const bool notYet = familyOf(path) == Family::Nintendo && plumnin::isGameFile(path) &&
                        !plumnin::emulated(plumnin::detectSystem(path));
    if (!m_->capturing)
        m_->ui.showError(bios || notYet
                             ? lastError
                             : trf("No se pudo abrir %s:\n%s\n\nplumemu abre cartuchos de Mega Drive, 32X, Master System, "
                                   "Game Gear, Game Boy, Game Boy Color, NES, Super Nintendo, Game Boy Advance, WonderSwan, "
                                   "WonderSwan Color, Atari 2600, Atari 5200, Atari 7800 y Atari Lynx, HuCards de PC Engine, discos de Mega CD y de PC Engine CD y "
                                   "juegos de Neo Geo. Si el archivo es uno de ellos, puede "
                                   "estar incompleto o dañado: prueba a copiarlo otra vez.",
                                   fileName(path).c_str(), lastError.c_str()));
    if (bios) m_->ui.openBios();  // the game is fine: it waits for its BIOS
    else if (!notYet) m_->settings.removeRecent(path);
}

void AppMain::openWindows(const AppCommandLine& cmd, int stage) {
    Ui& ui = m_->ui;
    if (stage == 0 && cmd.bios) ui.openBios();
    if (stage != 1) return;
    if (cmd.controls)
        ui.openControls(cmd.controlsSystem >= 0 ? cmd.controlsSystem
                        : m_->app.romLoaded ? static_cast<int>(m_->app.console->system()) : -1);
    if (cmd.mapViewer) ui.mapViewer().open();
    if (cmd.mapOverlay) ui.levelMaps().openOverlay();
    if (cmd.mapWindow) ui.levelMaps().detach();
    else if (cmd.maps && !cmd.mapViewer) ui.levelMaps().open(!cmd.readLevel, cmd.readLevel);
    if (cmd.editor) {
        // A Nintendo song goes to Nintendo's editor, whatever game is open.
        if (!cmd.track.empty() && ui.openNintendoTrack(cmd.track, cmd.seek)) {
        } else if (nintendo()) {
            ui.openInstrumentEditor();
        } else {
            const Settings& settings = m_->settings;
            loadSoundfont();
            editor_->useSoundfont(*roland_, settings.reverb, settings.chorus, settings.equalizer);
            editor_->open(m_->app.romLoaded ? m_->app.romPath : std::string(),
                          m_->app.romLoaded && songsRippedByApp(detectSystem(m_->app.romPath)));
            if (!cmd.track.empty()) editor_->openTrack(cmd.track);
            if (cmd.seek >= 0 && editor_->trackLoaded()) {
                editor_->seekTrack(cmd.seek);
                editor_->togglePlay();
            }
        }
    }
    if (cmd.score) {
        ui.openScore();
        applySound();
    }
    lastAim_ = SDL_GetPerformanceCounter();
}

void AppMain::stateLoaded(bool loaded) {
    allNotesOff();  // what was playing is not what the state plays
    plumnin::Console* n = nintendo();
    if (!loaded || !n || !n->synth()) return;
    // The synthesizer's choices and the sound effects as they are on disk now: Sacar
    // canciones may have found others since the game was opened.
    const std::string& sound = m_->paths.sound;
    const std::string& game = m_->app.romPath;
    synth_->setAssignments(plumnin::InstrumentEditor::load(sound, game));
    watchSongs(plumnin::InstrumentEditor::songsFor(sound, game), false);
    synth_->setSoundEffects(plumnin::InstrumentEditor::effectsFor(sound, game), m_->settings.effectsOriginal);
}

void AppMain::cheatsFor(const std::string& path) {
    const App& app = m_->app;
    cheatsSystem_ = app.romLoaded && path == app.romPath ? app.console->system() : detectSystem(path);
}

void AppMain::netStarted(bool host) {
    netPlayer_ = host ? 0 : 1;
    // The light guns' aim travels with the pads; the Master System's controllers do not.
    if (plumnin::Console* n = nintendo()) {
        n->setPadType(0, plumnin::PadType::Pad);
        if (!plumnin::isLightGun(n->padType(1))) n->setPadType(1, plumnin::PadType::Pad);
        return;
    }
    // The PC Engine's second player is on the multitap.
    if (plumpce::PcEngine* pce = m_->app.console ? m_->app.console->pcEngine() : nullptr) pce->setMultitap(true);
    if (!sega()) return;  // the WonderSwan and Atari's: their pads as they are
    MegaDrive& console = *sega();
    const PadType two = console.padType(1);
    if (two == PadType::None || isMasterSystemController(two) || (isLightGun(two) && console.isMasterSystem()))
        console.setPadType(1, PadType::SixButton);
    if (isMasterSystemController(console.padType(0))) console.setPadType(0, PadType::SixButton);
    console.setAutoControllers(false);
}

void AppMain::netStopped() {
    netPlayer_ = -1;
    if (MegaDrive* md = sega()) md->setAutoControllers(true);
    m_->applyConsole();
}

void AppMain::everyTurn(bool canOverclock, int overclock) {
    const Settings& settings = m_->settings;
    // How the Virtual Boy's eyes are shown: it changes the picture only, whenever it is chosen.
    if (m_->app.console)
        if (plumvb::VirtualBoy* vb = m_->app.console->virtualBoy()) vb->setStereo(settings.vbStereo);
    if (m_->app.console)
        if (plumvec::Vectrex* vx = m_->app.console->vectrex()) vx->setShowOverlay(settings.vectrexOverlay);
    if (MegaDrive* md = sega()) {
        md->vdp().setUnlimitedSprites(settings.unlimitedSprites);
        if (plumsg::MasterSystem* sms = md->masterSystem()) sms->vdp().setUnlimitedSprites(settings.unlimitedSprites);
        md->vdp().setWidescreen(settings.wideLeft, settings.wideRight);
        if (canOverclock) md->setOverclock(overclock);
    } else if (plumnin::Console* n = nintendo()) {
        // The colours of the Game Boy's screen change at once, whenever they are chosen.
        if (plumnin::GameBoy* gb = dynamic_cast<plumnin::GameBoy*>(n)) gb->setPalette(settings.gbPalette, settings.gbCustom);
        n->setUnlimitedSprites(settings.unlimitedSprites);
        n->setWidescreen(nintendoColumns(settings.wideLeft), nintendoColumns(settings.wideRight));
        if (canOverclock) n->setOverclock(overclock);
    }
    applySynth();
    // Mapas de niveles: the frame the last turn drew (one per turn; in fast forward the
    // camera moves more between them, which the maps follow).
    LevelMapsWindow& maps = m_->ui.levelMaps();
    maps.gameChanged(m_->app.romLoaded ? m_->app.romPath : std::string());
    // The games whose levels plumemu can read whole (Sonic, Super Mario Bros., Zelda...).
    std::string reader;
    plumnin::Console* nin = m_->app.romLoaded ? nintendo() : nullptr;
    plumpce::PcEngine* pce = m_->app.romLoaded && m_->app.console ? m_->app.console->pcEngine() : nullptr;
    plummsx::Msx* msx = m_->app.romLoaded && m_->app.console ? m_->app.console->msx() : nullptr;
    plumws::WonderSwan* ws = m_->app.romLoaded && m_->app.console ? m_->app.console->wonderSwan() : nullptr;
    if (MegaDrive* md = m_->app.romLoaded ? sega() : nullptr) reader = plumsg::levelReaderFor(*md);
    else if (nin) reader = plumnin::levelReaderFor(*nin);
    else if (pce) reader = plumpce::levelReaderFor(*pce);
    else if (msx) reader = plummsx::levelReaderFor(*msx);
    else if (ws) reader = plumws::levelReaderFor(*ws);
    if (reader.empty()) maps.setReader({}, {}, {});
    else if (ws)
        maps.setReader(
            reader,
            [this](std::vector<plum::LevelMap::Scene>& scenes) {
                plumws::WonderSwan* w = m_->app.console ? m_->app.console->wonderSwan() : nullptr;
                return w && plumws::readLevel(*w, scenes);
            },
            [this](LevelMapsWindow::Camera& camera) {
                plumws::WonderSwan* w = m_->app.console ? m_->app.console->wonderSwan() : nullptr;
                plumws::LevelCamera c;
                if (!w || !plumws::readCamera(*w, c)) return false;
                camera = {c.level, c.x, c.y, c.width, c.height};
                return true;
            });
    else if (msx)
        maps.setReader(
            reader,
            [this](std::vector<plum::LevelMap::Scene>& scenes) {
                plummsx::Msx* m = m_->app.console ? m_->app.console->msx() : nullptr;
                return m && plummsx::readLevel(*m, scenes);
            },
            [this](LevelMapsWindow::Camera& camera) {
                plummsx::Msx* m = m_->app.console ? m_->app.console->msx() : nullptr;
                plummsx::LevelCamera c;
                if (!m || !plummsx::readCamera(*m, c)) return false;
                camera = {c.level, c.x, c.y, c.width, c.height};
                return true;
            });
    else if (pce)
        maps.setReader(
            reader,
            [this](std::vector<plum::LevelMap::Scene>& scenes) {
                plumpce::PcEngine* p = m_->app.console ? m_->app.console->pcEngine() : nullptr;
                return p && plumpce::readLevel(*p, scenes);
            },
            [this](LevelMapsWindow::Camera& camera) {
                plumpce::PcEngine* p = m_->app.console ? m_->app.console->pcEngine() : nullptr;
                plumpce::LevelCamera c;
                if (!p || !plumpce::readCamera(*p, c)) return false;
                camera = {c.level, c.x, c.y, c.width, c.height};
                return true;
            });
    else if (nin)
        maps.setReader(
            reader,
            [this](std::vector<plum::LevelMap::Scene>& scenes) {
                plumnin::Console* n = nintendo();
                return n && plumnin::readLevel(*n, scenes);
            },
            [this](LevelMapsWindow::Camera& camera) {
                plumnin::Console* n = nintendo();
                plumnin::LevelCamera c;
                if (!n || !plumnin::readCamera(*n, c)) return false;
                camera = {c.level, c.x, c.y, c.width, c.height};
                return true;
            });
    else
        maps.setReader(
            reader,
            [this](std::vector<plum::LevelMap::Scene>& scenes) {
                MegaDrive* md = sega();
                return md && plumsg::readLevel(*md, scenes);
            },
            [this](LevelMapsWindow::Camera& camera) {
                MegaDrive* md = sega();
                plumsg::LevelCamera c;
                if (!md || !plumsg::readCamera(*md, c)) return false;
                camera = {c.level, c.x, c.y, c.width, c.height};
                return true;
            });
    if (m_->app.romLoaded && maps.extracting()) maps.frameDrawn(m_->app.console->frame());
}

// ---- Nintendo: the synthesizer and the songs the game asks for.

void AppMain::watchSongs(std::vector<plumnin::SynthMusic::Song> songs, bool keepAsked) {
    std::vector<plumnin::SongWatcher::Request> requests;
    for (const plumnin::SynthMusic::Song& s : songs)
        if (!s.request.empty()) requests.push_back({s.request, s.number});
    synth_->setSongs(std::move(songs), keepAsked);
    if (plumnin::Console* n = nintendo()) songWatcher_.attach(n, synth_.get(), requests);
}

void AppMain::applySynth() {
    const Settings& settings = m_->settings;
    App& app = m_->app;
    plumnin::Console* n = nintendo();
    // The SoundFont is loaded when the synthesizer is on for a Nintendo game, or its
    // instrument editor is open (it plays the songs with it, game or no game).
    if ((settings.synth && n) || m_->ui.editorOpen()) {
        const std::string path = settings.soundfont.empty() ? m_->paths.soundfont : settings.soundfont;
        if (path != synthFont_) {
            synthFont_ = path;
            std::vector<uint8_t> data;
            synthFontOk_ = readFile(path, data) && synth_->loadSoundfont(data);
            if (!synthFontOk_)
                m_->ui.notify(trf("No se pudo abrir el SoundFont %s: la música suena original.", path.c_str()));
        }
    }
    synth_->setEffects(settings.reverb, settings.chorus);
    synth_->setEqualizer(settings.equalizer);
    if (!n) {
        // (The console watched before is gone: nothing to take the watcher off.)
        if (synthConsole_) songWatcher_.release();
        synthConsole_ = nullptr;
        return;
    }
    const bool on = settings.synth && n->synthSupported() && synthFontOk_;
    // Another game: what was learnt of the last one's instruments does not apply.
    if (n != synthConsole_ || app.romPath != synthGame_) {
        if (n != synthConsole_) songWatcher_.release();
        synthConsole_ = n;
        synthGame_ = app.romPath;
        const std::string& sound = m_->paths.sound;
        synth_->forget();
        synth_->setAssignments(plumnin::InstrumentEditor::load(sound, app.romPath));
        watchSongs(plumnin::InstrumentEditor::songsFor(sound, app.romPath), false);
        synth_->setSoundEffects(plumnin::InstrumentEditor::effectsFor(sound, app.romPath), settings.effectsOriginal);
    }
    if (synth_->soundEffectsOriginal() != settings.effectsOriginal)
        synth_->setSoundEffects(plumnin::InstrumentEditor::effectsFor(m_->paths.sound, app.romPath), settings.effectsOriginal);
    // With the chip's own sound, the notes are still followed for the Partitura and to
    // switch instruments off.
    const bool follow = !on && n->synthSupported() && (m_->ui.scoreOpen() || !gameSilenced_.empty());
    synth_->setFollowOnly(follow);
    n->setSynth(on || follow ? synth_.get() : nullptr, settings.chipMix);
}

// ---- The light guns (Sega's).

bool AppMain::smsAimed(int port) const {
    const App& app = m_->app;
    const MegaDrive* md = sega();
    return app.romLoaded && md && md->isMasterSystem() && isMasterSystemController(md->controller(port));
}

bool AppMain::mouseAims() const {
    const App& app = m_->app;
    if (!app.romLoaded) return false;
    if (const plumnin::Console* n = nintendo()) return plumnin::isLightGun(n->padType(1));
    const MegaDrive* md = sega();
    if (!md) return false;
    if (md->isMasterSystem()) return smsAimed(0) || smsAimed(1);
    return isLightGun(md->padType(1));
}

void AppMain::fillUiState(UiState& uiState, bool paused, bool netSession) {
    App& app = m_->app;
    Ui& ui = m_->ui;
    uiState.cheatsSystem = cheatsSystem_;
    uiState.botLoaded = bot_ != nullptr;
    uiState.botPlaying = bot_ && botPlays_;
    uiState.botName = bot_ ? bot_->name() : std::string();
    uiState.family = app.console ? app.console->family() : Family::Sega;
    uiState.system = app.console ? app.console->system() : ConsoleSystem::MegaDrive;
    plumnin::Console* n = nintendo();
    uiState.synthOn = n && n->synth();
    uiState.nintendo = n;
    MegaDrive* md = sega();
    uiState.editor.loadedGame = app.romLoaded && md ? app.romPath : std::string();
    uiState.editor.recording = recording_;
    uiState.editor.recordedSeconds = md ? recorder_.secondsAt(md->masterClocks()) : 0;
    uiState.editor.soundfontReady = rolandFontOk_;
    // The Partitura: the editor's track while it has one open, else the game's notes.
    scoreMusic_ = plumsg::ScoreMusic{};
    songScore_ = false;
    trackScore_ = editor_->isOpen() && editor_->trackLoaded();
    if (trackScore_) {
        scoreMusic_.notes = &editor_->trackScore();
        scoreMusic_.clockRate = editor_->trackClock();
        scoreMusic_.now = editor_->trackPosition();
        scoreMusic_.length = editor_->trackLength();
        scoreMusic_.playing = editor_->playing();
        scoreMusic_.track = true;
        const plumsg::RolandSound* sound = &editor_->synth();
        scoreMusic_.soundName = [sound](uint32_t fp) { return rolandSoundName(*sound, fp); };
        scoreMusic_.silenced = &editor_->silencedInstruments();
    } else if (app.romLoaded && md && md->rolandSound() && !m_->ui.songPlaying()) {
        scoreMusic_.notes = &roland_->score();
        scoreMusic_.now = static_cast<double>(roland_->scoreClock()) / plumsg::RolandSound::kScoreClock;
        scoreMusic_.playing = !paused;
        scoreMusic_.canSpeed = !m_->hardcore() && !netSession;
        const plumsg::RolandSound* sound = roland_.get();
        scoreMusic_.soundName = [sound](uint32_t fp) { return rolandSoundName(*sound, fp); };
        scoreMusic_.silenced = &gameSilenced_;
    } else if ((songScore_ = m_->ui.songPlaying())) {
        // A song of the Nintendo instrument editor: its synthesizer's notes as it plays.
        const plumnin::SynthMusic* synth = &m_->ui.nintendoEditor().synth();
        scoreMusic_.notes = &synth->score();
        scoreMusic_.clockRate = synth->clockHz();
        scoreMusic_.now = static_cast<double>(synth->scoreClock()) / synth->clockHz();
        scoreMusic_.playing = true;
        scoreMusic_.canSpeed = false;
        scoreMusic_.voiceNames = m_->ui.nintendoEditor().songVoiceNames();
        scoreMusic_.soundName = [synth](uint32_t fp) { return nintendoSoundName(*synth, fp); };
    } else if (app.romLoaded && n && n->synth()) {
        // A Nintendo game's: its synthesizer's notes, on the console's sound clock.
        const plumnin::SynthMusic* synth = n->synth();
        scoreMusic_.notes = &synth->score();
        scoreMusic_.clockRate = synth->clockHz();
        scoreMusic_.now = static_cast<double>(synth->scoreClock()) / synth->clockHz();
        scoreMusic_.playing = !paused;
        scoreMusic_.canSpeed = !m_->hardcore() && !netSession;
        scoreMusic_.voiceNames = plumnin::InstrumentEditor::voiceNames(n->system());
        scoreMusic_.soundName = [synth](uint32_t fp) { return nintendoSoundName(*synth, fp); };
        scoreMusic_.silenced = &gameSilenced_;
    }
    uiState.score = scoreMusic_.notes ? &scoreMusic_ : nullptr;
    uiState.disc = app.romLoaded && md && md->megaCd();
    // The light guns: the picture as the last loop drew it, the mouse where it went
    // (not over the menus), and each player's stick or d-pad.
    uiState.crosshairs.clear();
    uiState.hideMouse = false;
    // In netplay, only the gun this player holds, aimed as their first gun.
    const int netGun = m_->netPlaying() ? this->netGun() : -1;
    if (mouseAims() && (!m_->netPlaying() || netGun >= 0)) {
        if (app.romPath != gunRom_) {
            gunRom_ = app.romPath;
            gunAim_.forget();
        }
        SDL_Window* window = m_->window;
        int ww, wh, dw, dh;
        SDL_GetWindowSize(window, &ww, &wh);
        SDL_GL_GetDrawableSize(window, &dw, &dh);
        const float scale = dw > 0 ? static_cast<float>(ww) / static_cast<float>(dw) : 1.0f;
        const VideoFrame& f = app.console->frame();
        const Viewport pic = pictureArea(f, Viewport{0, 0, dw, std::max(1, dh - ui.menuHeight())}, m_->settings.render);
        const float colW = static_cast<float>(pic.width) / static_cast<float>(f.width);
        gunAim_.setPicture((static_cast<float>(pic.x) + colW * static_cast<float>(f.wideLeft)) * scale,
                           static_cast<float>(dh - pic.y - pic.height) * scale,
                           colW * static_cast<float>(f.consoleWidth()) * scale, static_cast<float>(pic.height) * scale);
        int mx, my;
        const Uint32 mouse = SDL_GetMouseState(&mx, &my);
        const bool mouseFree = !ui.mouseBusy() && (SDL_GetWindowFlags(window) & SDL_WINDOW_MOUSE_FOCUS);
        if (mouseFree && (mx != lastMouseX_ || my != lastMouseY_)) gunAim_.mouseMoved(static_cast<float>(mx), static_cast<float>(my));
        lastMouseX_ = mx;
        lastMouseY_ = my;
        gunAim_.mouseButtons(mouseFree && (mouse & SDL_BUTTON_LMASK), mouseFree && (mouse & SDL_BUTTON_RMASK),
                             mouseFree && (mouse & SDL_BUTTON_MMASK));
        const bool keyboard = !ui.keyboardBusy();
        const bool sms = md && md->isMasterSystem();
        const Uint64 nowAim = SDL_GetPerformanceCounter();
        const double freq = static_cast<double>(SDL_GetPerformanceFrequency());
        const float seconds = std::min(0.1f, static_cast<float>(static_cast<double>(nowAim - lastAim_) / freq));
        lastAim_ = nowAim;
        bool anyGun = false;
        for (int g = 0; g < 2; ++g) {
            // A Master System game: each port's own (the paddle draws no crosshair).
            // A Nintendo light gun: one, aimed by the mouse and the first player.
            if (sms ? !smsAimed(g) : g == 1 && (!md || md->padType(1) != PadType::Justifier)) continue;
            if (netGun >= 0 && g != 0) continue;
            float sx, sy;
            m_->input.leftStick(g, &sx, &sy);
            if (!paused) gunAim_.move(g, m_->input.poll(g, keyboard), sx, sy, seconds);
            if (sms && md->controller(g) == PadType::Paddle) continue;
            // The Justifier's pink gun waits until the second player takes it.
            if (!sms && netGun < 0 && !gunAim_.used(g)) continue;
            anyGun = true;
            UiState::Crosshair c;
            c.onPicture = gunAim_.crosshair(g, &c.x, &c.y);
            c.gun = netGun >= 0 ? netGun : g;
            uiState.crosshairs.push_back(c);
        }
        uiState.hideMouse = anyGun && mouseFree && gunAim_.over(static_cast<float>(mx), static_cast<float>(my));
    }
}

void AppMain::actions(const UiActions& act, bool& paused, bool padMenuOpen) {
    App& app = m_->app;
    const Settings& settings = m_->settings;
    MegaDrive* md = sega();
    if (!act.loadBot.empty() && app.romLoaded) loadBot(act.loadBot, true);
    if (act.toggleBot && bot_ && !m_->netPlaying() && !m_->hardcore()) {
        botPlays_ = !botPlays_;
        m_->ui.notify(botPlays_ ? trf("El jugador 2 lo juega el bot %s", bot_->name().c_str())
                                : std::string(tr("El jugador 2 vuelve a ser un mando")));
    }
    musicSpeed_ = act.musicSpeed;
    // Another BIOS for the Neo Geo game being played: it starts again on it (its backup RAM
    // saved and read again, as on any load).
    if (act.neoGeoBiosChanged && app.romLoaded && app.console->neoGeo() && !m_->netPlaying()) {
        neoGeoBiosKind = settings.neoGeoBiosKind;
        const std::string path = app.romPath;
        if (!app.load(path, m_->window)) m_->ui.showError(app.lastError);
    }
    if (trackScore_) {
        if (act.score.togglePlay) editor_->togglePlay();
        if (act.score.stop) editor_->stopTrack();
        if (act.score.seek >= 0) editor_->seekTrack(act.score.seek);
        if (act.score.toggleSound) editor_->toggleInstrument(act.score.toggleSound);
    } else if (act.score.toggleSound && !songScore_) {
        if (!gameSilenced_.erase(act.score.toggleSound)) gameSilenced_.insert(act.score.toggleSound);
        if (nintendo()) synth_->setListening(0, gameSilenced_);
        else roland_->setListening(0, gameSilenced_);
        applySound();
    }
    // Sacar la música de todos los juegos waits while a game is being played.
    m_->ui.musicBatch().setPaused(app.romLoaded && !paused && !padMenuOpen);
    if (act.equalizerChanged) {
        roland_->setEqualizer(settings.equalizer);
        synth_->setEqualizer(settings.equalizer);
        editor_->useEqualizer(settings.equalizer);
    }
    if (act.soundChanged) applySound();
    if (act.soundChanged && app.romLoaded) applyInstruments(app.romPath);
    if (act.soundChanged && editor_->isOpen() && loadSoundfont())
        editor_->useSoundfont(*roland_, settings.reverb, settings.chorus, settings.equalizer);
    if (act.openEditor) {
        loadSoundfont();
        editor_->useSoundfont(*roland_, settings.reverb, settings.chorus, settings.equalizer);
        editor_->open(act.editorFor, act.editorElsewhere);
    }
    if (act.startRecording && app.romLoaded && md && !recording_) {
        recording_ = true;
        md->setVgmWriter(&recorder_);
        paused = false;
    }
    if (act.stopRecording || (recording_ && !editor_->isOpen())) stopRecording();
    if (act.assignmentsChanged && app.romLoaded) applyInstruments(app.romPath);
}

// An instrument editor is playing: the game waits, and its track is heard.
bool AppMain::playMusic(double frameSeconds, Audio& audio, FramePacer& pacer, double& turnTarget) {
    const Settings& settings = m_->settings;
    if (editor_->playing()) {
        std::vector<int16_t> samples;
        // At another speed the track plays more or less of itself in the same time:
        // the synthesizer's notes keep their pitch, the chips' sound goes higher or lower.
        editor_->play(frameSeconds * musicSpeed_, audio.rate() / musicSpeed_, samples);
        audio.push(samples, settings.volume, settings.mute || m_->capturing);
        pacer.reset();
        return true;
    }
    Ui& ui = m_->ui;
    if (!ui.songPlaying()) return false;
    turnTarget = 60;
    // 60 steps a second whatever the loop's rate (a PAL game's 50, high refresh's 120).
    for (int n = pacer.framesForTick(frameSeconds * 60.0); n > 0; --n) {
        std::vector<int16_t> out;
        ui.playSong(1.0 / 60.0, audio.rate(), out);
        audio.push(out, settings.volume, settings.mute || m_->capturing);
    }
    return true;
}

namespace {

// A Nintendo light gun from the pad of the player who holds it (input's slots: A is the
// Sega pad's C, X its Y): A or the mouse's left button the trigger, B or the right one
// the Super Scope's Cursor and a Zapper shot off the screen (to reload), Start or the
// middle one Pause, X held the Turbo switch.
plumnin::GunState nintendoGun(plumnin::PadType type, const PadState& pad) {
    plumnin::GunState gun;
    const bool fire = pad.c || pad.mouseLeft, second = pad.b || pad.mouseRight;
    const bool zapper = type == plumnin::PadType::Zapper;
    gun.pause = pad.start || pad.mouseMiddle;
    gun.turbo = pad.y;
    gun.trigger = fire || (zapper && second);
    gun.cursor = !zapper && second;
    if (!(zapper && second)) {
        gun.x = pad.aimX;
        gun.y = pad.aimY;
    }
    return gun;
}

// A Mega Drive light gun from its player's pad, as LightGunAim::state() makes it: A or
// the mouse's left button the trigger, C or the right one the trigger off the screen,
// Start or the middle one Start, B and X the Menacer's A and B.
plumsg::GunState segaGun(const PadState& pad) {
    plumsg::GunState gun;
    const bool reload = pad.c || pad.mouseRight;
    gun.trigger = pad.a || reload || pad.mouseLeft;
    gun.start = pad.start || pad.mouseMiddle;
    gun.a = pad.b;
    gun.b = pad.x;
    if (!reload) {
        gun.x = pad.aimX;
        gun.y = pad.aimY;
    }
    return gun;
}

}  // namespace

int AppMain::netGun() const {
    if (netPlayer_ < 0 || !mouseAims()) return -1;
    if (const plumnin::Console* n = nintendo()) return netPlayer_ == 1 && plumnin::isLightGun(n->padType(1)) ? 0 : -1;
    const MegaDrive* md = sega();
    if (!md || md->isMasterSystem()) return -1;
    if (md->padType(1) == PadType::Justifier) return netPlayer_;
    return md->padType(1) == PadType::Menacer && netPlayer_ == 0 ? 0 : -1;
}

PadState AppMain::netPad(const PadState& pad) const {
    PadState p = pad;
    if (netGun() < 0) return p;
    const VideoFrame& f = m_->app.console->frame();
    const MegaDrive* md = sega();
    const int lines = md && f.interlaced ? f.height / 2 : f.height;
    int x, y;
    gunAim_.position(0, f.consoleWidth(), lines, &x, &y);
    p.aimX = static_cast<int16_t>(x);
    p.aimY = static_cast<int16_t>(y);
    p.mouseLeft = gunAim_.mouseTrigger();
    p.mouseRight = gunAim_.mouseReload();
    p.mouseMiddle = gunAim_.mouseStart();
    return p;
}

void AppMain::netGuns(const PadState& one, const PadState& two) {
    if (plumnin::Console* n = nintendo()) {
        // The second port's gun is the guest's, the second player.
        if (plumnin::isLightGun(n->padType(1))) n->setGun(1, nintendoGun(n->padType(1), two));
        return;
    }
    MegaDrive* md = sega();
    if (!md || md->isMasterSystem() || !isLightGun(md->padType(1))) return;
    md->setGun(0, segaGun(one));
    if (md->padType(1) == PadType::Justifier) md->setGun(1, segaGun(two));
}

void AppMain::aim(bool keyboard) {
    if (!mouseAims()) return;
    if (plumnin::Console* n = nintendo()) {
        // The Zapper and the Super Scope, in the second port, aimed by the mouse and the
        // first player.
        const VideoFrame& f = n->frame();
        PadState pad = m_->input.poll(0, keyboard);
        int x, y;
        gunAim_.position(0, f.consoleWidth(), f.height, &x, &y);
        pad.aimX = static_cast<int16_t>(x);
        pad.aimY = static_cast<int16_t>(y);
        pad.mouseLeft = gunAim_.mouseTrigger();
        pad.mouseRight = gunAim_.mouseReload();
        pad.mouseMiddle = gunAim_.mouseStart();
        n->setGun(1, nintendoGun(n->padType(1), pad));
        return;
    }
    MegaDrive& console = *sega();
    const VideoFrame& f = console.frame();
    const int lines = f.interlaced ? f.height / 2 : f.height;
    for (int g = 0; g < 2; ++g) {
        const PadState pad = m_->input.poll(g, keyboard);
        const plumsg::GunState gun = gunAim_.state(g, pad, f.consoleWidth(), lines);
        console.setGun(g, gun);
        if (smsAimed(g) && console.controller(g) == PadType::Paddle) {
            plumsg::PaddleState paddle;
            paddle.position = gunAim_.knob(g);
            paddle.button = gun.trigger || pad.b;
            console.setPaddle(g, paddle);
        }
    }
}

}  // namespace plumemu
