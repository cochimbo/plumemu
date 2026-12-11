#include "level_games.h"

#include <cctype>
#include <iterator>

#include "core/i18n.h"

namespace plumemu {

namespace {

// Each title as its file is named (No-Intro), compared without case, spaces or signs.
constexpr LevelMapGame kGames[] = {
    {ConsoleSystem::MegaDrive, "Sonic The Hedgehog", N_("Cada acto entero, con su fondo")},
    {ConsoleSystem::MegaDrive, "Sonic The Hedgehog 2", N_("Cada acto entero, con su fondo")},
    {ConsoleSystem::MegaDrive, "Sonic The Hedgehog 3", N_("Cada acto entero, con su fondo")},
    {ConsoleSystem::MegaDrive, "Sonic & Knuckles", N_("Cada acto entero, con su fondo")},
    {ConsoleSystem::MegaDrive, "Sonic & Knuckles + Sonic The Hedgehog 2", N_("Cada acto entero, con su fondo")},
    {ConsoleSystem::MegaDrive, "Sonic & Knuckles + Sonic The Hedgehog 3", N_("Cada acto entero, con su fondo")},
    {ConsoleSystem::MegaDrive, "Sonic 3 & Knuckles", N_("Cada acto entero, con su fondo")},
    {ConsoleSystem::MasterSystem, "Sonic The Hedgehog", N_("Cada acto entero y las fases especiales")},
    {ConsoleSystem::MasterSystem, "Sonic The Hedgehog 2", N_("Cada acto entero")},
    {ConsoleSystem::MasterSystem, "Sonic Chaos", N_("Cada acto entero")},
    {ConsoleSystem::MasterSystem, "Wonder Boy III - The Dragon's Trap", N_("Cada sala entera, con todas sus pantallas"), true},
    {ConsoleSystem::GameGear, "Sonic The Hedgehog - Triple Trouble", N_("Cada acto entero")},
    {ConsoleSystem::Nes, "Super Mario Bros.", N_("Cada nivel entero")},
    {ConsoleSystem::Nes, "The Legend of Zelda", N_("El mundo entero y cada mazmorra")},
    {ConsoleSystem::Nes, "Metroid", N_("Cada zona entera")},
    {ConsoleSystem::Nes, "Mega Man 2", N_("Las fases de los ocho robots y el castillo de Wily")},
    {ConsoleSystem::Nes, "Mega Man 3", N_("Cada fase entera: los robots, Doc Robot y el castillo de Wily")},
    {ConsoleSystem::Nes, "Mega Man 4", N_("Cada fase entera con sus caminos: los robots y los castillos de Cossack y de Wily")},
    {ConsoleSystem::Nes, "Mega Man 5", N_("Cada fase entera con sus caminos: los robots y los castillos de Proto Man y de Wily")},
    {ConsoleSystem::Nes, "Mega Man 6", N_("Cada fase entera con sus caminos: los robots, la fortaleza de Mr. X y el castillo de Wily")},
    {ConsoleSystem::Nes, "Castlevania", N_("Cada fase entera, con sus dos partes")},
    {ConsoleSystem::Nes, "Super Mario Bros. 3", N_("Cada nivel y el mapa de cada mundo")},
    {ConsoleSystem::Snes, "Super Metroid", N_("Cada zona entera, con todas sus salas"), true},
    {ConsoleSystem::Snes, "Super Mario World", N_("Cada nivel y el mapa del mundo")},
    {ConsoleSystem::Snes, "Super Mario World 2 - Yoshi's Island", N_("Cada zona de cada nivel")},
    {ConsoleSystem::Snes, "Super Castlevania IV", N_("Cada tramo de cada bloque, entero")},
    {ConsoleSystem::Snes, "Donkey Kong Country", N_("Cada nivel entero")},
    {ConsoleSystem::Snes, "Mega Man X", N_("Cada fase entera, con su fondo"), true},
    {ConsoleSystem::Snes, "Mega Man X2", N_("Cada fase entera"), true},
    {ConsoleSystem::Snes, "Mega Man X3", N_("Cada fase entera"), true},
    {ConsoleSystem::Snes, "The Legend of Zelda - A Link to the Past", N_("El Mundo de la Luz y el Mundo Oscuro enteros, y cada sala por dentro")},
    {ConsoleSystem::Snes, "Illusion of Gaia", N_("El sitio en que estés, entero"), true},
    {ConsoleSystem::GameBoyColor, "The Legend of Zelda - Link's Awakening DX", N_("Koholint entera y cada mazmorra")},
    {ConsoleSystem::GameBoyAdvance, "The Legend of Zelda - The Minish Cap", N_("Hyrule entera, y cada mazmorra y cada grupo de casas y cuevas con todas sus salas"), true},
    {ConsoleSystem::GameBoy, "Pokemon - Red Version", N_("Kanto entera por fuera y cada interior")},
    {ConsoleSystem::GameBoy, "Pokemon - Blue Version", N_("Kanto entera por fuera y cada interior")},
    {ConsoleSystem::GameBoy, "Pokemon - Yellow Version - Special Pikachu Edition", N_("Kanto entera por fuera y cada interior")},
    {ConsoleSystem::GameBoyColor, "Pokemon - Yellow Version - Special Pikachu Edition", N_("Kanto entera por fuera y cada interior")},
    {ConsoleSystem::GameBoyColor, "Pokemon - Gold Version", N_("Johto y Kanto enteras por fuera y cada interior"), true},
    {ConsoleSystem::GameBoyColor, "Pokemon - Silver Version", N_("Johto y Kanto enteras por fuera y cada interior"), true},
    {ConsoleSystem::GameBoyColor, "Pokemon - Crystal Version", N_("Johto y Kanto enteras por fuera y cada interior"), true},
    {ConsoleSystem::GameBoyAdvance, "Pokemon - Ruby Version", N_("Hoenn entera por fuera y cada interior"), true},
    {ConsoleSystem::GameBoyAdvance, "Pokemon - Sapphire Version", N_("Hoenn entera por fuera y cada interior"), true},
    {ConsoleSystem::GameBoyAdvance, "Pokemon - Emerald Version", N_("Hoenn entera por fuera y cada interior"), true},
    {ConsoleSystem::GameBoyAdvance, "Pokemon - FireRed Version", N_("Kanto y las Islas Sete por fuera y cada interior"), true},
    {ConsoleSystem::GameBoyAdvance, "Pokemon - LeafGreen Version", N_("Kanto y las Islas Sete por fuera y cada interior"), true},
    {ConsoleSystem::GameBoyAdvance, "Metroid Fusion", N_("Cada sector entero, con todas sus salas"), true},
    {ConsoleSystem::GameBoyAdvance, "Metroid - Zero Mission", N_("Cada zona entera, con todas sus salas"), true},
    {ConsoleSystem::GameBoyAdvance, "Castlevania - Aria of Sorrow", N_("El castillo entero, con todas sus salas"), true},
    {ConsoleSystem::GameBoyAdvance, "Castlevania - Circle of the Moon", N_("El castillo entero, con todas sus salas"), true},
    {ConsoleSystem::GameBoyAdvance, "Castlevania - Harmony of Dissonance", N_("Los dos castillos enteros, con todas sus salas"), true},
    {ConsoleSystem::GameBoy, "Metroid II - Return of Samus", N_("Cada zona por la que se mueve la cámara, entera")},
    {ConsoleSystem::GameBoyColor, "The Legend of Zelda - Oracle of Seasons", N_("Holodrum y Subrosia enteras, cada zona en su estación, y cada piso de cada mazmorra"), true},
    {ConsoleSystem::GameBoyColor, "The Legend of Zelda - Oracle of Ages", N_("Labrynna entera, en el presente y en el pasado, y cada piso de cada mazmorra"), true},
    {ConsoleSystem::PcEngine, "Neutopia II", N_("El mundo entero, cada casa y cueva, y cada laberinto"), true},
    {ConsoleSystem::PcEngine, "Dragon's Curse", N_("Cada sala entera, con todas sus pantallas"), true},
    {ConsoleSystem::Msx2, "Vampire Killer", N_("Cada fase entera, con todas sus pantallas")},
    {ConsoleSystem::Msx2, "Akumajou Dracula", N_("Cada fase entera, con todas sus pantallas")},
    {ConsoleSystem::WonderSwanColor, "Final Fantasy", N_("El mundo entero, y el pueblo, castillo o mazmorra en que estés")},
    {ConsoleSystem::WonderSwanColor, "Final Fantasy II", N_("El pueblo, castillo o mazmorra en que estés")},
    {ConsoleSystem::GameBoyAdvance, "Wario Land 4", N_("Cada sala de cada nivel, entera, con su fondo"), true},
};

std::string normalized(const std::string& s) {
    std::string out;
    for (const char c : s)
        if (std::isalnum(static_cast<unsigned char>(c))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The file's name says it is the American cartridge: a tag (in brackets) that is U or UE,
// or a list of regions with USA in it.
bool american(const std::string& stem) {
    for (size_t open = stem.find('('); open != std::string::npos; open = stem.find('(', open + 1)) {
        const size_t close = stem.find(')', open);
        if (close == std::string::npos) break;
        const std::string tag = stem.substr(open + 1, close - open - 1);
        if (tag == "U" || tag == "UE") return true;
        size_t from = 0;
        while (from <= tag.size()) {
            size_t comma = tag.find(',', from);
            if (comma == std::string::npos) comma = tag.size();
            std::string region = tag.substr(from, comma - from);
            while (!region.empty() && region.front() == ' ') region.erase(region.begin());
            if (region == "USA") return true;
            from = comma + 1;
        }
    }
    return false;
}

}  // namespace

bool hasLevelMaps(ConsoleSystem system, const std::string& title, const std::string& stem) {
    // Some sets (GoodMSX and the like) add the other titles and the maker after a " - ":
    // "Vampire Killer - Akumajou Dracula - Konami" is still "Vampire Killer".
    const size_t dash = title.find(" - ");
    const std::string t = normalized(title);
    const std::string first = dash == std::string::npos ? t : normalized(title.substr(0, dash));
    for (const LevelMapGame& g : kGames)
        if (g.system == system && normalized(g.title) == t) return !g.americanOnly || american(stem);
    for (const LevelMapGame& g : kGames)
        if (g.system == system && normalized(g.title) == first) return !g.americanOnly || american(stem);
    return false;
}

const LevelMapGame* levelMapGames(size_t& count) {
    count = std::size(kGames);
    return kGames;
}

}  // namespace plumemu
