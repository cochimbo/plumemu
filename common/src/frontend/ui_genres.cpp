// The library's genres: each game's, the filter next to the search box and "Géneros...",
// to give a game its genres by hand.
#include "frontend/ui.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <map>
#include <set>

#include "imgui.h"
#include "core/i18n.h"
#include "frontend/genre_data.h"
#include "frontend/library_names.h"
#include "frontend/theme.h"

namespace PLUM_APP_NAMESPACE {

namespace {

// The part of a subgenre's name after its genre's ("Corre y Salta").
std::string subgenreName(const std::string& name) {
    const size_t at = name.find(" / ");
    return at == std::string::npos ? name : name.substr(at + 3);
}

}  // namespace

void Ui::readGenres() {
    std::vector<GenreIndex::Rom> roms;
    roms.reserve(library_.games().size());
    for (const auto& g : library_.games()) roms.push_back({g.path, g.stem, g.system});
    genres_.read(std::move(roms));
}

std::vector<std::string> Ui::baseGenres(const Library::Game& g, bool* byHand) {
    if (byHand) *byHand = false;
    if (!settings_.gameGenres.empty()) {
        if (const auto it = settings_.gameGenres.find(Settings::pathKey(g.path)); it != settings_.gameGenres.end()) {
            if (byHand) *byHand = true;
            return it->second.tags;
        }
    }
    if (const std::vector<std::string>* ss = genres_.genres(g.path); ss && !ss->empty()) return *ss;
    if (const GameDetails* d = gameInfo_.details(g.system, g.stem); d && !d->genre.empty()) return {libretroGenreKey(d->genre)};
    return {};
}

const std::vector<std::string>& Ui::gameGenres(size_t game) {
    const auto& games = library_.games();
    const unsigned stamp[4] = {library_.changes(), genres_.version(), gameInfo_.detailsVersion(), genreEdits_};
    if (!std::equal(std::begin(stamp), std::end(stamp), std::begin(gameGenresFor_)) || gameGenres_.size() != games.size()) {
        std::copy(std::begin(stamp), std::end(stamp), std::begin(gameGenresFor_));
        gameGenres_.assign(games.size(), {});
        for (size_t i = 0; i < games.size(); ++i) gameGenres_[i] = withParents(baseGenres(games[i]));
    }
    static const std::vector<std::string> kNone;
    return game < gameGenres_.size() ? gameGenres_[game] : kNone;
}

std::string Ui::genresText(size_t game) {
    if (game >= library_.games().size()) return {};
    std::string out;
    const std::vector<std::string> own = baseGenres(library_.games()[game]);
    for (const std::string& key : own) {
        // A genre goes without saying next to one of its subgenres.
        if (std::any_of(own.begin(), own.end(), [&key](const std::string& o) { return genreParent(o) == key; })) continue;
        if (!out.empty()) out += ", ";
        out += genres_.name(key);
    }
    return out;
}

std::vector<std::string> Ui::knownGenres() {
    std::set<std::string> keys;
    const size_t n = library_.games().size();
    for (size_t i = 0; i < n; ++i)
        for (const std::string& k : gameGenres(i)) keys.insert(k);
    for (const auto& [path, edit] : settings_.gameGenres)
        for (const std::string& k : withParents(edit.tags)) keys.insert(k);
    // By name, each subgenre right after its genre.
    struct Entry {
        std::string group, name, key;
        bool sub;
    };
    std::vector<Entry> entries;
    for (const std::string& k : keys) {
        const std::string parent = genreParent(k);
        entries.push_back({searchKey(genres_.name(parent.empty() ? k : parent)), searchKey(genres_.name(k)), k, !parent.empty()});
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        if (a.group != b.group) return a.group < b.group;
        if (a.sub != b.sub) return !a.sub;
        return a.name < b.name;
    });
    std::vector<std::string> out;
    out.reserve(entries.size());
    for (auto& e : entries) out.push_back(std::move(e.key));
    return out;
}

