#include "screenscraper.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

#include "../../../nintendo/src/core/console.h"
#include "../../../pcengine/src/core/game_file.h"
#include "../../../wonderswan/src/core/game_file.h"
#include "../../../atari/src/core/game_file.h"
#include "../../../ngpocket/src/core/game_file.h"
#include "../../../coleco/src/core/game_file.h"
#include "../../../msx/src/core/game_file.h"
#include "../../../virtualboy/src/core/game_file.h"
#include "../../../vectrex/src/core/game_file.h"
#include "../../../sega/src/core/cartridge.h"
#include "../core/system.h"
#include "miniz.h"
#include "core/app_info.h"
#include "core/i18n.h"
#include "render/gl.h"
#include "frontend/game_info_data.h"
#include "frontend/http.h"
#include "library.h"
#include "frontend/library_names.h"

// The developer account plumemu is built with: ScreenScraper gives one to each program
// that asks for it, and the installer's build passes it in (a secret of the repository).
#ifndef PLUMEMU_SS_DEVID
#define PLUMEMU_SS_DEVID ""
#endif
#ifndef PLUMEMU_SS_DEVPASSWORD
#define PLUMEMU_SS_DEVPASSWORD ""
#endif

namespace plumemu {

namespace fs = std::filesystem;

namespace {

constexpr long long kRequestGapMs = 1200;  // between two API requests
constexpr int kBusyRetries = 3;

long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool readAll(const fs::path& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !out.empty();
}

bool writeAll(const fs::path& path, const void* data, size_t size) {
    std::ofstream f(path, std::ios::binary);
    f.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    return static_cast<bool>(f);
}

bool isImage(const std::vector<uint8_t>& d) {
    return (d.size() > 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') ||
           (d.size() > 3 && d[0] == 0xFF && d[1] == 0xD8);
}

// What ScreenScraper sends instead of a file it does not have: a few words of text.
bool isFile(const std::vector<uint8_t>& d, bool image) { return image ? isImage(d) : d.size() > 4096; }

bool isDisc(const std::string& path) {
    std::string ext = fs::u8path(path).extension().u8string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".cue" || ext == ".chd" || ext == ".iso";
}

std::string answerError(const SsAnswer& a) {
    switch (a.result) {
        case SsAnswer::Ok: return {};
        case SsAnswer::NotFound: return tr("ScreenScraper no conoce este juego. Búscalo por su nombre.");
        case SsAnswer::Offline: return tr("No se pudo conectar con ScreenScraper. ¿Hay conexión a internet?");
        case SsAnswer::Login: {
            // The server says which account it is ("identifiants developpeur" or the user's).
            std::string low = a.message;
            for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (low.find("developpeur") != std::string::npos || low.find("développeur") != std::string::npos ||
                low.find("developer") != std::string::npos)
                return trf("ScreenScraper no acepta la cuenta de desarrollador de plumemu (%s).", a.message.c_str());
            return a.message.empty()
                       ? std::string(tr("ScreenScraper no acepta la cuenta: revisa tu usuario y tu contraseña en Scraping > Cuenta de ScreenScraper..."))
                       : trf("ScreenScraper no acepta la cuenta (%s): revisa tu usuario y tu contraseña en Scraping > Cuenta de ScreenScraper...",
                             a.message.c_str());
        }
        case SsAnswer::Busy:
            return tr("ScreenScraper está muy ocupado ahora mismo. Con una cuenta (es gratis) se puede usar igual; si no, "
                      "prueba dentro de un rato.");
        case SsAnswer::Quota:
            // The server's own words say which quota (the day's requests, or the failed ones).
            return a.message.empty() ? std::string(tr("Se han acabado las peticiones de hoy de tu cuenta de ScreenScraper."))
                                     : trf("ScreenScraper dice que se ha llegado a un límite de hoy: %s", a.message.c_str());
        case SsAnswer::Closed: return tr("La API de ScreenScraper está cerrada por ahora. Prueba más tarde.");
        case SsAnswer::Error: break;
    }
    return a.message.empty() ? std::string(tr("ScreenScraper respondió con un error."))
                             : trf("ScreenScraper respondió con un error: %s", a.message.c_str());
}

// The answers that stop a round of downloads: asking again would fail the same way.
bool stopsRound(SsAnswer::Result r) {
    return r == SsAnswer::Offline || r == SsAnswer::Login || r == SsAnswer::Quota || r == SsAnswer::Closed;
}

}  // namespace

ScreenScraper::ScreenScraper() : credentials_(builtIn()), worker_([this] { work(); }) {}

ScreenScraper::~ScreenScraper() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        tasks_.clear();
    }
    wake_.notify_all();
    worker_.join();
}

