#include "controllers.h"

#include "core/i18n.h"

namespace plumemu {

namespace {

constexpr const char* kIni[kDeviceCount] = {"6",   "3",      "none",   "menacer", "justifier",  "pad",
                                            "phaser", "paddle", "pad", "zapper", "superscope", "multitap"};

constexpr const char* kNames[kDeviceCount] = {
    N_("Mando de 6 botones"), N_("Mando de 3 botones"), N_("Nada"),           N_("Pistola Menacer"),
    N_("Pistola Justifier"),  N_("Mando (2 botones)"),  N_("Light Phaser"),   N_("Paddle"),
    N_("Mando"),              N_("Zapper"),             N_("Super Scope"),    N_("Multitap (hasta 5 mandos)")};

constexpr const char* kNoPadTip =
    N_("Como si no hubiera nada enchufado en el segundo puerto. Algunos juegos lo miran: ESPN\n"
       "Sunday Night NFL pone entonces al ordenador de jugador 2 en vez de esperar al mando 2\n"
       "(por ejemplo, en el sorteo de la moneda). En una partida en red el mando 2 se enchufa.");
constexpr const char* kNintendoNoPadTip =
    N_("Como si no hubiera nada enchufado en el segundo puerto. En una partida en red el mando 2\n"
       "se enchufa.");
constexpr const char* kLightGunTip =
    N_("Una pistola de luz en el segundo puerto, en lugar del mando 2: la Menacer de Sega (T2: The\n"
       "Arcade Game, Menacer 6-Game Cartridge...) o la Justifier de Konami (Lethal Enforcers I y II,\n"
       "Snatcher), que tiene una segunda pistola para el jugador 2. Se apunta con una mira en\n"
       "pantalla, movida con el ratón o con el stick izquierdo (o la cruceta) del mando.\n"
       "Gatillo: clic izquierdo o A. Disparar fuera de la pantalla (recargar): clic derecho o C.\n"
       "Start: clic central o Start. Botones A y B de la Menacer: B y X del mando.\n"
       "Los juegos que la usan (Corpse Killer, Crime Patrol, Mad Dog McCree, Lethal Enforcers...)\n"
       "la tienen ya en el puerto 2 si ahí hay un mando.\n"
       "Solo los juegos de Mega Drive y Mega CD; en una partida en red se enchufa un mando.");
constexpr const char* kPhaserTip =
    N_("La pistola de luz de la Master System (Light Phaser), en lugar del mando: Safari Hunt,\n"
       "Shooting Gallery, Operation Wolf, Rambo III, Wanted... Se apunta con una mira en pantalla,\n"
       "movida con el ratón o con el stick izquierdo (o la cruceta) del mando de ese jugador.\n"
       "Gatillo: clic izquierdo o A. Los juegos que la necesitan la tienen ya en el puerto 1 si ahí\n"
       "hay un mando. Solo los juegos de Master System; en una partida en red se enchufa un mando.");
constexpr const char* kPaddleTip =
    N_("El mando de rueda de la Master System japonesa (Paddle Control HPD-200): Woody Pop,\n"
       "Alex Kidd BMX Trial, Galactic Protector, Megumi Rescue. La rueda se gira moviendo el\n"
       "ratón a lo ancho de la imagen, o con el stick izquierdo (o la cruceta). Botón: clic\n"
       "izquierdo, A o B. Los juegos que lo necesitan lo tienen ya en el puerto 1 si ahí hay un\n"
       "mando. Solo los juegos de Master System; en una partida en red se enchufa un mando.");
constexpr const char* kZapperTip =
    N_("La pistola de luz de la NES, solo con juegos de NES (Duck Hunt, Hogan's Alley...). Se apunta\n"
       "con el ratón o con la cruceta del mando 1: el botón izquierdo o A disparan, y el derecho o B\n"
       "disparan fuera de la pantalla.");
constexpr const char* kSuperScopeTip =
    N_("La pistola de luz de la Super Nintendo, solo con sus juegos (Super Scope 6, Yoshi's Safari...).\n"
       "Se apunta con el ratón o con la cruceta del mando 1: el botón izquierdo o A disparan, el derecho\n"
       "o B son Cursor, el central o Start Pausa, y X mantenido el Turbo.");
constexpr const char* kMultitapTip =
    N_("El adaptador de cinco jugadores (TurboTap) en el único puerto de la consola, para los juegos\n"
       "de varios jugadores (Bomberman, Dungeon Explorer...). plumemu enchufa en él los mandos 1 y 2.");
constexpr const char* kOnePadTip =
    N_("Un solo mando enchufado en el puerto de la consola: juega solo el jugador 1.");

// The cross, as every console calls it.
#define CROSS N_("Arriba"), N_("Abajo"), N_("Izquierda"), N_("Derecha")

ConsoleControls segaPads(bool guns) {
    ConsoleControls c;
    c.realPorts = 2;
    c.ports = {{{Device::Pad6, Device::Pad3}}, {{Device::Pad6, Device::Pad3, Device::None}}};
    if (guns) c.ports[1].choices.insert(c.ports[1].choices.end(), {Device::Menacer, Device::Justifier});
    c.buttons = {CROSS, "A", "B", "C", "Start", "X", "Y", "Z", "Mode"};
    return c;
}

// A Nintendo console's buttons by where its own pad has them (the program's slots on a
// Nintendo console: A is Y, B B, C A, X L, Y X, Z R and Mode Select).
ConsoleControls nintendoPads(const char* y, const char* b, const char* a, const char* start, const char* l, const char* x,
                             const char* r, const char* select) {
    ConsoleControls c;
    c.buttons = {CROSS, y, b, a, start, l, x, r, select};
    return c;
}

std::array<ConsoleControls, kSystemCount> makeControls() {
    std::array<ConsoleControls, kSystemCount> all;
    auto at = [&](ConsoleSystem s) -> ConsoleControls& { return all[static_cast<size_t>(s)]; };
    at(ConsoleSystem::MegaDrive) = segaPads(true);
    at(ConsoleSystem::MegaCD) = segaPads(true);
    at(ConsoleSystem::Mega32X) = segaPads(false);
    at(ConsoleSystem::MegaCD).note = N_("Los puertos son los de la Mega Drive en la que va el Mega CD.");
    at(ConsoleSystem::Mega32X).note = N_("Los puertos son los de la Mega Drive en la que va el 32X.");

    ConsoleControls& sms = at(ConsoleSystem::MasterSystem);
    sms.realPorts = 2;
    sms.ports = {{{Device::SmsPad, Device::LightPhaser, Device::Paddle}}, {{Device::SmsPad, Device::LightPhaser, Device::Paddle}}};
    sms.buttons = {CROSS, N_("Botón 1"), N_("Botón 1 (otra tecla)"), N_("Botón 2"), N_("Pause (en la consola)"),
                   nullptr, nullptr, nullptr, nullptr};
    ConsoleControls& gg = at(ConsoleSystem::GameGear);
    gg.buttons = {CROSS, N_("Botón 1"), N_("Botón 1 (otra tecla)"), N_("Botón 2"), "Start", nullptr, nullptr, nullptr, nullptr};

    // Nintendo's handhelds have their buttons built in; the NES and the Super Nintendo two ports.
    for (ConsoleSystem s : {ConsoleSystem::GameBoy, ConsoleSystem::GameBoyColor})
        at(s) = nintendoPads(nullptr, "B", "A", "Start", nullptr, nullptr, nullptr, "Select");
    at(ConsoleSystem::GameBoyAdvance) = nintendoPads(nullptr, "B", "A", "Start", "L", nullptr, "R", "Select");
    ConsoleControls& nes = at(ConsoleSystem::Nes);
    nes = nintendoPads(nullptr, "B", "A", "Start", nullptr, nullptr, nullptr, "Select");
    nes.realPorts = 2;
    nes.ports = {{{Device::Pad}}, {{Device::Pad, Device::None, Device::Zapper}}};
    ConsoleControls& snes = at(ConsoleSystem::Snes);
    snes = nintendoPads("Y", "B", "A", "Start", "L", "X", "R", "Select");
    snes.realPorts = 2;
    snes.ports = {{{Device::Pad}}, {{Device::Pad, Device::None, Device::SuperScope}}};

    // The PC Engine: one port, for a pad or the multitap.
    for (ConsoleSystem s : {ConsoleSystem::PcEngine, ConsoleSystem::PcEngineCd}) {
        ConsoleControls& pce = at(s);
        pce = nintendoPads(nullptr, "II", "I", "Run", nullptr, nullptr, nullptr, "Select");
        pce.realPorts = 1;
        pce.ports = {{{Device::Multitap, Device::Pad}}};
    }

    // The WonderSwan: the X cross (the pad's cross) and the Y cross on the pad's buttons, as
    // they sit (turned with the picture in a vertical game).
    for (ConsoleSystem s : {ConsoleSystem::WonderSwan, ConsoleSystem::WonderSwanColor}) {
        ConsoleControls& ws = at(s);
        ws.buttons = {N_("X1 (arriba)"), N_("X3 (abajo)"), N_("X4 (izquierda)"), N_("X2 (derecha)"), "Y3", "B", "A", "Start",
                      "Y4", "Y1", "Y2", nullptr};
        ws.note = N_("En un juego vertical la cruz Y va en la cruceta y la X en los botones, girada con la imagen.");
    }

    ConsoleControls& a2600 = at(ConsoleSystem::Atari2600);
    a2600 = nintendoPads(nullptr, N_("Botón (otra tecla)"), N_("Botón"), N_("Reset (en la consola)"),
                         N_("Dificultad izquierda (en la consola)"), N_("Color / blanco y negro (en la consola)"),
                         N_("Dificultad derecha (en la consola)"), N_("Select (en la consola)"));
    a2600.realPorts = 2;
    a2600.ports = {{{}, N_("Joystick")}, {{}, N_("Joystick")}};
    ConsoleControls& a7800 = at(ConsoleSystem::Atari7800);
    a7800 = nintendoPads(nullptr, N_("Botón izquierdo"), N_("Botón derecho"), N_("Reset (en la consola)"),
                         N_("Dificultad izquierda (en la consola)"), N_("Pause (en la consola)"),
                         N_("Dificultad derecha (en la consola)"), N_("Select (en la consola)"));
    a7800.realPorts = 2;
    a7800.ports = {{{}, N_("Joystick ProLine")}, {{}, N_("Joystick ProLine")}};
    ConsoleControls& a5200 = at(ConsoleSystem::Atari5200);
    a5200 = nintendoPads("1", N_("Botones de disparo de abajo"), N_("Botones de disparo de arriba"), "Start", "*", "2", "#",
                         "Pause");
    a5200.realPorts = 4;
    a5200.ports = {{{}, N_("Mando de 5200 (stick analógico y teclado)")}, {{}, N_("Mando de 5200 (stick analógico y teclado)")}};
    a5200.note = N_("La primera 5200 tenía cuatro puertos; plumemu enchufa mandos en los dos primeros.");
    at(ConsoleSystem::Lynx) = nintendoPads(nullptr, "B", "A", "Pause", "Option 1", nullptr, "Option 2", nullptr);

    ConsoleControls& neo = at(ConsoleSystem::NeoGeo);
    neo = nintendoPads("C", "A", "B", "Start", nullptr, "D", N_("Test (botón de la placa, solo MVS)"), N_("Select (moneda en una MVS)"));
    neo.realPorts = 2;
    neo.ports = {{{}, N_("Joystick de Neo Geo")}, {{}, N_("Joystick de Neo Geo")}};
    for (ConsoleSystem s : {ConsoleSystem::NeoGeoPocket, ConsoleSystem::NeoGeoPocketColor})
        at(s) = nintendoPads(nullptr, "B", "A", "Option", nullptr, nullptr, nullptr, nullptr);

    ConsoleControls& coleco = at(ConsoleSystem::ColecoVision);
    coleco = nintendoPads("3", N_("Botón derecho"), N_("Botón izquierdo"), "1", "*", "4", "#", "2");
    coleco.realPorts = 2;
    coleco.ports = {{{}, N_("Mando con teclado numérico")}, {{}, N_("Mando con teclado numérico")}};
    coleco.note = N_("Las teclas del teclado numérico que más usan los juegos: 1, 2, 3, 4, * y #.");

    for (ConsoleSystem s : {ConsoleSystem::Msx, ConsoleSystem::Msx2}) {
        ConsoleControls& msx = at(s);
        msx = nintendoPads(N_("Tecla N"), N_("Gatillo B (y tecla M)"), N_("Gatillo A (y espacio)"), N_("Tecla F1"),
                           N_("Tecla F2"), N_("Tecla Return"), N_("Tecla F3"), N_("Tecla Esc"));
        msx.realPorts = 2;
        msx.ports = {{{}, N_("Joystick")}, {{}, N_("Joystick")}};
        msx.note = N_("Las teclas son del teclado del MSX, las que más usan los juegos (con el mando 1).");
    }

    ConsoleControls& vb = at(ConsoleSystem::VirtualBoy);
    vb = nintendoPads(nullptr, "B", "A", "Start", "L", nullptr, "R", "Select");
    vb.note = N_("La cruceta es la izquierda del mando de Virtual Boy; la derecha va en la cruceta del mando 2.");

    ConsoleControls& vectrex = at(ConsoleSystem::Vectrex);
    vectrex = nintendoPads("1", "3", "4", nullptr, nullptr, "2", nullptr, nullptr);
    vectrex.realPorts = 2;
    vectrex.ports = {{{}, N_("Mando de Vectrex (stick y cuatro botones)")}, {{}, N_("Mando de Vectrex (stick y cuatro botones)")}};
    vectrex.note = N_("Los cuatro botones del mando de Vectrex van en fila: 1, 2, 3 y 4 en Y, X, B y A.");
    return all;
}

#undef CROSS

}  // namespace

const char* deviceIni(Device d) { return d < Device::Count ? kIni[static_cast<int>(d)] : ""; }

bool deviceFromIni(const std::string& word, Device* out) {
    if (word == "0") {
        *out = Device::None;
        return true;
    }
    for (int i = 0; i < kDeviceCount; ++i)
        if (word == kIni[i]) {
            *out = static_cast<Device>(i);
            return true;
        }
    return false;
}

const char* deviceName(Device d) { return d < Device::Count ? kNames[static_cast<int>(d)] : ""; }

const char* deviceTip(Device d, ConsoleSystem s) {
    switch (d) {
        case Device::None: return familyOf(s) == Family::Sega ? kNoPadTip : kNintendoNoPadTip;
        case Device::Pad: return familyOf(s) == Family::PcEngine ? kOnePadTip : nullptr;
        case Device::Menacer:
        case Device::Justifier: return kLightGunTip;
        case Device::LightPhaser: return kPhaserTip;
        case Device::Paddle: return kPaddleTip;
        case Device::Zapper: return kZapperTip;
        case Device::SuperScope: return kSuperScopeTip;
        case Device::Multitap: return kMultitapTip;
        default: return nullptr;
    }
}

plumsg::PadType segaPadType(Device d) {
    switch (d) {
        case Device::Pad3: return plumsg::PadType::ThreeButton;
        case Device::None: return plumsg::PadType::None;
        case Device::Menacer: return plumsg::PadType::Menacer;
        case Device::Justifier: return plumsg::PadType::Justifier;
        case Device::LightPhaser: return plumsg::PadType::LightPhaser;
        case Device::Paddle: return plumsg::PadType::Paddle;
        default: return plumsg::PadType::SixButton;
    }
}

plumnin::PadType nintendoPadType(Device d) {
    switch (d) {
        case Device::None: return plumnin::PadType::None;
        case Device::Zapper: return plumnin::PadType::Zapper;
        case Device::SuperScope: return plumnin::PadType::SuperScope;
        default: return plumnin::PadType::Pad;
    }
}

const ConsoleControls& consoleControls(ConsoleSystem s) {
    static const std::array<ConsoleControls, kSystemCount> kAll = makeControls();
    const size_t i = static_cast<size_t>(s);
    return kAll[i < kAll.size() ? i : 0];
}

bool hasPortChoices(ConsoleSystem s) {
    for (const PortInfo& p : consoleControls(s).ports)
        if (p.choices.size() > 1) return true;
    return false;
}

AllPorts defaultPorts() {
    AllPorts all{};
    for (int s = 0; s < kSystemCount; ++s) {
        const ConsoleControls& c = consoleControls(static_cast<ConsoleSystem>(s));
        for (size_t port = 0; port < 2; ++port)
            all[static_cast<size_t>(s)][port] =
                port < c.ports.size() && !c.ports[port].choices.empty() ? c.ports[port].choices[0] : Device::Pad;
    }
    return all;
}

bool portTakes(ConsoleSystem s, int port, Device d) {
    const ConsoleControls& c = consoleControls(s);
    if (port < 0 || static_cast<size_t>(port) >= c.ports.size()) return false;
    for (Device k : c.ports[static_cast<size_t>(port)].choices)
        if (k == d) return true;
    return false;
}

}  // namespace plumemu
