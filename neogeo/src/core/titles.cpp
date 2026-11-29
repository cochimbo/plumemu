// The names of the Neo Geo's games, by the name of their MAME set: a set's zip is called
// mslug.zip, and the library shows "Metal Slug - Super Vehicle-001".
#include <algorithm>
#include <cctype>
#include <cstring>
#include <iterator>

#include "game_file.h"

namespace plumneo {

namespace {

struct Title {
    const char* set;
    const char* title;
};

// Sorted by set.
constexpr Title kTitles[] = {
    {"2020bb", "2020 Super Baseball"},
    {"3countb", "3 Count Bout"},
    {"alpham2", "Alpha Mission II"},
    {"androdun", "Andro Dunos"},
    {"aodk", "Aggressors of Dark Kombat"},
    {"aof", "Art of Fighting"},
    {"aof2", "Art of Fighting 2"},
    {"aof3", "Art of Fighting 3 - The Path of the Warrior"},
    {"bakatono", "Bakatonosama Mahjong Manyuki"},
    {"bangbead", "Bang Bead"},
    {"bjourney", "Blue's Journey"},
    {"blazstar", "Blazing Star"},
    {"breakers", "Breakers"},
    {"breakrev", "Breakers Revenge"},
    {"bstars", "Baseball Stars Professional"},
    {"bstars2", "Baseball Stars 2"},
    {"burningf", "Burning Fight"},
    {"crsword", "Crossed Swords"},
    {"ctomaday", "Captain Tomaday"},
    {"cyberlip", "Cyber-Lip"},
    {"doubledr", "Double Dragon"},
    {"eightman", "Eight Man"},
    {"fatfursp", "Fatal Fury Special"},
    {"fatfury1", "Fatal Fury - King of Fighters"},
    {"fatfury2", "Fatal Fury 2"},
    {"fatfury3", "Fatal Fury 3 - Road to the Final Victory"},
    {"fbfrenzy", "Football Frenzy"},
    {"fightfev", "Fight Fever"},
    {"flipshot", "Battle Flip Shot"},
    {"galaxyfg", "Galaxy Fight - Universal Warriors"},
    {"ganryu", "Ganryu"},
    {"garou", "Garou - Mark of the Wolves"},
    {"ghostlop", "Ghostlop"},
    {"goalx3", "Goal! Goal! Goal!"},
    {"gowcaizr", "Voltage Fighter Gowcaizer"},
    {"gpilots", "Ghost Pilots"},
    {"gururin", "Gururin"},
    {"ironclad", "Ironclad"},
    {"izumo", "Shinobi no Izumo"},
    {"janshin", "Janshin Densetsu - Quest of Jongmaster"},
    {"jockeygp", "Jockey Grand Prix"},
    {"joyjoy", "Puzzled"},
    {"kabukikl", "Far East of Eden - Kabuki Klash"},
    {"karnovr", "Karnov's Revenge"},
    {"kizuna", "Kizuna Encounter - Super Tag Battle"},
    {"kof2000", "The King of Fighters 2000"},
    {"kof2001", "The King of Fighters 2001"},
    {"kof2002", "The King of Fighters 2002"},
    {"kof2003", "The King of Fighters 2003"},
    {"kof94", "The King of Fighters '94"},
    {"kof95", "The King of Fighters '95"},
    {"kof96", "The King of Fighters '96"},
    {"kof97", "The King of Fighters '97"},
    {"kof98", "The King of Fighters '98 - The Slugfest"},
    {"kof99", "The King of Fighters '99 - Millennium Battle"},
    {"kotm", "King of the Monsters"},
    {"kotm2", "King of the Monsters 2 - The Next Thing"},
    {"lastblad", "The Last Blade"},
    {"lastbld2", "The Last Blade 2"},
    {"lbowling", "League Bowling"},
    {"legendos", "Legend of Success Joe"},
    {"lresort", "Last Resort"},
    {"magdrop2", "Magical Drop II"},
    {"magdrop3", "Magical Drop III"},
    {"maglord", "Magician Lord"},
    {"mahretsu", "Mahjong Kyoretsuden"},
    {"marukodq", "Chibi Maruko-chan Deluxe Quiz"},
    {"matrim", "Power Instinct Matrimelee"},
    {"miexchng", "Money Puzzle Exchanger"},
    {"minasan", "Minasan no Okagesamadesu! Dai Sugoroku Taikai"},
    {"mosyougi", "Syougi No Tatsujin - Master of Syougi"},
    {"mslug", "Metal Slug - Super Vehicle-001"},
    {"mslug2", "Metal Slug 2 - Super Vehicle-001/II"},
    {"mslug3", "Metal Slug 3"},
    {"mslug4", "Metal Slug 4"},
    {"mslug5", "Metal Slug 5"},
    {"mslugx", "Metal Slug X - Super Vehicle-001"},
    {"mutnat", "Mutation Nation"},
    {"nam1975", "NAM-1975"},
    {"ncombat", "Ninja Combat"},
    {"ncommand", "Ninja Commando"},
    {"neobombe", "Neo Bomberman"},
    {"neocup98", "Neo-Geo Cup '98 - The Road to the Victory"},
    {"neodrift", "Neo Drift Out - New Technology"},
    {"neomrdo", "Neo Mr. Do!"},
    {"ninjamas", "Ninja Master's"},
    {"nitd", "Nightmare in the Dark"},
    {"overtop", "Over Top"},
    {"panicbom", "Panic Bomber"},
    {"pbobbl2n", "Puzzle Bobble 2"},
    {"pbobblen", "Puzzle Bobble"},
    {"pgoal", "Pleasure Goal - 5 on 5 Mini Soccer"},
    {"pnyaa", "Pochi and Nyaa"},
    {"popbounc", "Pop 'n Bounce"},
    {"preisle2", "Prehistoric Isle 2"},
    {"pspikes2", "Power Spikes II"},
    {"pulstar", "Pulstar"},
    {"puzzldpr", "Puzzle De Pon! R!"},
    {"puzzledp", "Puzzle De Pon!"},
    {"quizdai2", "Quiz Meitantei Neo & Geo"},
    {"quizdais", "Quiz Daisousa Sen - The Last Count Down"},
    {"quizkof", "Quiz King of Fighters"},
    {"ragnagrd", "Ragnagard"},
    {"rbff1", "Real Bout Fatal Fury"},
    {"rbff2", "Real Bout Fatal Fury 2 - The Newcomers"},
    {"rbffspec", "Real Bout Fatal Fury Special"},
    {"ridhero", "Riding Hero"},
    {"roboarmy", "Robo Army"},
    {"rotd", "Rage of the Dragons"},
    {"s1945p", "Strikers 1945 Plus"},
    {"samsh5sp", "Samurai Shodown V Special"},
    {"samsho", "Samurai Shodown"},
    {"samsho2", "Samurai Shodown II"},
    {"samsho3", "Samurai Shodown III"},
    {"samsho4", "Samurai Shodown IV - Amakusa's Revenge"},
    {"samsho5", "Samurai Shodown V"},
    {"savagere", "Savage Reign"},
    {"sdodgeb", "Super Dodge Ball"},
    {"sengoku", "Sengoku"},
    {"sengoku2", "Sengoku 2"},
    {"sengoku3", "Sengoku 3"},
    {"shocktr2", "Shock Troopers - 2nd Squad"},
    {"shocktro", "Shock Troopers"},
    {"socbrawl", "Soccer Brawl"},
    {"sonicwi2", "Aero Fighters 2"},
    {"sonicwi3", "Aero Fighters 3"},
    {"spinmast", "Spin Master"},
    {"ssideki", "Super Sidekicks"},
    {"ssideki2", "Super Sidekicks 2 - The World Championship"},
    {"ssideki3", "Super Sidekicks 3 - The Next Glory"},
    {"ssideki4", "The Ultimate 11 - The SNK Football Championship"},
    {"stakwin", "Stakes Winner"},
    {"stakwin2", "Stakes Winner 2"},
    {"strhoop", "Street Hoop"},
    {"superspy", "The Super Spy"},
    {"svc", "SNK vs. Capcom - SVC Chaos"},
    {"tophuntr", "Top Hunter - Roddy & Cathy"},
    {"tpgolf", "Top Player's Golf"},
    {"trally", "Thrash Rally"},
    {"turfmast", "Neo Turf Masters"},
    {"twinspri", "Twinkle Star Sprites"},
    {"tws96", "Tecmo World Soccer '96"},
    {"viewpoin", "Viewpoint"},
    {"wakuwak7", "Waku Waku 7"},
    {"wh1", "World Heroes"},
    {"wh2", "World Heroes 2"},
    {"wh2j", "World Heroes 2 Jet"},
    {"whp", "World Heroes Perfect"},
    {"wjammers", "Windjammers"},
    {"zedblade", "Zed Blade"},
    {"zintrckb", "Zintrick"},
    {"zupapa", "Zupapa!"},
};

}  // namespace

std::string setTitle(const std::string& name) {
    std::string set = name;
    std::transform(set.begin(), set.end(), set.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto find = [](const std::string& key) -> const char* {
        const auto it = std::lower_bound(std::begin(kTitles), std::end(kTitles), key,
                                         [](const Title& t, const std::string& s) { return std::strcmp(t.set, s.c_str()) < 0; });
        return it != std::end(kTitles) && key == it->set ? it->title : nullptr;
    };
    if (const char* t = find(set)) return t;
    // A clone's set is its parent's with a letter or two more (kof98a, samsho2k, mslug3h).
    for (size_t cut = 1; cut <= 2 && set.size() > cut + 3; ++cut)
        if (const char* t = find(set.substr(0, set.size() - cut))) return std::string(t) + " (" + set + ")";
    return name;
}

}  // namespace plumneo