// Without the spaces and line breaks a pasted account (or secret) may carry.
static std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

SsCredentials ScreenScraper::builtIn() {
    SsCredentials c;
    c.devId = trimmed(PLUMEMU_SS_DEVID);
    c.devPassword = trimmed(PLUMEMU_SS_DEVPASSWORD);
    c.softName = "plumemu";
    return c;
}

void ScreenScraper::setCredentials(const SsCredentials& c) {
    std::lock_guard<std::mutex> lock(mutex_);
    credentials_ = c;
    for (std::string* f : {&credentials_.devId, &credentials_.devPassword, &credentials_.user, &credentials_.password})
        *f = trimmed(*f);
}

SsCredentials ScreenScraper::credentials() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return credentials_;
}

void ScreenScraper::setKinds(std::vector<std::string> kinds) {
    std::lock_guard<std::mutex> lock(mutex_);
    kinds_ = std::move(kinds);
}

std::vector<std::string> ScreenScraper::chosenKinds(const std::vector<std::string>& asked) const {
    if (!asked.empty()) return asked;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!kinds_.empty()) return kinds_;
    std::vector<std::string> out;
    for (const SsKind& k : ssKinds())
        if (k.byDefault) out.push_back(k.id);
    return out;
}

std::vector<std::string> ScreenScraper::missingKinds(const Rom& rom, bool* known) const {
    const std::string dir = gameFolder(rom);
    std::vector<std::string> out;
    SsGame game;
    std::vector<uint8_t> data;
    *known = false;
    if (readAll(fs::u8path(dir + "ficha.json"), data)) {
        SsAnswer a = parseSsAnswer(200, std::string(data.begin(), data.end()));
        if (!a.games.empty()) {
            *known = true;
            game = std::move(a.games[0]);
        }
    }
    const std::vector<std::string> regions = ssRegions(rom.tags);
    std::error_code ec;
    for (const std::string& id : chosenKinds({})) {
        const SsKind* k = ssKind(id);
        if (!k) continue;
        bool have = false;
        for (const char* ext : {".png", ".jpg", ".mp4", ".pdf"}) have = have || fs::is_regular_file(fs::u8path(dir + id + ext), ec);
        // What ScreenScraper does not have of a known game is not missing.
        if (!have && (!*known || ssPickMedia(game, *k, regions))) out.push_back(id);
    }
    return out;
}

std::string ScreenScraper::consoleIcon(ConsoleSystem s) const {
    if (folder_.empty()) return {};
    return folder_ + "_consolas" + static_cast<char>(fs::path::preferred_separator) + systemKey(s) + ".png";
}

std::string ScreenScraper::consolePhoto(ConsoleSystem s) const {
    if (folder_.empty()) return {};
    return folder_ + "_consolas_foto" + static_cast<char>(fs::path::preferred_separator) + systemKey(s) + ".png";
}

std::string ScreenScraper::padPicture(ConsoleSystem s) const {
    if (folder_.empty()) return {};
    return folder_ + "_mandos" + static_cast<char>(fs::path::preferred_separator) + systemKey(s) + ".png";
}

void ScreenScraper::queuePadPictures(std::vector<ConsoleSystem> systems) {
    if (padPicturesAsked_) return;
    std::error_code ec;
    systems.erase(std::remove_if(systems.begin(), systems.end(),
                                 [&](ConsoleSystem s) {
                                     const std::string file = padPicture(s);
                                     return file.empty() || screenScraperSystem(static_cast<int>(s)) == 0 ||
                                            fs::is_regular_file(fs::u8path(file), ec);
                                 }),
                  systems.end());
    if (!credentials().usable()) return;
    padPicturesAsked_ = true;  // what ScreenScraper does not have is asked for again next run
    if (systems.empty()) return;
    Task t;
    t.kind = Task::Pads;
    t.systems = std::move(systems);
    queue(std::move(t), false);
}