void Ui::drawGenreFilter() {
    const int chosen = static_cast<int>(libraryView_.genres.size());
    const std::string label = (chosen ? trf("Géneros (%d)", chosen) : std::string(tr("Géneros"))) + "###generos";
    if (ImGui::Button(label.c_str()) || libraryView_.openGenres) ImGui::OpenPopup("filtro_generos");
    libraryView_.openGenres = false;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tr("Solo los juegos de los géneros que marques. Vienen de las fichas de ScreenScraper\n"
                                   "o de los datos de libretro; en el menú de cada juego, Géneros... los cambia a mano."));
    if (!ImGui::BeginPopup("filtro_generos")) return;
    bool changed = false;
    if (ImGui::RadioButton(tr("Con cualquiera de ellos"), !libraryView_.genresAll)) {
        libraryView_.genresAll = false;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton(tr("Con todos ellos"), libraryView_.genresAll)) {
        libraryView_.genresAll = true;
        changed = true;
    }
    ImGui::SetNextItemWidth(220);
    ImGui::InputTextWithHint("##buscar_genero", tr("Buscar género"), genreFind_, sizeof genreFind_);
    if (chosen) {
        ImGui::SameLine();
        if (ImGui::SmallButton(tr("Quitar todos"))) {
            libraryView_.genres.clear();
            changed = true;
        }
    }
    ImGui::Separator();

    // How many games of the tab (and the search) have each genre.
    std::map<std::string, int> counts;
    for (size_t i : visibleGames(false, false))
        for (const std::string& k : gameGenres(i)) ++counts[k];
    const std::vector<std::string> keys = knownGenres();
    const std::string find = searchKey(genreFind_);
    if (keys.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24);
        ImGui::TextDisabled("%s", genres_.busy() ? tr("Leyendo los géneros de las fichas de ScreenScraper...")
                                                 : tr("Aún no hay géneros. Vienen de las fichas de ScreenScraper (Descargar de "
                                                      "ScreenScraper) o de los datos de libretro, que se descargan al ordenar "
                                                      "por género. También puedes ponerlos a mano: Géneros..., en el menú de "
                                                      "cada juego."));
        ImGui::PopTextWrapPos();
    } else {
        const float rows = std::min(static_cast<float>(keys.size()), 18.0f);
        theme::beginChild("lista_generos", ImVec2(ImGui::GetFontSize() * 22, rows * ImGui::GetFrameHeightWithSpacing()));
        for (const std::string& key : keys) {
            const auto c = counts.find(key);
            const int count = c == counts.end() ? 0 : c->second;
            auto at = std::find(libraryView_.genres.begin(), libraryView_.genres.end(), key);
            bool on = at != libraryView_.genres.end();
            if (!count && !on) continue;  // none in this tab
            const std::string name = genres_.name(key);
            if (!find.empty() && searchKey(name).find(find) == std::string::npos) continue;
            const bool sub = !genreParent(key).empty();
            if (sub) ImGui::Indent();
            const std::string text = (sub && find.empty() ? subgenreName(name) : name) + " (" + std::to_string(count) + ")##" + key;
            needGlyphs(text);
            if (ImGui::Checkbox(text.c_str(), &on)) {
                if (on) libraryView_.genres.push_back(key);
                else libraryView_.genres.erase(at);
                changed = true;
            }
            if (sub) ImGui::Unindent();
        }
        ImGui::EndChild();
    }
    if (changed) {
        libraryView_.selected = 0;
        libraryView_.scroll = true;
    }
    ImGui::EndPopup();
}

