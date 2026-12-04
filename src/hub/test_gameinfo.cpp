/* Game info: offline metadata lookup, Wikidata/Wikipedia matching on RECORDED fixtures (no live network), cache, presentation. Console test. */
#include "gameinfo.h"
#include "gameinfo_net.h"
#include "gameinfo_queue.h"
#include "gametdb.h"
#include "json.h"
#include "winutil.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++g_fail; } } while (0)

using namespace gameinfo;

static Query Q(const char* sys, const char* title, const char* serial = "", const char* alt = "") {
    Query q;
    q.system = sys; q.title = title; q.serial = serial; q.alt_title = alt;
    return q;
}

int main() {
    /* ---- normalisation ---- */
    CHECK(normalize("Pok\xC3\xA9mon: Emerald Version") == "pokemonemerald");
    CHECK(normalize("Pokemon - Emerald") == "pokemonemerald");
    CHECK(normalize("The Legend of Zelda") == normalize("Legend of Zelda"));   // leading "the" ignored
    CHECK(normalize("Super Smash Bros. Melee") == "supersmashbrosmelee");
    CHECK(normalize("Banjo & Kazooie") == normalize("Banjo and Kazooie"));
    CHECK(normalize("Link's Awakening") == "linksawakening");
    CHECK(normalize_serial("slus_200.62") == "SLUS-20062");
    CHECK(normalize_serial("NALE") == "NALE");
    CHECK(clean_title("Legend of Zelda, The - Ocarina of Time (USA) (Rev A)") == "The Legend of Zelda: Ocarina of Time");
    CHECK(clean_title("Crash Bash (USA)") == "Crash Bash");

    /* ---- offline db (the real bundled data) ---- */
    std::string tsv;
    CHECK(winutil::read_file(GAMEINFO_DB, &tsv));
    Db db;
    size_t n = db.load(tsv);
    CHECK(n > 5000 && db.loaded());
    Meta m = db.lookup(Q("n64", "SUPER SMASH BROS", "NALE"));
    CHECK(m.found && m.by_serial && m.developer == "HAL Laboratory" && m.publisher == "Nintendo" && m.genre == "Fighting");
    CHECK(m.year == 1999 && m.month == 4 && m.players == 4 && m.esrb == "E");
    m = db.lookup(Q("n64", "ZELDA OOT", "", "The Legend of Zelda: Ocarina of Time"));   // by (catalog) title
    CHECK(m.found && !m.by_serial && m.famitsu == 40 && m.developer.find("Nintendo") == 0);
    m = db.lookup(Q("gba", "POKEMON EMER", "", "Pokemon Emerald"));
    CHECK(m.found && m.developer == "Game Freak" && m.year == 2005 && m.esrb == "E");
    m = db.lookup(Q("ps1", "Crash Bash", "SCUS_945.70"));
    CHECK(m.found && m.by_serial && m.developer.find("Eurocom") == 0 && m.year == 2000 && m.players == 2);
    CHECK(!db.lookup(Q("n64", "Zzqx Nonexistent Game")).found);
    CHECK(!db.lookup(Q("gc", "Super Smash Bros. Melee")).found);                 // no libretro data for GameCube: online only
    CHECK(!db.lookup(Q("gba", "Super Smash Bros.")).found);                      // title exists only on N64: never cross systems
    CHECK(db.lookup(Q("gbc", "Pokemon: Red Version")).found);                    // GB <-> GBC fall back
    CHECK(!db.lookup(Q("n64", "")).found);

    /* ---- online resolve on fixtures ---- */
    gameinfo_net::set_fixture_dir(GAMEINFO_FIXTURES);
    Fetcher f = [](const std::string& u, std::string* b, int* s) { return gameinfo_net::fetch(u, b, s); };
    Online o;
    CHECK(resolve_online(Q("n64", "Super Smash Bros."), f, &o) == ResolveResult::Ok);
    CHECK(o.qid == "Q870981" && o.status == Online::Ok);
    CHECK(o.description.find("1999") != std::string::npos && o.page_url == "https://en.wikipedia.org/wiki/Super_Smash_Bros._(video_game)");
    CHECK(o.developer == "HAL Laboratory" && o.esrb == "E");     // the N64 ESRB statement, not the Wii U one
    CHECK(resolve_online(Q("gc", "Super Smash Bros. Melee"), f, &o) == ResolveResult::Ok && o.qid == "Q1052131" && o.esrb == "T" && o.year == 2001);
    CHECK(resolve_online(Q("gba", "POKEMON EMER", "", "Pokemon Emerald"), f, &o) == ResolveResult::Ok && o.qid == "Q2045645" && o.pegi == "PEGI 3");
    CHECK(resolve_online(Q("ps1", "Crash Bash"), f, &o) == ResolveResult::Ok && o.qid == "Q597808" && o.description.find("Crash Bash") == 0);
    CHECK(resolve_online(Q("n64", "The Legend of Zelda: Ocarina of Time"), f, &o) == ResolveResult::Ok);
    /* scores now come from the article's review table (Wikidata only had Metacritic): one entry per outlet, Metacritic not doubled */
    auto rating_of = [](const Online& on, const std::string& src) {
        std::string t;
        int n = 0;
        for (const auto& r : on.ratings) if (r.source == src) { t = r.text; ++n; }
        return n == 1 ? t : n == 0 ? std::string("<none>") : std::string("<dup>");
    };
    CHECK(rating_of(o, "Metacritic") == "99" && rating_of(o, "GameRankings") == "98%" && rating_of(o, "Famitsu") == "40/40");
    CHECK(rating_of(o, "IGN") == "10/10" && rating_of(o, "GameRevolution") == "A" && o.ratings.size() == 16);
    Online zelda = o;
    /* Wii U: the library title (meta.xml long name) and the archive file name both resolve against the Wii U platform */
    CHECK(resolve_online(Q("wiiu", "The Legend of Zelda: Twilight Princess HD"), f, &o) == ResolveResult::Ok && o.qid == "Q23008476" && o.esrb == "T" && o.year == 2016);
    CHECK(resolve_online(Q("wiiu", "Super Mario 3D World (USA) (En,Fr,Es) (Rev 2)"), f, &o) == ResolveResult::Ok && o.qid == "Q13426947" && o.pegi == "PEGI 3");
    CHECK(resolve_online(Q("3ds", "Super Mario 3D World"), f, &o) == ResolveResult::NotFound);   // right title, wrong console
    /* title right, platform wrong -> not confident, nothing shown */
    CHECK(resolve_online(Q("gba", "Super Smash Bros."), f, &o) == ResolveResult::NotFound && o.status == Online::NotFound && o.description.empty());
    CHECK(resolve_online(Q("n64", "Zzqx Nonexistent Game"), f, &o) == ResolveResult::NotFound);
    CHECK(resolve_online(Q("zz", "Halo"), f, &o) == ResolveResult::NotFound);   // unknown system: no request at all

    /* ---- Xbox Series (Grand Theft Auto VI lists the "Xbox Series X and Series S" family item in P400) ---- */
    CHECK(platform_qid("xbox") == "Q98973368");
    CHECK((platform_qids("xbox") == std::vector<std::string>{"Q98973368", "Q64513817", "Q98967383"}));
    CHECK(system_display_name("xbox") == "Xbox Series X|S" && generated_description(Q("xbox", "X"), Meta(), Online()) == "A game for the Xbox Series X|S.");
    CHECK(resolve_online(Q("xbox", "Grand Theft Auto VI"), f, &o) == ResolveResult::Ok && o.qid == "Q23648408" && o.status == Online::Ok);
    CHECK(o.year == 2026);                              // the deprecated (slipped) 2025 / May 2026 dates are not the release
    CHECK(o.developer == "Rockstar Games");            // a "mul"-only label: read through languagefallback
    CHECK(o.esrb == "M" && o.pegi == "PEGI 18" && o.description.find("Grand Theft Auto VI is") == 0);
    CHECK(o.image_url == "https://upload.wikimedia.org/wikipedia/en/4/46/Grand_Theft_Auto_VI.png" && o.image_w == 282 && o.image_h == 353);
    CHECK(rating_of(o, "Metacritic") == "99" && rating_of(o, "OpenCritic") == "100%");   // Wikidata's two OpenCritic metrics fold into the table's one
    CHECK(rating_of(o, "Famitsu") == "39/40" && rating_of(o, "Hardcore Gamer") == "5/5" && rating_of(o, "Push Square") == "10/10");
    {
        auto gc = rating_chips(Meta(), o);
        CHECK(gc.size() == 6 && gc[0].label == "Metacritic" && gc[1].label == "OpenCritic" && gc[2].label == "Famitsu" && gc[2].value == "39/40" &&
              gc[3].label == "IGN" && gc[4].label == "GameSpot" && gc[5].label == "Edge");
    }

    /* ---- Wikipedia review tables on real articles (recorded wikitext, pruned to the templates by gameinfo_record) ---- */
    CHECK(resolve_online(Q("n64", "Super Mario 64"), f, &o) == ResolveResult::Ok && o.qid == "Q216995" && o.year == 1996 && o.esrb == "K-A");
    CHECK(rating_of(o, "Metacritic") == "94" && rating_of(o, "GameRankings") == "96%");
    CHECK(rating_of(o, "GameSpot") == "9.4/10");        // "9.4/10 (N64),<br /> 8/10 (Wii)": the N64 line
    CHECK(rating_of(o, "Game Informer") == "9.75/10");  // "9.75/10 (1996),<br /> 9/10 (2007)": no platform label, the first line
    CHECK(rating_of(o, "Famitsu") == "39/40" && rating_of(o, "Electronic Gaming Monthly") == "9.5/10" && rating_of(o, "GameFan") == "100");   // panels
    CHECK(rating_of(o, "Digitiser") == "96%" && rating_of(o, "Maximum") == "5/5");   // rev1 / rev1Score custom rows
    CHECK(rating_of(o, "Edge") == "<none>" && rating_of(o, "Total!") == "100");      // "Edge = <!-- 10/10 -->" is commented out; {{sfn}} dropped
    CHECK(o.image_url == "https://upload.wikimedia.org/wikipedia/en/e/e9/Super_Mario_64.png" && o.image_w == 387);
    /* Twilight Princess on GameCube: the table has NGC / WII / WIIU columns; only the GameCube column (and the column-less GI row) counts */
    CHECK(resolve_online(Q("gc", "The Legend of Zelda: Twilight Princess (GameCube)", "", "The Legend of Zelda: Twilight Princess"), f, &o) == ResolveResult::Ok);
    CHECK(o.qid == "Q735613" && o.year == 2006 && o.image_url == "https://upload.wikimedia.org/wikipedia/en/0/0e/The_Legend_of_Zelda_Twilight_Princess_Game_Cover.jpg");
    CHECK(rating_of(o, "Metacritic") == "96" && rating_of(o, "IGN") == "9.5/10" && rating_of(o, "GameSpot") == "8.9/10" && rating_of(o, "1Up.com") == "A+");
    CHECK(rating_of(o, "Game Informer") == "10/10" && rating_of(o, "Famitsu") == "<none>" && rating_of(o, "Nintendo Life") == "<none>" && o.ratings.size() == 7);
    CHECK(resolve_online(Q("switch", "Donkey Kong Bananza"), f, &o) == ResolveResult::Ok && o.qid == "Q133804475" && o.year == 2025);
    CHECK(rating_of(o, "Metacritic") == "91" && rating_of(o, "OpenCritic") == "98%" && rating_of(o, "Famitsu") == "38/40");   // "98% recommend"
    CHECK(rating_of(o, "4Players") == "8.5/10" && rating_of(o, "The Washington Post") == "4/4" && rating_of(o, "Jeuxvideo.com") == "17/20");
    /* Pokemon Pokopia (no libretro-thumbnails cover): the article's box art */
    CHECK(resolve_online(Q("switch", "Pokemon Pokopia"), f, &o) == ResolveResult::Ok && o.qid == "Q136231470");
    CHECK(o.image_url == "https://upload.wikimedia.org/wikipedia/en/6/6a/Pok%C3%A9mon_Pokopia_box_art.png" && o.image_w == 278 && o.image_h == 358);
    {   // the same Twilight Princess table read for the other columns, and for a console it has no column for
        std::string body;
        int st = 0;
        json::Value wv;
        CHECK(gameinfo_net::fetch(url_wikitext("The Legend of Zelda: Twilight Princess"), &body, &st) && st == 200 && json::parse(body, &wv));
        const json::Value* pages = wv.get("query") ? wv.get("query")->get("pages") : nullptr;
        std::string tp;
        if (pages && pages->is_array() && !pages->a.empty())
            if (const json::Value* rv = pages->a[0].get("revisions"); rv && rv->is_array() && !rv->a.empty())
                if (const json::Value* sl = rv->a[0].get("slots")) if (const json::Value* mn = sl->get("main")) tp = mn->str("content");
        CHECK(review_templates(tp).size() == 1);
        Online w;
        w.ratings = parse_review_scores(tp, "wii");
        CHECK(rating_of(w, "Metacritic") == "95" && rating_of(w, "Famitsu") == "38/40" && rating_of(w, "Electronic Gaming Monthly") == "30/30" && rating_of(w, "Edge") == "9/10");
        w.ratings = parse_review_scores(tp, "wiiu");
        CHECK(rating_of(w, "Metacritic") == "86" && rating_of(w, "Nintendo Life") == "9/10" && rating_of(w, "CGMagazine") == "8.5/10" && rating_of(w, "VentureBeat") == "90");
        w.ratings = parse_review_scores(tp, "ps2");   // no column for us: each row's first column
        CHECK(rating_of(w, "Metacritic") == "96" && rating_of(w, "Famitsu") == "38/40");
    }
    /* title that is only similar: no fixture needed, search results must match exactly (here: no fixture -> network error) */
    CHECK(resolve_online(Q("n64", "Never Recorded Title"), f, &o) == ResolveResult::NetworkError);
    Fetcher dead = [](const std::string&, std::string*, int*) { return false; };
    CHECK(resolve_online(Q("n64", "Super Smash Bros."), dead, &o) == ResolveResult::NetworkError);
    Fetcher busy = [](const std::string&, std::string* b, int* s) { b->clear(); *s = 429; return true; };
    CHECK(resolve_online(Q("n64", "Super Smash Bros."), busy, &o) == ResolveResult::NetworkError);
    /* API etiquette: a descriptive User-Agent with contact */
    CHECK(gameinfo_net::user_agent().find("RetroHub/") == 0 && gameinfo_net::user_agent().find("(https://github.com/fatty8me2/retrohub)") != std::string::npos);
    CHECK(url_search("A B").find("search=A%20B") != std::string::npos && url_summary("Crash Bash").find("/Crash_Bash") != std::string::npos);

    /* ---- cache ---- */
    zelda.fetched = 1000000;
    zelda.rev = kCacheRev;   // what the worker stamps on a fresh result
    Online back;
    CHECK(cache_from_json(cache_to_json(zelda), &back));
    CHECK(back.status == Online::Ok && back.qid == zelda.qid && back.description == zelda.description && back.ratings.size() == zelda.ratings.size() &&
          back.ratings[1].source == "Metacritic" && back.ratings[1].text == "99" && back.esrb == zelda.esrb && back.developer == zelda.developer && back.fetched == 1000000);
    CHECK(back.image_url == "https://upload.wikimedia.org/wikipedia/en/5/57/The_Legend_of_Zelda_Ocarina_of_Time.jpg" && back.image_w == 378 && back.image_h == 263);
    CHECK(!cache_from_json("not json", &back) && !cache_from_json("{\"v\":2}", &back));
    CHECK(!cache_stale(back, 1000000 + 86400 * 30) && cache_stale(back, 1000000 + 86400 * 91));
    {   // a cache file cannot hand the art loader a non-https or SVG URL
        CHECK(cache_from_json("{\"v\":1,\"status\":\"ok\",\"image\":\"http://x/a.png\",\"image_w\":5}", &back) && back.image_url.empty() && back.image_w == 0);
        CHECK(cache_from_json("{\"v\":1,\"status\":\"ok\",\"image\":\"https://x/a.svg\"}", &back) && back.image_url.empty());
        CHECK(cache_from_json("{\"v\":1,\"status\":\"ok\"}", &back) && back.image_url.empty());   // written before rev 3: no image yet
    }
    Online none;
    none.status = Online::NotFound;
    none.fetched = 5000;
    none.rev = kCacheRev;   // entries from before the matching fixes (rev 0) are always looked up again
    CHECK(!cache_stale(none, 5000 + 86400 * 6) && cache_stale(none, 5000 + 86400 * 8));
    CHECK(cache_stale(Online(), 0));
    CHECK(cache_name(Q("gba", "POKEMON EMER", "", "Pokemon: Emerald Version")) == "gba_pokemonemerald.json");
    CHECK(cache_name(Q("n64", "Super Smash Bros. (USA)")) == "n64_supersmashbros.json");
    {   // file round trip through a scratch dir
        auto dir = std::filesystem::temp_directory_path() / "hub_gameinfo_test";
        std::filesystem::create_directories(dir);
        std::string p = (dir / cache_name(Q("n64", "Zelda"))).string();
        CHECK(winutil::write_file_atomic(p, cache_to_json(zelda)));
        std::string t;
        CHECK(winutil::read_file(p, &t) && cache_from_json(t, &back) && back.qid == zelda.qid);
        std::filesystem::remove_all(dir);
    }

    /* ---- presentation ---- */
    Meta zm = db.lookup(Q("n64", "x", "", "The Legend of Zelda: Ocarina of Time"));
    auto chips = rating_chips(zm, zelda);   // aggregates, then the outlets in house order; default cap 6
    CHECK(chips.size() == 6 && chips[0].label == "Metacritic" && chips[0].value == "99" && chips[1].label == "GameRankings" && chips[2].label == "Famitsu" &&
          chips[2].value == "40/40" && chips[3].label == "IGN" && chips[4].label == "GameSpot" && chips[5].label == "Edge");
    Online wd_only;   // Wikidata alone (no article table): the offline Famitsu score still joins
    wd_only.ratings.push_back({"Metacritic", "99"});
    chips = rating_chips(zm, wd_only);
    CHECK(chips.size() == 2 && chips[0].label == "Metacritic" && chips[1].label == "Famitsu" && chips[1].value == "40/40");
    CHECK(rating_chips(Meta(), Online()).empty());
    Online many;
    for (const char* s : {"IGN", "Zed", "Metacritic", "GameRankings", "Foo", "Bar"}) many.ratings.push_back({s, "9"});
    auto c2 = rating_chips(Meta(), many, 4);
    CHECK(c2.size() == 4 && c2[0].label == "Metacritic" && c2[1].label == "GameRankings" && c2[2].label == "IGN");
    many.ratings.clear();
    for (const char* s : {"Zed", "Nintendo Life", "IGN", "OpenCritic", "GamesRadar+", "Metacritic", "GameRankings", "Famitsu"}) many.ratings.push_back({s, "9/10"});
    c2 = rating_chips(Meta(), many);
    CHECK(c2.size() == 6 && c2[0].label == "Metacritic" && c2[1].label == "OpenCritic" && c2[2].label == "GameRankings" && c2[3].label == "Famitsu" &&
          c2[4].label == "IGN" && c2[5].label == "Nintendo Life");
    CHECK(age_badge(zm, zelda) == "ESRB E");
    Online pe;
    pe.pegi = "PEGI 12";
    CHECK(age_badge(Meta(), pe) == "PEGI 12" && age_badge(Meta(), Online()).empty());
    Online ee;
    ee.esrb = "T";
    CHECK(age_badge(Meta(), ee) == "ESRB T");
    CHECK(players_text(0).empty() && players_text(1) == "1 player" && players_text(4) == "1-4 players");
    CHECK(release_text(zm, zelda) == "November 1998" && release_text(Meta(), ee).empty());
    Online yr;
    yr.year = 2001;
    CHECK(release_text(Meta(), yr) == "2001");

    /* ---- title variants, Switch 2, redirected sitelinks, GameTDB fallback, generated text (synthetic responses, no network) ---- */
    {
        auto has = [](const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); };
        auto tv = title_variants(Q("gc", "Zelda: The Wind Waker"));
        CHECK(tv.size() == 2 && tv[0] == "Zelda: The Wind Waker" && has(tv, "The Legend of Zelda: The Wind Waker"));
        tv = title_variants(Q("ps2", "Dragon Ball Z - Budokai 3"));
        CHECK(tv.size() == 1 && tv[0] == "Dragon Ball Z: Budokai 3");
        tv = title_variants(Q("n64", "Zelda: Ocarina of Time Master Quest"));
        CHECK(has(tv, "The Legend of Zelda: Ocarina of Time Master Quest") && has(tv, "The Legend of Zelda: Ocarina of Time"));
        tv = title_variants(Q("gc", "The Legend of Zelda: Twilight Princess (GameCube)", "", "The Legend of Zelda: Twilight Princess"));
        CHECK(tv.size() == 1 && tv[0] == "The Legend of Zelda: Twilight Princess");   // the curated title wins and the cleaned duplicate folds into it
        tv = title_variants(Q("nds", "Pokemon Black", "", "Pokemon Black Version"));
        CHECK(tv.size() == 1);                                                         // "version" is ignored by normalize(): one lookup, not two
        CHECK(platform_qids("switch").size() == 2 && platform_qids("switch")[1] == "Q122761124" && platform_qids("n64").size() == 1 && platform_qids("zz").empty());

        struct Fake { std::string plat, label, qid, sitelink, page_item; };
        auto make_fetcher = [](const Fake& fk) -> Fetcher {
            return [fk](const std::string& u, std::string* body, int* st) {
                *st = 200;
                if (u.find("action=wbsearchentities") != std::string::npos) {
                    bool hit = false;
                    for (const char* t : {"Pokemon Black", "The Legend of Zelda: The Wind Waker", "Some Switch Game"})
                        if (u == url_search(t)) hit = true;
                    *body = hit ? "{\"search\":[{\"id\":\"" + fk.qid + "\",\"label\":\"" + fk.label + "\",\"match\":{\"text\":\"" + fk.label + "\"}}]}" : "{\"search\":[]}";
                } else if (u.find("props=claims") != std::string::npos) {
                    *body = "{\"entities\":{\"" + fk.qid + "\":{\"claims\":{\"P31\":[{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q7889\"}}}}],"
                            "\"P400\":[{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"" + fk.plat + "\"}}}}]},\"labels\":{\"en\":{\"value\":\"" + fk.label +
                            "\"}},\"sitelinks\":{\"enwiki\":{\"title\":\"" + fk.sitelink + "\"}}}}}";
                } else if (u.find("props=labels") != std::string::npos) {
                    *body = "{\"entities\":{}}";
                } else if (u.find("page/summary") != std::string::npos) {
                    *body = "{\"type\":\"standard\",\"wikibase_item\":\"" + fk.page_item + "\",\"extract\":\"A role-playing game.\",\"content_urls\":{\"desktop\":{\"page\":\"https://en.wikipedia.org/wiki/X\"}}}";
                } else { *st = 404; body->clear(); }
                return true;
            };
        };
        Online fo;
        // "Pokemon Black": the sitelink is a redirect to a page about the pair, whose own Wikidata item differs -> the description must still be used
        CHECK(resolve_online(Q("nds", "Pokemon Black"), make_fetcher({"Q170323", "Pok\xC3\xA9mon Black", "Q16683542", "Pok\xC3\xA9mon Black", "Q816034"}), &fo) == ResolveResult::Ok);
        CHECK(fo.qid == "Q16683542" && fo.description == "A role-playing game." && fo.source == "Wikipedia");
        // the short library title finds the full-title item through the variants
        CHECK(resolve_online(Q("gc", "Zelda: The Wind Waker"), make_fetcher({"Q182172", "The Legend of Zelda: The Wind Waker", "Q852563", "X", "Q852563"}), &fo) == ResolveResult::Ok && fo.qid == "Q852563");
        // Switch 2 items match a Switch library entry; a PC-only item does not
        CHECK(resolve_online(Q("switch", "Some Switch Game"), make_fetcher({"Q122761124", "Some Switch Game", "Q1", "X", "Q1"}), &fo) == ResolveResult::Ok);
        CHECK(resolve_online(Q("switch", "Some Switch Game"), make_fetcher({"Q1406", "Some Switch Game", "Q1", "X", "Q1"}), &fo) == ResolveResult::NotFound);

        // GameTDB fills what Wikipedia has not: a NotFound becomes Ok with the synopsis, the key-features list is cut, the source says GameTDB
        gametdb::Rec rec;
        rec.id = "ARDE01"; rec.title = "Super Mario 3D World"; rec.developer = "Nintendo EAD Tokyo"; rec.publisher = "Nintendo"; rec.esrb = "E"; rec.pegi = "PEGI 3";
        rec.genre = "action,platformer"; rec.year = 2013;
        rec.synopsis = "Leap into the first multiplayer Mario platformer set in a 3D world! Play as Mario, Luigi, Princess Peach, and Toad in the all-new Sprixie Kingdom.\n\n"
                       "Key Features:\nThe first multiplayer Mario platformer set in a 3D world\nCat Mario can climb high";
        Fetcher none = [](const std::string&, std::string* b, int* st) { b->clear(); *st = 404; return true; };
        TdbFinder finder = [&](const Query&) { return std::optional<gametdb::Rec>(rec); };
        Online od;
        CHECK(resolve_description(Q("wiiu", "Super Mario 3D World"), none, finder, &od) == ResolveResult::Ok);
        CHECK(od.status == Online::Ok && od.source == "GameTDB" && od.description.find("Leap into") == 0 && od.description.find("Key Features") == std::string::npos);
        CHECK(od.description.find('\n') == std::string::npos && od.page_url == "https://www.gametdb.com/WiiU/ARDE01");
        CHECK(od.developer == "Nintendo EAD Tokyo" && od.publisher == "Nintendo" && od.esrb == "E" && od.pegi == "PEGI 3" && od.genre == "Action" && od.year == 2013);
        // no record: stays NotFound; a record without a synopsis still supplies the facts
        CHECK(resolve_description(Q("wiiu", "Super Mario 3D World"), none, [](const Query&) { return std::optional<gametdb::Rec>(); }, &od) == ResolveResult::NotFound && od.description.empty());
        gametdb::Rec bare = rec;
        bare.synopsis.clear();
        CHECK(resolve_description(Q("wiiu", "X"), none, [&](const Query&) { return std::optional<gametdb::Rec>(bare); }, &od) == ResolveResult::Ok && od.description.empty() && od.developer == "Nintendo EAD Tokyo");
        // a network failure is never papered over by GameTDB
        Fetcher down = [](const std::string&, std::string*, int* st) { *st = 0; return false; };
        CHECK(resolve_description(Q("wiiu", "Super Mario 3D World"), down, finder, &od) == ResolveResult::NetworkError);
        // Wikipedia wins when it has a description
        CHECK(resolve_description(Q("nds", "Pokemon Black"), make_fetcher({"Q170323", "Pok\xC3\xA9mon Black", "Q16683542", "Pok\xC3\xA9mon Black", "Q816034"}), finder, &od) == ResolveResult::Ok && od.source == "Wikipedia");
        // Wikipedia answered: the GameTDB finder (which may sit in front of a database download) is not called at all
        int finder_calls = 0;
        TdbFinder spy = [&](const Query&) { ++finder_calls; return std::optional<gametdb::Rec>(rec); };
        CHECK(resolve_description(Q("nds", "Pokemon Black"), make_fetcher({"Q170323", "Pok\xC3\xA9mon Black", "Q16683542", "Pok\xC3\xA9mon Black", "Q816034"}), spy, &od) == ResolveResult::Ok && finder_calls == 0);
        // ... but it is asked once when Wikipedia has nothing
        CHECK(resolve_description(Q("wiiu", "Super Mario 3D World"), none, spy, &od) == ResolveResult::Ok && finder_calls == 1);
        // a network failure never reaches it either
        finder_calls = 0;
        CHECK(resolve_description(Q("wiiu", "Super Mario 3D World"), down, spy, &od) == ResolveResult::NetworkError && finder_calls == 0);
        // very long synopsis: cut at a sentence end near 650 characters
        gametdb::Rec lng = rec;
        lng.synopsis.clear();
        for (int i = 0; i < 40; ++i) lng.synopsis += "This is a sentence about the game. ";
        CHECK(resolve_description(Q("wiiu", "Y"), none, [&](const Query&) { return std::optional<gametdb::Rec>(lng); }, &od) == ResolveResult::Ok && od.description.size() <= 650 && od.description.size() > 400 && od.description.back() == '.');

        // generated description: factual, from metadata only
        Meta gm;
        gm.found = true; gm.year = 2001; gm.genre = "Racing"; gm.developer = "Rare"; gm.players = 4;
        CHECK(generated_description(Q("n64", "Diddy Kong Racing"), gm, Online()) == "A 2001 racing game for the Nintendo 64 by Rare, for 1-4 players.");
        gm.genre = "Action"; gm.players = 1; gm.year = 0;
        CHECK(generated_description(Q("gba", "X"), gm, Online()) == "An action game for the Game Boy Advance by Rare, for 1 player.");
        Online wd;
        wd.genre = "Role-playing video game"; wd.developer = "Game Freak"; wd.year = 2010;
        CHECK(generated_description(Q("nds", "Pokemon Black"), Meta(), wd) == "A 2010 role-playing game for the Nintendo DS by Game Freak.");
        wd = Online();
        wd.publisher = "Nintendo";
        CHECK(generated_description(Q("gc", "X"), Meta(), wd) == "A game for the Nintendo GameCube by Nintendo.");
        CHECK(generated_description(Q("ps2", "X"), Meta(), Online()) == "A game for the PlayStation 2.");
        CHECK(generated_description(Q("switch", "X"), Meta(), Online(), true) == "A game for the Nintendo Switch 2.");
        CHECK(generated_description(Q("n64", "Smash Remix 2.0"), Meta(), Online(), false, "Super Smash Bros.") == "A fan-made modification of Super Smash Bros. for the Nintendo 64.");
        CHECK(generated_description(Q("gb", "X"), Meta(), Online(), false, "*") == "A fan-made modification for the Game Boy.");
        Meta nm;
        nm.genre = "Fighting"; nm.developer = "HAL Laboratory";
        CHECK(generated_description(Q("n64", "X"), nm, Online()).find("fighting game") != std::string::npos);
        CHECK(system_display_name("wiiu") == "Wii U" && system_display_name("3ds") == "Nintendo 3DS");

        // the cache keeps the source and rev; entries from before the matching fixes are looked up again
        Online c;
        c.status = Online::Ok; c.fetched = 1000; c.description = "d"; c.source = "GameTDB"; c.rev = kCacheRev;
        Online cb;
        CHECK(cache_from_json(cache_to_json(c), &cb) && cb.source == "GameTDB" && cb.rev == kCacheRev && !cache_stale(cb, 1000 + 86400));
        Online old;
        old.status = Online::Ok; old.fetched = 1000;   // ok but empty, written by the old code (rev 0)
        CHECK(cache_stale(old, 1000 + 60));
        old.description = "text";
        CHECK(cache_stale(old, 1000 + 60));             // rev 3: even a result with a description is looked up again (scores, image) ...
        old.rev = 2;
        CHECK(cache_stale(old, 1000 + 60));
        old.rev = kCacheRev;
        CHECK(!cache_stale(old, 1000 + 60) && !cache_stale(old, 1000 + 86400 * 89));   // ... once: the new entry follows the 90-day rule
        old.status = Online::NotFound; old.description.clear(); old.rev = 0;
        CHECK(cache_stale(old, 1000 + 60));
        std::string legacy = "{\"v\":1,\"status\":\"ok\",\"fetched\":5,\"description\":\"hello\",\"url\":\"u\"}";
        CHECK(cache_from_json(legacy, &cb) && cb.source == "Wikipedia" && cb.rev == 0);

        // the background queue: urgent first (newest urgent in front), background keeps arrival order, one entry per name, handled names stay handled
        PrefetchQueue<int> pq;
        CHECK(pq.add("bg1", 1, false) && pq.add("bg2", 2, false) && pq.add("bg3", 3, false));
        CHECK(!pq.add("bg2", 2, false));                  // duplicate ignored
        CHECK(pq.add("u1", 10, true));
        CHECK(pq.add("bg3", 3, true));                    // a waiting background entry becomes urgent and jumps ahead
        CHECK(!pq.add("u1", 10, true));                   // already urgent: keeps its place
        CHECK(pq.size() == 4 && pq.front_urgent());
        auto e1 = pq.pop();
        CHECK(e1.name == "bg3" && e1.urgent);
        CHECK(pq.pop().name == "u1");
        CHECK(!pq.front_urgent());
        CHECK(pq.pop().name == "bg1" && pq.pop().name == "bg2" && pq.empty());
        CHECK(!pq.add("bg1", 1, false) && !pq.add("bg1", 1, true) && pq.handled("bg1"));   // handled this session: not looked up again, even when urgent
        pq.requeue(e1);                                   // offline: back at the end, open again
        CHECK(pq.size() == 1 && !pq.handled("bg3") && !pq.add("bg3", 3, false));
        pq.pop();
        pq.forget("bg3");
        CHECK(pq.add("bg3", 3, true) && pq.size() == 1);
        CHECK(!PrefetchQueue<int>().front_urgent());
    }

    /* ---- release year and statement ranks (synthetic Wikidata answers) ---- */
    {
        auto entity_fetcher = [](const std::string& claims) -> Fetcher {
            return [claims](const std::string& u, std::string* body, int* st) {
                *st = 200;
                if (u.find("action=wbsearchentities") != std::string::npos)
                    *body = "{\"search\":[{\"id\":\"Q9\",\"label\":\"Year Game\",\"match\":{\"text\":\"Year Game\"}}]}";
                else if (u.find("props=claims") != std::string::npos) *body = "{\"entities\":{\"Q9\":{\"claims\":" + claims + "}}}";
                else if (u.find("props=labels") != std::string::npos) *body = "{\"entities\":{}}";
                else { *st = 404; body->clear(); }
                return true;
            };
        };
        auto date = [](const char* t, const char* plat, const char* rank = nullptr) {
            std::string s = "{";
            if (rank) s += std::string("\"rank\":\"") + rank + "\",";
            s += std::string("\"mainsnak\":{\"datavalue\":{\"value\":{\"time\":\"") + t + "\"}}}";
            if (plat) s += std::string(",\"qualifiers\":{\"P400\":[{\"datavalue\":{\"value\":{\"id\":\"") + plat + "\"}}}]}";
            return s + "}";
        };
        const std::string game = "\"P31\":[{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q7889\"}}}}],"
                                 "\"P400\":[{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q182172\"}}}},{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q8079\"}}}}]";
        /* Twilight Princess as Wikidata had it until 2026-11-18: platform-qualified 2006 releases plus a bare year-precision "2005" (the
         * missed GameCube date). The GameCube page said "Released 2005" under a "2006" header. */
        const std::string tp = "{" + game + ",\"P577\":[" + date("+2006-12-02T00:00:00Z", "Q182172") + "," + date("+2006-11-19T00:00:00Z", "Q8079") + "," +
                               date("+2005-00-00T00:00:00Z", nullptr) + "," + date("+2004-01-01T00:00:00Z", "Q182172", "deprecated") + "]}";
        Online yo;
        CHECK(resolve_online(Q("gc", "Year Game"), entity_fetcher(tp), &yo) == ResolveResult::Ok && yo.year == 2006);
        CHECK(resolve_online(Q("wii", "Year Game"), entity_fetcher(tp), &yo) == ResolveResult::Ok && yo.year == 2006);
        const std::string plain = "{" + game + ",\"P577\":[" + date("+2007-03-01T00:00:00Z", nullptr) + "," + date("+2009-01-01T00:00:00Z", "Q8079") + "]}";
        CHECK(resolve_online(Q("gc", "Year Game"), entity_fetcher(plain), &yo) == ResolveResult::Ok && yo.year == 2007);   // nothing for GameCube: the unqualified date
        const std::string other = "{" + game + ",\"P577\":[" + date("+2009-01-01T00:00:00Z", "Q8079") + "]}";
        CHECK(resolve_online(Q("gc", "Year Game"), entity_fetcher(other), &yo) == ResolveResult::Ok && yo.year == 2009);   // only another platform's: still a year
        /* a deprecated platform statement is no platform (Grand Theft Auto VI's cancelled Windows version) */
        const std::string dep = "{\"P31\":[{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q7889\"}}}}],"
                                "\"P400\":[{\"rank\":\"deprecated\",\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q182172\"}}}}]}";
        CHECK(resolve_online(Q("gc", "Year Game"), entity_fetcher(dep), &yo) == ResolveResult::NotFound);
        /* the Xbox Series consoles themselves are accepted too, and an ESRB statement qualified for one of them counts as ours */
        const std::string xs = "{\"P31\":[{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q7889\"}}}}],"
                               "\"P400\":[{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q64513817\"}}}}]}";
        CHECK(resolve_online(Q("xbox", "Year Game"), entity_fetcher(xs), &yo) == ResolveResult::Ok && yo.qid == "Q9");
    }

    /* ---- the review-table parser on synthetic shapes ---- */
    {
        auto has_rating = [](const std::vector<Rating>& v, const std::string& s, const std::string& t) {
            for (const auto& r : v) if (r.source == s) return r.text == t;
            return false;
        };
        auto none_of = [](const std::vector<Rating>& v, const std::string& s) {
            for (const auto& r : v) if (r.source == s) return false;
            return true;
        };
        // one cell, several platforms
        const std::string multi = "{{Video game reviews\n| MC = PS5: 97/100<br>XSXS: 98/100\n}}";
        CHECK(has_rating(parse_review_scores(multi, "xbox"), "Metacritic", "98"));
        CHECK(has_rating(parse_review_scores(multi, "ps2"), "Metacritic", "97"));   // no line for us: the first
        // list templates, "(GC)" labels, a redirect's name
        const std::string lists = "{{VG Reviews|MC={{ubl|GC: 96/100|Wii: 95/100}}|IGN=(GC) 9.5/10<br />(Wii) 9.4/10|GSpot = {{Plainlist|\n* GCN: 8.9/10\n* Wii: 8.8/10}}}}";
        auto lw = parse_review_scores(lists, "wii");
        CHECK(has_rating(lw, "Metacritic", "95") && has_rating(lw, "IGN", "9.4/10") && has_rating(lw, "GameSpot", "8.8/10"));
        auto lg = parse_review_scores(lists, "gc");
        CHECK(has_rating(lg, "Metacritic", "96") && has_rating(lg, "IGN", "9.5/10") && has_rating(lg, "GameSpot", "8.9/10"));
        // what is not a score: a commented-out table, another template, "wikidata", verdicts, a bare outlet number, N/A, column switches,
        // awards, unknown codes, numbers inside a citation
        const std::string odd = "<!-- {{Video game reviews|MC=1/100}} -->{{vgrelease|NA|2001}} text {{Video game reviews<!-- note -->\n"
                                "| MC = wikidata | GSpot = {{Rating|4.5|5}} | IGN = Recommended | 1UP = B+ | EuroG = 8 out of 10 | GI = 9 | Fam = N/A\n"
                                "| rev1 = ''[[Some Site|Some&nbsp;Site]]'' | rev1Score = '''9/10''' | OC = 85 average<ref>{{cite web|title=Top 10/10}}</ref>\n"
                                "| NGC = true | state = expanded | award1 = Best | award1Pub = X | ZZZ = 9/10 }}";
        CHECK(review_templates(odd).size() == 1);
        auto ov = parse_review_scores(odd, "gc");
        CHECK(has_rating(ov, "GameSpot", "4.5/5") && has_rating(ov, "1Up.com", "B+") && has_rating(ov, "Eurogamer", "8/10"));
        CHECK(has_rating(ov, "Some Site", "9/10") && has_rating(ov, "OpenCritic", "85"));
        CHECK(none_of(ov, "Metacritic") && none_of(ov, "IGN") && none_of(ov, "Game Informer") && none_of(ov, "Famitsu") && none_of(ov, "NGC Magazine") && ov.size() == 5);
        // panels and aggregates
        auto pv = parse_review_scores("{{Video game reviews|Fam = 9/10, 9/10, 8/10, 9/10|EGM = 8/10, 8.5/10, 9/10|GR = 76.65%|MC = 76%}}", "n64");
        CHECK(has_rating(pv, "Famitsu", "35/40") && has_rating(pv, "Electronic Gaming Monthly", "8.5/10") && has_rating(pv, "GameRankings", "77%") &&
              has_rating(pv, "Metacritic", "76"));
        // several tables: the one with a column for our platform, else the first
        const std::string two = "{{Video game reviews|MC = 80/100}}\n{{Video game reviews|NS = true|MC_NS = 88/100|MC_PS4 = 85/100}}";
        CHECK(review_templates(two).size() == 2);
        CHECK(has_rating(parse_review_scores(two, "switch"), "Metacritic", "88") && has_rating(parse_review_scores(two, "n64"), "Metacritic", "80"));
        // malformed input never throws or loops
        CHECK(parse_review_scores("", "n64").empty() && parse_review_scores("{{Video game reviews|MC=9", "n64").empty());
        CHECK(parse_review_scores("{{Video game reviews|MC=<ref>unterminated", "n64").empty());
        std::string deep = "90/100";
        for (int i = 0; i < 12; ++i) deep = "{{nowrap|" + deep + "}}";
        CHECK(parse_review_scores("{{Video game reviews|MC=" + deep + "}}", "n64").empty());   // past the nesting cap: nothing, no recursion blow-up
        CHECK(has_rating(parse_review_scores("{{Video game reviews|MC={{nowrap|90/100}}}}", "n64"), "Metacritic", "90"));
        CHECK(review_source_name("NLife") == "Nintendo Life" && review_source_name("gspot") == "GameSpot" && review_source_name("OC") == "OpenCritic" &&
              review_source_name("Zzz").empty());
        // merging: the table wins, Wikidata fills in, one entry per outlet
        auto mg = merge_ratings({{"Metacritic", "94"}, {"GamesRadar+", "5/5"}}, {{"Metacritic", "93"}, {"OpenCritic", "90"}, {"OpenCritic", "95%"}, {"GamesRadar", "4/5"}, {"", "1"}});
        CHECK(mg.size() == 3 && mg[0].text == "94" && mg[1].source == "GamesRadar+" && mg[2].source == "OpenCritic" && mg[2].text == "90");
        // colours
        CHECK(std::fabs(score_fraction("IGN", "9.5/10") - 0.95) < 1e-9 && std::fabs(score_fraction("GameRankings", "96%") - 0.96) < 1e-9);
        CHECK(score_fraction("1Up.com", "A+") > 0.9 && score_fraction("1Up.com", "C") < 0.75 && score_fraction("1Up.com", "F") < 0.5);
        CHECK(std::fabs(score_fraction("Famitsu", "36") - 0.9) < 1e-9 && std::fabs(score_fraction("Edge", "8") - 0.8) < 1e-9 &&
              std::fabs(score_fraction("Metacritic", "94") - 0.94) < 1e-9);
        CHECK(score_fraction("Eurogamer", "Essential") < 0 && score_fraction("X", "") < 0);
        // lead image
        CHECK(clean_image_url("https://upload.wikimedia.org/wikipedia/en/4/46/Grand_Theft_Auto_VI.png?utm_source=en.wikipedia.org&utm_campaign=api") ==
              "https://upload.wikimedia.org/wikipedia/en/4/46/Grand_Theft_Auto_VI.png");
        CHECK(clean_image_url("https://upload.wikimedia.org/a/Box.JPG") == "https://upload.wikimedia.org/a/Box.JPG" && !clean_image_url("https://x/a.jpeg").empty() &&
              !clean_image_url("https://x/a.webp").empty());
        CHECK(clean_image_url("https://upload.wikimedia.org/a/Logo.svg").empty());
        CHECK(clean_image_url("https://thumb.wikimedia.org/wikipedia/en/thumb/2/2d/Nintendo_64_%28logo%29.svg/500px-Nintendo_64_%28logo%29.svg.png?x=1").empty());   // a rasterised SVG
        CHECK(clean_image_url("http://upload.wikimedia.org/a/Box.png").empty() && clean_image_url("https://x/a.gif").empty() && clean_image_url("").empty());
        /* the summary's image: original unless it is huge (then the thumbnail), never an SVG logo */
        auto img_fetcher = [](const std::string& summary) -> Fetcher {
            return [summary](const std::string& u, std::string* body, int* st) {
                *st = 200;
                if (u.find("action=wbsearchentities") != std::string::npos)
                    *body = "{\"search\":[{\"id\":\"Q9\",\"label\":\"Img Game\",\"match\":{\"text\":\"Img Game\"}}]}";
                else if (u.find("props=claims") != std::string::npos)
                    *body = "{\"entities\":{\"Q9\":{\"claims\":{\"P31\":[{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q7889\"}}}}],"
                            "\"P400\":[{\"mainsnak\":{\"datavalue\":{\"value\":{\"id\":\"Q184839\"}}}}]},\"sitelinks\":{\"enwiki\":{\"title\":\"Img Game\"}}}}}";
                else if (u.find("page/summary") != std::string::npos) *body = summary;
                else { *st = 404; body->clear(); }   // labels, wikitext
                return true;
            };
        };
        Online io;
        CHECK(resolve_online(Q("n64", "Img Game"), img_fetcher("{\"type\":\"standard\",\"extract\":\"x\",\"originalimage\":{\"source\":\"https://u/Big.jpg\",\"width\":4000,\"height\":3000},"
                                                               "\"thumbnail\":{\"source\":\"https://u/330px-Big.jpg\",\"width\":330,\"height\":248}}"), &io) == ResolveResult::Ok);
        CHECK(io.image_url == "https://u/330px-Big.jpg" && io.image_w == 330 && io.ratings.empty());   // 404 wikitext: no scores, still Ok
        CHECK(resolve_online(Q("n64", "Img Game"), img_fetcher("{\"type\":\"standard\",\"extract\":\"x\",\"originalimage\":{\"source\":\"https://u/Logo.svg\",\"width\":300,\"height\":200},"
                                                               "\"thumbnail\":{\"source\":\"https://u/Logo.svg/330px-Logo.svg.png\",\"width\":330,\"height\":220}}"), &io) == ResolveResult::Ok);
        CHECK(io.image_url.empty() && io.image_w == 0);
        CHECK(resolve_online(Q("n64", "Img Game"), img_fetcher("{\"type\":\"disambiguation\",\"extract\":\"x\",\"originalimage\":{\"source\":\"https://u/A.jpg\"}}"), &io) == ResolveResult::Ok);
        CHECK(io.image_url.empty() && io.description.empty());
        /* the wikitext request failing is a network error like the others (retried later, not cached without scores) */
        Fetcher wt_down = [&](const std::string& u, std::string* b, int* st) {
            if (u.find("prop=revisions") != std::string::npos) { *st = 503; b->clear(); return true; }
            return img_fetcher("{\"type\":\"standard\",\"extract\":\"x\"}")(u, b, st);
        };
        CHECK(resolve_online(Q("n64", "Img Game"), wt_down, &io) == ResolveResult::NetworkError);
    }

    if (g_fail) { std::printf("%d check(s) failed\n", g_fail); return 1; }
    std::printf("hub_gameinfo_test: all passed (%zu games in the bundle)\n", n);
    return 0;
}