void ScreenScraper::queueConsoleIcons(std::vector<ConsoleSystem> systems) {
    std::sort(systems.begin(), systems.end());
    systems.erase(std::unique(systems.begin(), systems.end()), systems.end());
    std::error_code ec;
    systems.erase(std::remove_if(systems.begin(), systems.end(),
                                 [&](ConsoleSystem s) {
                                     const std::string file = consoleIcon(s), photo = consolePhoto(s);
                                     return file.empty() || screenScraperSystem(static_cast<int>(s)) == 0 ||
                                            (fs::exists(fs::u8path(file), ec) && fs::exists(fs::u8path(photo), ec));
                                 }),
                  systems.end());
    if (systems.empty() || !credentials().usable()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const Task& t : tasks_)
            if (t.kind == Task::Consoles) return;  // one at a time is enough: it asks for those still missing
    }
    Task t;
    t.kind = Task::Consoles;
    t.systems = std::move(systems);
    queue(std::move(t), false);
}

int ScreenScraper::fetchConsoleIcons(const std::vector<ConsoleSystem>& systems, bool pads) {
    std::string body;
    int status = 0;
    const SsAnswer a = ask("systemesListe.php", "", &body, &status);
    if (a.result != SsAnswer::Ok && a.result != SsAnswer::NotFound) return 0;  // no game in it: NotFound
    const auto list = parseSsSystems(status, body);
    const SsCredentials c = credentials();
    const std::vector<std::string> regions = {"wor", "eu", "us", "jp", "ss"};
    std::error_code ec;
    int got = 0;
    for (const ConsoleSystem s : systems) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stop_) return got;
        }
        const int id = screenScraperSystem(static_cast<int>(s));
        const auto it = std::find_if(list.begin(), list.end(), [id](const auto& e) { return e.first == id; });
        if (it == list.end()) continue;
        if (!pads) {
            // The photo for the start screen's cards, or an empty file to say there is none.
            const fs::path photo = fs::u8path(consolePhoto(s));
            if (!fs::exists(photo, ec)) {
                const SsMedia* p = nullptr;
                for (const char* type : {"photo", "illustration", "BoitierConsole3D"})
                    if (!p) p = ssPickSystemMedia(it->second, type, regions);
                std::vector<uint8_t> file;
                if (!p || httpRequest(ssWithCredentials(p->url, c), {}, "plumemu", file) != 200 || !isImage(file)) file.clear();
                fs::create_directories(photo.parent_path(), ec);
                if (writeAll(photo, file.data(), file.size()) && !file.empty()) ++got;
            }
            if (fs::is_regular_file(fs::u8path(consoleIcon(s)), ec)) continue;
        }
        const SsMedia* m = pads ? ssPickSystemMedia(it->second, "controller", regions) : ssPickSystemIcon(it->second, regions);
        if (!m) continue;
        std::vector<uint8_t> file;
        if (httpRequest(ssWithCredentials(m->url, c), {}, "plumemu", file) != 200 || !isImage(file)) continue;
        const fs::path to = fs::u8path(pads ? padPicture(s) : consoleIcon(s));
        fs::create_directories(to.parent_path(), ec);
        if (writeAll(to, file.data(), file.size())) ++got;
    }
    return got;
}

std::string ScreenScraper::gameFolder(const Rom& rom) const {
    return ssGameFolder(folder_, static_cast<int>(rom.system), rom.stem);
}

void ScreenScraper::queue(Task task, bool first) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (first) tasks_.push_front(std::move(task));
        else tasks_.push_back(std::move(task));
    }
    wake_.notify_one();
}

void ScreenScraper::post(Reply reply) {
    std::lock_guard<std::mutex> lock(mutex_);
    replies_.push_back(std::move(reply));
}

void ScreenScraper::setProgress(const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    progress_ = text;
}

void ScreenScraper::show(const Rom& rom) {
    if (rom.path == sheet_.path) return;
    clearTextures();
    sheet_ = Sheet();
    sheet_.path = rom.path;
    sheet_.busy = true;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        shown_ = rom.path;
        shownSerial_ = serial_ + 1;
    }
    Task t;
    t.kind = Task::Show;
    t.serial = ++serial_;
    t.rom = rom;
    queue(std::move(t), true);
}