void Ui::drawGenreChips() {
    if (libraryView_.genres.empty()) return;
    ImGui::TextDisabled("%s", libraryView_.genresAll ? tr("Con todos estos géneros:") : tr("Con alguno de estos géneros:"));
    int remove = -1;
    const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    for (int i = 0; i < static_cast<int>(libraryView_.genres.size()); ++i) {
        const std::string text = genres_.name(libraryView_.genres[static_cast<size_t>(i)]) + "  \xC3\x97";  // ×
        needGlyphs(text);
        const float w = ImGui::CalcTextSize(text.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
        ImGui::SameLine();
        if (ImGui::GetCursorScreenPos().x + w > right) ImGui::NewLine();
        ImGui::PushID(i);
        if (ImGui::SmallButton(text.c_str())) remove = i;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Quitar este género del filtro"));
        ImGui::PopID();
    }
    if (remove >= 0) {
        libraryView_.genres.erase(libraryView_.genres.begin() + remove);
        libraryView_.selected = 0;
        libraryView_.scroll = true;
    }
}

void Ui::openGenreEditor(size_t game) {
    if (game >= library_.games().size()) return;
    genreEditorPath_ = library_.games()[game].path;
    genreEditFind_[0] = newGenre_[0] = '\0';
    showGenreEditor_ = true;
    ImGui::SetWindowFocus(tr("Géneros del juego"));
}

void Ui::drawGenreEditor() {
    const auto& games = library_.games();
    const auto it = std::find_if(games.begin(), games.end(), [this](const Library::Game& g) { return g.path == genreEditorPath_; });
    if (it == games.end()) {
        showGenreEditor_ = false;
        return;
    }
    const Library::Game& g = *it;
    ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 26, ImGui::GetFontSize() * 30), ImGuiCond_FirstUseEver);
    if (!theme::beginWindow(tr("Géneros del juego"), &showGenreEditor_, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }
    needGlyphs(g.title);
    ImGui::TextUnformatted(g.title.c_str());
    bool byHand = false;
    std::vector<std::string> own = baseGenres(g, &byHand);
    ImGui::TextDisabled("%s", byHand ? tr("Puestos a mano.") : tr("Los de ScreenScraper o libretro: lo que cambies aquí manda."));
    const std::string key = Settings::pathKey(g.path);
    bool changed = false;
    if (byHand) {
        ImGui::SameLine();
        if (ImGui::SmallButton(tr("Volver a los de ScreenScraper"))) {
            settings_.gameGenres.erase(key);
            ++genreEdits_;
            pendingSave_ = true;
            own = baseGenres(g, &byHand);
        }
    }

    // A tag of the user's own.
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    bool add = ImGui::InputTextWithHint("##nuevo", tr("Nueva etiqueta"), newGenre_, sizeof newGenre_,
                                        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    add |= ImGui::Button(tr("Añadir"));
    if (add) {
        std::string tag = newGenre_;
        std::replace(tag.begin(), tag.end(), ';', ',');
        const std::vector<std::string> split = splitGenres(tag);
        if (!split.empty() && std::find(own.begin(), own.end(), split.front()) == own.end()) {
            own.push_back(split.front());
            changed = true;
        }
        newGenre_[0] = '\0';
    }

    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##buscar", tr("Buscar género"), genreEditFind_, sizeof genreEditFind_);
    const std::string find = searchKey(genreEditFind_);
    const std::vector<std::string> full = withParents(own);
    theme::beginChild("generos", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders);
    for (const std::string& k : knownGenres()) {
        const std::string name = genres_.name(k);
        if (!find.empty() && searchKey(name).find(find) == std::string::npos) continue;
        const bool sub = !genreParent(k).empty();
        bool on = std::find(full.begin(), full.end(), k) != full.end();
        if (sub) ImGui::Indent();
        const std::string text = (sub && find.empty() ? subgenreName(name) : name) + "##" + k;
        needGlyphs(text);
        if (ImGui::Checkbox(text.c_str(), &on)) {
            if (on) {
                own.push_back(k);
            } else {
                // Off with its subgenres.
                own.erase(std::remove_if(own.begin(), own.end(),
                                         [&k](const std::string& o) { return o == k || genreParent(o) == k; }),
                          own.end());
            }
            changed = true;
        }
        if (sub) ImGui::Unindent();
    }
    ImGui::EndChild();
    if (ImGui::Button(tr("Cerrar"))) showGenreEditor_ = false;
    if (changed) {
        settings_.gameGenres[key] = {g.path, own};
        ++genreEdits_;
        pendingSave_ = true;
    }
    ImGui::End();
}

}  // namespace PLUM_APP_NAMESPACE