void ScreenScraper::download(const Rom& rom, int gameId, std::vector<std::string> kinds) {
    if (rom.path != sheet_.path) show(rom);
    sheet_.busy = true;
    sheet_.status.clear();
    Task t;
    t.kind = Task::Download;
    t.serial = serial_;
    t.rom = rom;
    t.gameId = gameId;
    t.kinds = std::move(kinds);
    t.overwrite = overwrite_;
    // After the Show already queued, ahead of a round of downloads.
    std::unique_lock<std::mutex> lock(mutex_);
    auto at = tasks_.begin();
    while (at != tasks_.end() && at->kind == Task::Show) ++at;
    tasks_.insert(at, std::move(t));
    wake_.notify_one();
    lock.unlock();
    queueConsoleIcons({rom.system});
}

void ScreenScraper::search(const std::string& text, ConsoleSystem s) {
    search_.busy = true;
    search_.status.clear();
    search_.results.clear();
    Task t;
    t.kind = Task::Search;
    t.serial = ++searchSerial_;
    t.text = text;
    t.system = s;
    queue(std::move(t), true);
}

void ScreenScraper::preview(const SsGame& game, const std::vector<std::string>& regions) {
    const SsMedia* m = nullptr;
    for (const char* id : {"portada", "portada-completa", "caja-3d", "titulo", "captura"})
        if ((m = ssPickMedia(game, *ssKind(id), regions))) break;
    search_.previewId = game.id;
    if (search_.preview) {
        gl::DeleteTextures(1, &search_.preview);
        search_.preview = 0;
    }
    if (!m) return;
    search_.previewBusy = true;
    Task t;
    t.kind = Task::Preview;
    t.serial = searchSerial_;
    t.gameId = game.id;
    t.url = m->url;
    queue(std::move(t), true);
}

void ScreenScraper::close() {
    ++serial_;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        shown_.clear();
    }
    ++searchSerial_;
    clearTextures();
    sheet_ = Sheet();
    search_ = Search();
}

void ScreenScraper::downloadAll(const std::vector<Rom>& roms, bool overwrite) {
    // Only what is missing: a game that has all of it is left alone.
    std::vector<Task> add;
    for (const Rom& r : roms) {
        bool known = false;
        if (!overwrite && missingKinds(r, &known).empty()) continue;
        Task t;
        t.kind = Task::Batch;
        t.rom = r;
        t.overwrite = overwrite;
        add.push_back(std::move(t));
    }
    // The consoles' icons too, for the library's tabs (ahead of the games, after anything already queued).
    {
        std::vector<ConsoleSystem> systems;
        for (const Rom& r : roms) systems.push_back(r.system);
        queueConsoleIcons(std::move(systems));
    }
    std::lock_guard<std::mutex> lock(mutex_);
    batchError_.clear();
    batchDone_ = batchMissed_ = 0;
    const int added = static_cast<int>(add.size());
    for (Task& t : add) tasks_.push_back(std::move(t));
    batchLeft_ += added;
    batchTotal_ = batchLeft_;
    wake_.notify_one();
}

void ScreenScraper::cancelAll() {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto end = std::remove_if(tasks_.begin(), tasks_.end(), [](const Task& t) { return t.kind == Task::Batch; });
    batchLeft_ -= static_cast<int>(std::distance(end, tasks_.end()));
    tasks_.erase(end, tasks_.end());
}

int ScreenScraper::batchLeft() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return batchLeft_;
}

std::string ScreenScraper::batchStatus() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!batchError_.empty()) return batchError_;
    if (batchLeft_ > 0) return trf("ScreenScraper: %d de %d juegos...", batchTotal_ - batchLeft_ + 1, batchTotal_);
    if (batchDone_ == 0 && batchMissed_ == 0) return {};
    std::string s = trf(batchDone_ == 1 ? N_("ScreenScraper: %d juego descargado") : N_("ScreenScraper: %d juegos descargados"),
                        batchDone_);
    if (batchMissed_) s += trf(", %d sin encontrar", batchMissed_);
    return s;
}

bool ScreenScraper::batchFailed() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return !batchError_.empty();
}

void ScreenScraper::check() {
    if (checking_) return;
    checking_ = true;
    checkStatus_ = tr("Probando...");
    Task t;
    t.kind = Task::Check;
    queue(std::move(t), true);
}

bool ScreenScraper::takeForLibrary(ForLibrary& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (forLibrary_.empty()) return false;
    out = std::move(forLibrary_.front());
    forLibrary_.pop_front();
    return true;
}

void ScreenScraper::update() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (sheet_.busy) sheet_.progress = progress_;
    }
    for (;;) {
        Reply r;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (replies_.empty()) return;
            r = std::move(replies_.front());
            replies_.pop_front();
        }
        if (r.kind == Task::Check) {
            checking_ = false;
            checkOk_ = r.ok;
            checkStatus_ = r.status;
            continue;
        }
        if (r.kind == Task::Consoles) {
            if (r.ok) ++consoleIconsSerial_;
            continue;
        }
        if (r.kind == Task::Pads) {
            if (r.ok) ++padPicturesSerial_;
            continue;
        }
        if (r.kind == Task::Search) {
            if (r.serial != searchSerial_) continue;
            search_.busy = false;
            search_.status = r.status;
            search_.results = std::move(r.results);
            continue;
        }
        if (r.kind == Task::Preview) {
            if (r.serial != searchSerial_ || r.previewId != search_.previewId) continue;
            search_.previewBusy = false;
            if (!r.images.empty()) {
                search_.preview = Library::uploadTexture(search_.preview, r.images[0].pixels, r.images[0].width, r.images[0].height);
                search_.width = r.images[0].width;
                search_.height = r.images[0].height;
            }
            continue;
        }
        if (r.serial != serial_ || r.path != sheet_.path) continue;
        // A download's reply comes with the folder read again, like a Show's.
        clearTextures();
        sheet_.busy = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const Task& t : tasks_)
                if (t.serial == serial_ && (t.kind == Task::Show || t.kind == Task::Download)) sheet_.busy = true;
        }
        if (r.kind == Task::Download || !r.status.empty()) sheet_.status = r.status;
        sheet_.known = r.known;
        sheet_.game = std::move(r.game);
        sheet_.media.clear();
        for (Image& im : r.images) {
            Medium m;
            m.kind = im.kind;
            m.file = im.file;
            if (!im.pixels.empty()) {
                m.texture = Library::uploadTexture(0, im.pixels, im.width, im.height);
                m.width = im.width;
                m.height = im.height;
            }
            sheet_.media.push_back(std::move(m));
        }
    }
}

void ScreenScraper::clearTextures() {
    for (Medium& m : sheet_.media)
        if (m.texture) {
            gl::DeleteTextures(1, &m.texture);
            m.texture = 0;
        }
    if (search_.preview) {
        gl::DeleteTextures(1, &search_.preview);
        search_.preview = 0;
    }
}

void ScreenScraper::readFolder(const Rom& rom, Reply& reply) const {
    const std::string dir = gameFolder(rom);
    if (dir.empty()) return;
    std::vector<uint8_t> data;
    if (readAll(fs::u8path(dir + "ficha.json"), data)) {
        SsAnswer a = parseSsAnswer(200, std::string(data.begin(), data.end()));
        if (!a.games.empty()) {
            reply.known = true;
            reply.game = std::move(a.games[0]);
        }
    }
    std::error_code ec;
    for (const SsKind& k : ssKinds()) {
        for (const char* ext : {".png", ".jpg", ".mp4", ".pdf"}) {
            const fs::path p = fs::u8path(dir + k.id + ext);
            if (!fs::is_regular_file(p, ec)) continue;
            Image im;
            im.kind = k.id;
            im.file = p.u8string();
            if (k.image && readAll(p, data) && !Library::decodeImage(data, im.pixels, &im.width, &im.height)) im.pixels.clear();
            reply.images.push_back(std::move(im));
            break;
        }
    }
}

SsAnswer ScreenScraper::ask(const std::string& endpoint, const std::string& params, std::string* raw, int* httpStatus) {
    SsAnswer a;
    for (int attempt = 0; attempt <= kBusyRetries; ++attempt) {
        SsCredentials c;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            c = credentials_;
            // One request at a time, and not too often.
            const long long wait = lastRequest_ + kRequestGapMs * (attempt ? 4 : 1) - nowMs();
            if (wait > 0 && wake_.wait_for(lock, std::chrono::milliseconds(wait), [this] { return stop_; })) {
                a.result = SsAnswer::Error;
                return a;
            }
        }
        if (!c.usable()) {
            a.result = SsAnswer::Error;
            a.message.clear();
            return a;
        }
        std::vector<uint8_t> body;
        std::string url = ssUrl(c, endpoint, params);
        // For the tests: another server that answers like ScreenScraper's.
        if (const char* api = std::getenv("PLUMEMU_SS_API"); api && *api) url = api + url.substr(url.find("/api2/") + 6);
        const int status = httpRequest(url, {}, "plumemu", body);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            lastRequest_ = nowMs();
        }
        a = parseSsAnswer(status, std::string(body.begin(), body.end()));
        if (raw) raw->assign(body.begin(), body.end());
        if (httpStatus) *httpStatus = status;
        if (a.result != SsAnswer::Busy) break;
    }
    return a;
}

bool ScreenScraper::fetchGame(const Task& task, std::string* error, bool batch) {
    const Rom& rom = task.rom;
    if (!credentials().usable()) {
        *error = trf("Esta compilación de %s no trae la cuenta de desarrollador de ScreenScraper.", appInfo().name);
        return false;
    }
    const int system = static_cast<int>(rom.system);
    SsAnswer a;
    // Only what is missing: of a game already known, straight from its ficha.json, without
    // asking ScreenScraper about it again.
    std::vector<std::string> kinds = chosenKinds(task.kinds);
    if (!task.overwrite && task.kinds.empty()) {
        bool known = false;
        kinds = missingKinds(rom, &known);
        if (known) {
            std::vector<uint8_t> old;
            if (readAll(fs::u8path(gameFolder(rom) + "ficha.json"), old)) {
                SsAnswer before = parseSsAnswer(200, std::string(old.begin(), old.end()));
                if (!before.games.empty() && (!task.gameId || before.games[0].id == task.gameId)) a = std::move(before);
                else kinds = chosenKinds({});  // another game: all of it
            }
        }
    }
    if (a.result == SsAnswer::Ok && !a.games.empty()) {
        // Known already.
    } else if (task.gameId) {
        setProgress(tr("Pidiendo los datos del juego..."));
        a = ask("jeuInfos.php", "systemeid=" + std::to_string(screenScraperSystem(system)) + "&gameid=" + std::to_string(task.gameId));
    } else {
        // By the ROM: its CRC32 and size (a disc only by its name: its tracks are too big to read).
        setProgress(tr("Identificando el juego..."));
        const bool disc = isDisc(rom.path);
        unsigned crc = 0;
        unsigned long long size = 0;
        std::error_code ec;
        if (familyOf(rom.path) == Family::PcEngine) {
            std::vector<uint8_t> data;
            if (plumpce::readGameFile(rom.path, data, nullptr)) {
                if (data.size() % 0x2000 == 512) data.erase(data.begin(), data.begin() + 512);  // a copier's header
                crc = static_cast<unsigned>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
                size = data.size();
            }
        } else if (isNeoGeoPocketGame(rom.path)) {
            std::vector<uint8_t> data;
            if (plumngp::readGameFile(rom.path, data, nullptr)) {
                crc = static_cast<unsigned>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
                size = data.size();
            }
        } else if (familyOf(rom.path) == Family::VirtualBoy || familyOf(rom.path) == Family::Vectrex) {
            std::vector<uint8_t> data;
            if (familyOf(rom.path) == Family::VirtualBoy ? plumvb::readGameFile(rom.path, data, nullptr)
                                                         : plumvec::readGameFile(rom.path, data, nullptr)) {
                crc = static_cast<unsigned>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
                size = data.size();
            }
        } else if (familyOf(rom.path) == Family::Coleco || familyOf(rom.path) == Family::Msx) {
            std::vector<uint8_t> data;
            if (familyOf(rom.path) == Family::Coleco ? plumcv::readGameFile(rom.path, data, nullptr)
                                                     : plummsx::readGameFile(rom.path, data, nullptr)) {
                crc = static_cast<unsigned>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
                size = data.size();
            }
        } else if (familyOf(rom.path) == Family::NeoGeo) {
            // An arcade set: ScreenScraper knows it by its zip's name (mslug.zip), as MAME's.
            size = fs::file_size(fs::u8path(rom.path), ec);
            if (ec) size = 0;
        } else if (familyOf(rom.path) == Family::WonderSwan || familyOf(rom.path) == Family::Atari) {
            std::vector<uint8_t> data;
            if (familyOf(rom.path) == Family::WonderSwan ? plumws::readGameFile(rom.path, data, nullptr)
                                                         : plumatari::readGameFile(rom.path, data, nullptr)) {
                crc = static_cast<unsigned>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
                size = data.size();
            }
        } else if (familyOf(rom.path) == Family::Nintendo) {
            std::vector<uint8_t> data;
            if (plumnin::readRomFile(rom.path, data, nullptr, nullptr)) {
                crc = static_cast<unsigned>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
                size = data.size();
            }
        } else if (!disc) {
            plumsg::Cartridge cart;
            if (cart.loadFile(rom.path, nullptr)) {
                crc = cart.crc32();
                size = cart.romSize();
            }
        } else {
            size = fs::file_size(fs::u8path(rom.path), ec);
            if (ec) size = 0;
        }
        a = ask("jeuInfos.php", ssRomParams(system, fs::u8path(rom.path).filename().u8string(), size, crc, disc));
        // Not known by its ROM: by its name, if a game is called just that.
        if (a.result == SsAnswer::NotFound) {
            SsAnswer s = ask("jeuRecherche.php", "systemeid=" + std::to_string(screenScraperSystem(system)) +
                                                     "&recherche=" + urlEncode(rom.title));
            const std::vector<std::string> regions = ssRegions(rom.tags);
            for (SsGame& g : s.games)
                if (wikiTitleDistance(rom.title, g.name(regions)) == 0) {
                    a = SsAnswer();
                    a.result = SsAnswer::Ok;
                    a.games.push_back(std::move(g));
                    break;
                }
            if (s.result != SsAnswer::Ok && s.result != SsAnswer::NotFound) a = s;
        }
    }
    if (a.result != SsAnswer::Ok || a.games.empty()) {
        *error = answerError(a);
        if (batch && stopsRound(a.result)) {
            std::lock_guard<std::mutex> lock(mutex_);
            batchError_ = *error;
        }
        return false;
    }
    SsGame game = std::move(a.games[0]);
    const std::string dir = gameFolder(rom);
    std::error_code ec;
    fs::create_directories(fs::u8path(dir), ec);
    // Another game than before: its old media go.
    {
        std::vector<uint8_t> old;
        if (readAll(fs::u8path(dir + "ficha.json"), old)) {
            const SsAnswer before = parseSsAnswer(200, std::string(old.begin(), old.end()));
            if (!before.games.empty() && before.games[0].id != game.id)
                for (const SsKind& k : ssKinds())
                    for (const char* ext : {".png", ".jpg", ".mp4", ".pdf"}) fs::remove(fs::u8path(dir + k.id + ext), ec);
        }
    }
    const std::string json = ssGameJson(game);
    if (!writeAll(fs::u8path(dir + "ficha.json"), json.data(), json.size())) {
        *error = trf("No se pudo guardar en %s", dir.c_str());
        return false;
    }
    const std::vector<std::string> regions = ssRegions(rom.tags);
    const SsCredentials c = credentials();
    ForLibrary lib;
    lib.path = rom.path;
    lib.replace = !batch;
    std::vector<uint8_t> front;
    int got = 0;
    for (const std::string& id : kinds) {
        const SsKind* k = ssKind(id);
        if (!k) continue;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stop_) return false;
        }
        const SsMedia* m = ssPickMedia(game, *k, regions);
        if (!m) continue;
        setProgress(trf("Descargando: %s...", tr(k->label)));
        std::vector<uint8_t> body;
        const int status = httpRequest(ssWithCredentials(m->url, c), {}, "plumemu", body);
        if (status == 0) {
            *error = answerError(parseSsAnswer(0, {}));
            return false;
        }
        if (status != 200 || !isFile(body, k->image)) continue;
        // A video is an MP4: a truncated or error body is not kept as one.
        if (id == "video" && std::memcmp(body.data() + 4, "ftyp", 4) != 0) continue;
        std::string ext = k->image ? (body[0] == 0x89 ? ".png" : ".jpg") : "." + (m->format.empty() ? std::string("mp4") : m->format);
        for (const char* e : {".png", ".jpg", ".mp4", ".pdf"}) fs::remove(fs::u8path(dir + k->id + e), ec);
        if (!writeAll(fs::u8path(dir + k->id + ext), body.data(), body.size())) continue;
        ++got;
        if (id == "portada-completa") lib.cover = body;
        else if (id == "portada") front = body;
        else if (id == "etiqueta") lib.label = std::move(body);
    }
    // The whole sleeve is the cover the 3D boxes want; the front alone otherwise.
    if (lib.cover.empty()) lib.cover = std::move(front);
    if (!lib.cover.empty() || !lib.label.empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        forLibrary_.push_back(std::move(lib));
    }
    const std::string name = game.name(regions);
    *error = got ? trf(got == 1 ? N_("«%s»: %d archivo descargado.") : N_("«%s»: %d archivos descargados."), name.c_str(), got)
                 : trf("«%s»: ScreenScraper no tiene imágenes de este juego.", name.c_str());
    return true;
}

void ScreenScraper::work() {
    for (;;) {
        Task task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return stop_ || !tasks_.empty(); });
            if (stop_) return;
            task = std::move(tasks_.front());
            tasks_.pop_front();
        }
        Reply r;
        r.kind = task.kind;
        r.serial = task.serial;
        r.path = task.rom.path;
        switch (task.kind) {
            case Task::Show: readFolder(task.rom, r); break;
            case Task::Download: {
                std::string message;
                fetchGame(task, &message, false);
                r.status = message;
                readFolder(task.rom, r);
                break;
            }
            case Task::Batch: {
                bool stopped;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    stopped = !batchError_.empty();
                }
                std::string message;
                const bool ok = !stopped && fetchGame(task, &message, true);
                std::lock_guard<std::mutex> lock(mutex_);
                --batchLeft_;
                if (ok) ++batchDone_;
                else if (!stopped && batchError_.empty()) ++batchMissed_;
                // Its game may be the one in the window.
                r.kind = Task::Show;
                r.serial = shownSerial_;
                if (task.rom.path != shown_) r.path.clear();
                break;
            }
            case Task::Search: {
                const SsAnswer a = ask("jeuRecherche.php", "systemeid=" + std::to_string(screenScraperSystem(static_cast<int>(task.system))) +
                                                               "&recherche=" + urlEncode(task.text));
                if (!credentials().usable())
                    r.status = trf("Esta compilación de %s no trae la cuenta de desarrollador de ScreenScraper.", appInfo().name);
                else if (a.result == SsAnswer::NotFound) r.status = tr("Ningún juego se llama así en ScreenScraper.");
                else r.status = answerError(a);
                r.results = a.games;
                break;
            }
            case Task::Check: {
                const SsCredentials c = credentials();
                if (!c.usable()) {
                    r.status = trf("Esta compilación de %s no trae la cuenta de desarrollador de ScreenScraper.", appInfo().name);
                    break;
                }
                // With the user's account, its own data; without, the servers' (only the program's account).
                const bool user = !c.user.empty();
                const SsAnswer a = ask(user ? "ssuserInfos.php" : "ssinfraInfos.php", "");
                r.ok = a.result == SsAnswer::Ok || a.result == SsAnswer::NotFound;  // no game asked for
                if (!r.ok) r.status = answerError(a);
                else if (user && a.maxRequests > 0)
                    r.status = trf("Conectado con la cuenta «%s»: %d de %d peticiones usadas hoy.", c.user.c_str(),
                                   std::max(0, a.requestsToday), a.maxRequests);
                else if (user) r.status = trf("Conectado con la cuenta «%s».", c.user.c_str());
                else r.status = tr("Conectado (sin cuenta tuya: menos peticiones al día).");
                break;
            }
            case Task::Consoles: r.ok = fetchConsoleIcons(task.systems) > 0; break;
            case Task::Pads: r.ok = fetchConsoleIcons(task.systems, true) > 0; break;
            case Task::Preview: {
                r.previewId = task.gameId;
                std::vector<uint8_t> body;
                Image im;
                if (httpRequest(ssWithCredentials(task.url, credentials()), {}, "plumemu", body) == 200 && isImage(body) &&
                    Library::decodeImage(body, im.pixels, &im.width, &im.height))
                    r.images.push_back(std::move(im));
                break;
            }
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            progress_.clear();
        }
        // A finished batch game is only worth a reply if it is in the window.
        if (task.kind == Task::Batch) {
            if (r.path.empty()) continue;
            readFolder(task.rom, r);
        }
        post(std::move(r));
    }
}

}  // namespace plumemu
