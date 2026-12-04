#include "gameinfo.h"
#include "json.h"
#include "gametdb.h"
#include "u8file.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <sstream>

namespace gameinfo {

namespace {

char fold_latin1(unsigned c) {   // U+00C0..U+00FF -> base letter, 0 = none
    static const char* m = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    if (c < 0xC0 || c > 0xFF) return 0;
    char r = m[c - 0xC0];
    return (r == '*' || r == '/') ? 0 : r;
}

std::string lower_ascii(const std::string& s) {
    std::string o = s;
    for (auto& c : o) c = (char)std::tolower((unsigned char)c);
    return o;
}

/* Words of a title, lowercase ASCII, accents folded. */
std::vector<std::string> words_of(const std::string& s) {
    std::vector<std::string> w;
    std::string cur;
    auto flush = [&] { if (!cur.empty()) { w.push_back(cur); cur.clear(); } };
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0xC3 && i + 1 < s.size()) {
            char f = fold_latin1(0xC0 + ((unsigned char)s[i + 1] - 0x80));
            ++i;
            if (f) cur += (char)std::tolower((unsigned char)f); else flush();
        } else if (c == '&') { flush(); w.push_back("and"); }
        else if (c == '\'' || c == 0x27) { /* apostrophe joins: "Link's" -> "links" */ }
        else if (c >= 0x80) { flush(); while (i + 1 < s.size() && ((unsigned char)s[i + 1] & 0xC0) == 0x80) ++i; }
        else if (std::isalnum(c)) cur += (char)std::tolower(c);
        else flush();
    }
    flush();
    return w;
}

std::string url_enc(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') o += (char)c;
        else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
    }
    return o;
}

std::string join_ids(const std::vector<std::string>& ids) {
    std::string o;
    for (size_t i = 0; i < ids.size(); ++i) { if (i) o += "%7C"; o += ids[i]; }
    return o;
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> v;
    size_t p = 0;
    while (true) {
        size_t q = s.find(sep, p);
        v.push_back(s.substr(p, q == std::string::npos ? std::string::npos : q - p));
        if (q == std::string::npos) break;
        p = q + 1;
    }
    return v;
}

int to_int(const std::string& s) { return s.empty() ? 0 : std::atoi(s.c_str()); }

}  // namespace

std::vector<std::string> title_variants(const Query& q) {
    std::vector<std::string> out;
    auto add = [&](const std::string& t) {
        if (t.empty()) return;
        std::string n = normalize(t);
        if (n.empty()) return;
        for (const auto& w : out) if (normalize(w) == n) return;
        out.push_back(t);
    };
    auto add_forms = [&](const std::string& t) {
        add(t);
        /* short forms the library uses ("Zelda: The Wind Waker") -> the full title Wikidata labels */
        std::string l = lower_ascii(t);
        if (l.rfind("zelda:", 0) == 0) add("The Legend of Zelda:" + t.substr(6));
        else if (l.rfind("zelda ", 0) == 0) add("The Legend of Zelda " + t.substr(6));
        else if (l.rfind("legend of zelda", 0) == 0) add("The " + t);
    };
    for (const std::string& t : {q.alt_title, clean_title(q.title)}) {
        if (t.empty()) continue;
        add_forms(t);
        /* "Name (Platform)" disambiguators and trailing editions fall back to the base game's entry */
        std::string l = lower_ascii(t);
        for (const char* suf : {" master quest", " (gamecube)", " (wii)"}) {
            size_t n = std::strlen(suf);
            if (l.size() > n && l.compare(l.size() - n, n, suf) == 0) add_forms(t.substr(0, t.size() - n));
        }
    }
    return out;
}

std::string normalize(const std::string& title) {
    std::vector<std::string> w = words_of(title);
    std::string o;
    for (size_t i = 0; i < w.size(); ++i) {
        if (w[i] == "version") continue;
        if (i == 0 && w[i] == "the" && w.size() > 1) continue;
        o += w[i];
    }
    return o;
}

std::string normalize_serial(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c == '.') continue;
        o += (c == '_') ? '-' : (char)std::toupper(c);
    }
    return o;
}

std::string clean_title(const std::string& s) {
    std::string o;
    int depth = 0;
    for (char c : s) {
        if (c == '(' || c == '[') ++depth;
        else if ((c == ')' || c == ']') && depth > 0) --depth;
        else if (!depth) o += c;
    }
    auto trim = [](std::string& t) {
        while (!t.empty() && std::isspace((unsigned char)t.back())) t.pop_back();
        size_t a = 0;
        while (a < t.size() && std::isspace((unsigned char)t[a])) ++a;
        t.erase(0, a);
    };
    trim(o);
    for (const char* art : {", The", ", A", ", An"}) {
        size_t n = std::string(art).size();
        size_t p = o.find(art);
        if (p != std::string::npos && (p + n == o.size() || o.compare(p + n, 3, " - ") == 0 || o.compare(p + n, 2, ": ") == 0)) {
            std::string rest = o.substr(p + n);
            o = std::string(art + 2) + " " + o.substr(0, p) + rest;
            break;
        }
    }
    for (size_t p; (p = o.find(" - ")) != std::string::npos;) o.replace(p, 3, ": ");
    trim(o);
    return o;
}

/* ============================ offline db ============================ */

size_t Db::load(const std::string& tsv) {
    rows_.clear();
    by_serial_.clear();
    by_title_.clear();
    std::istringstream in(tsv);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f = split(line, '\t');
        if (f.size() < 12) continue;
        Row r;
        r.sys = f[0];
        r.title = f[1];
        r.dev = f[3]; r.pub = f[4]; r.genre = f[5];
        r.year = to_int(f[6]); r.month = to_int(f[7]); r.players = to_int(f[8]);
        r.esrb = f[9]; r.famitsu = to_int(f[10]); r.edge = to_int(f[11]);
        size_t idx = rows_.size();
        rows_.push_back(r);
        for (const std::string& s : split(f[2], ','))
            if (!s.empty()) by_serial_.emplace(r.sys + "|" + normalize_serial(s), idx);
        by_title_.emplace(r.sys + "|" + normalize(r.title), idx);
    }
    return rows_.size();
}

Meta Db::to_meta(const Row& r, bool by_serial) const {
    Meta m;
    m.found = true;
    m.by_serial = by_serial;
    m.title = r.title; m.developer = r.dev; m.publisher = r.pub; m.genre = r.genre; m.esrb = r.esrb;
    m.year = r.year; m.month = r.month; m.players = r.players; m.famitsu = r.famitsu; m.edge = r.edge;
    return m;
}

Meta Db::lookup(const Query& q) const {
    std::vector<std::string> systems{q.system};
    if (q.system == "gbc") systems.push_back("gb");
    else if (q.system == "gb") systems.push_back("gbc");
    if (!q.serial.empty()) {
        std::string ns = normalize_serial(q.serial);
        for (const auto& s : systems) {
            auto it = by_serial_.find(s + "|" + ns);
            if (it != by_serial_.end()) return to_meta(rows_[it->second], true);
        }
    }
    for (const std::string& t : {q.alt_title, q.title, clean_title(q.title)}) {
        if (t.empty()) continue;
        std::string n = normalize(t);
        if (n.empty()) continue;
        for (const auto& s : systems) {
            auto it = by_title_.find(s + "|" + n);
            if (it != by_title_.end()) return to_meta(rows_[it->second], false);
        }
    }
    return Meta();
}

const Db& shared_db(const std::string& dir) {
    static Db db;
    static std::once_flag once;
    std::call_once(once, [&] {
        std::string path = dir + "gameinfo.tsv";
        std::string t;
        if (u8file::slurp(path, &t)) db.load(t);
    });
    return db;
}

/* ============================ online ============================ */

std::string platform_qid(const std::string& s) {
    if (s == "n64") return "Q184839";
    if (s == "gc") return "Q182172";
    if (s == "wii") return "Q8079";
    if (s == "gba") return "Q188642";
    if (s == "gb") return "Q186437";
    if (s == "gbc") return "Q203992";
    if (s == "nds") return "Q170323";
    if (s == "3ds") return "Q203597";
    if (s == "wiiu") return "Q56942";
    if (s == "ps1") return "Q10677";
    if (s == "ps2") return "Q10680";
    if (s == "psp") return "Q170325";
    if (s == "switch") return "Q19610114";
    if (s == "nes") return "Q172742";
    if (s == "snes") return "Q183259";
    if (s == "xbox") return "Q98973368";   // "Xbox Series X and Series S" (the family item games list in P400, e.g. Grand Theft Auto VI)
    return "";
}

std::vector<std::string> platform_qids(const std::string& system) {
    std::vector<std::string> v;
    std::string p = platform_qid(system);
    if (!p.empty()) v.push_back(p);
    if (system == "switch") v.push_back("Q122761124");   // Nintendo Switch 2
    if (system == "xbox") {   // some items name the console instead of the family (both are "part of" Q98973368); checked live 2026-12-04
        v.push_back("Q64513817");   // Xbox Series X
        v.push_back("Q98967383");   // Xbox Series S
    }
    return v;
}

std::string url_search(const std::string& text) {
    return "https://www.wikidata.org/w/api.php?action=wbsearchentities&search=" + url_enc(text) +
           "&language=en&uselang=en&type=item&limit=8&format=json";
}
std::string url_entities(const std::vector<std::string>& ids) {
    return "https://www.wikidata.org/w/api.php?action=wbgetentities&ids=" + join_ids(ids) +
           "&props=claims%7Csitelinks%7Clabels&languages=en&sitefilter=enwiki&format=json";
}
std::string url_labels(const std::vector<std::string>& ids) {
    /* languagefallback: many companies now carry only a "mul" (default for all languages) label, e.g. Rockstar Games (Q94912); without
     * the fallback Grand Theft Auto VI had no developer. The answer still comes as labels.en (with "for-language"). */
    return "https://www.wikidata.org/w/api.php?action=wbgetentities&ids=" + join_ids(ids) +
           "&props=labels&languages=en&languagefallback=1&format=json";
}
std::string url_summary(const std::string& wiki_title) {
    std::string t = wiki_title;
    for (auto& c : t) if (c == ' ') c = '_';
    return "https://en.wikipedia.org/api/rest_v1/page/summary/" + url_enc(t);
}
std::string url_wikitext(const std::string& wiki_title) {
    /* The whole article (a section would need a second request for its number). ~100-200 KB raw; gameinfo_net asks for gzip. */
    return "https://en.wikipedia.org/w/api.php?action=query&prop=revisions&rvprop=content&rvslots=main&format=json&formatversion=2"
           "&redirects=1&titles=" + url_enc(wiki_title);
}

namespace {

const json::Value* path(const json::Value& v, std::initializer_list<const char*> keys) {
    const json::Value* p = &v;
    for (const char* k : keys) { p = p->get(k); if (!p) return nullptr; }
    return p;
}

/* Statements of one property: each has a datavalue (id string or raw value) and platform qualifiers (P400). */
struct Stmt { std::string id, str; std::vector<std::string> platforms, sources; };

std::vector<Stmt> statements(const json::Value& claims, const char* prop) {
    std::vector<Stmt> out;
    const json::Value* arr = claims.get(prop);
    if (!arr || !arr->is_array()) return out;
    for (const auto& c : arr->a) {
        /* Deprecated = known to be wrong or withdrawn (Grand Theft Auto VI keeps its slipped 2025 / May 2026 dates and a cancelled
         * Windows platform that way): never a fact to show or match on. */
        if (c.str("rank") == "deprecated") continue;
        Stmt s;
        const json::Value* dv = path(c, {"mainsnak", "datavalue", "value"});
        if (!dv) continue;
        if (dv->is_object()) s.id = dv->str("id"); else if (dv->is_string()) s.str = dv->s;
        if (dv->is_object() && s.id.empty()) s.str = dv->str("time");
        auto quals = [&](const char* qp, std::vector<std::string>* dst) {
            const json::Value* q = path(c, {"qualifiers", qp});
            if (!q || !q->is_array()) return;
            for (const auto& x : q->a) {
                const json::Value* v = path(x, {"datavalue", "value"});
                if (v && v->is_object()) dst->push_back(v->str("id"));
            }
        };
        quals("P400", &s.platforms);
        quals("P447", &s.sources);
        out.push_back(s);
    }
    return out;
}

bool on_any(const Stmt& s, const std::vector<std::string>& plats) {
    for (const auto& p : s.platforms)
        if (std::find(plats.begin(), plats.end(), p) != plats.end()) return true;
    return false;
}

/* Statements that apply to our platform (any item accepted for the system: Switch / Switch 2, the Xbox Series family / X / S): qualified
 * for it, else unqualified. Statements qualified for another platform are dropped. */
std::vector<Stmt> for_platform(const std::vector<Stmt>& v, const std::vector<std::string>& plats) {
    std::vector<Stmt> exact, plain;
    for (const auto& s : v) {
        if (s.platforms.empty()) plain.push_back(s);
        else if (on_any(s, plats)) exact.push_back(s);
    }
    return exact.empty() ? plain : exact;
}

int year_of(const std::string& t) {   // "+2001-11-24T00:00:00Z"
    size_t i = 0;
    while (i < t.size() && (t[i] == '+' || t[i] == '-')) ++i;
    return std::atoi(t.c_str() + i);
}

std::string cap(std::string s) {
    if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
    return s;
}

std::string esrb_letter(const std::string& label) {
    std::string l = lower_ascii(label);
    if (l == "everyone") return "E";
    if (l.rfind("everyone 10", 0) == 0) return "E10+";
    if (l == "teen") return "T";
    if (l.rfind("mature", 0) == 0) return "M";
    if (l.rfind("adults only", 0) == 0) return "AO";
    if (l == "early childhood") return "EC";
    if (l == "kids to adults") return "K-A";   // the pre-1998 name of E (Super Mario 64)
    if (l == "rating pending") return "";
    return label;
}

std::string short_score(std::string v) {
    if (v.size() > 4 && v.compare(v.size() - 4, 4, "/100") == 0) v.resize(v.size() - 4);
    return v;
}

bool get_json(const Fetcher& f, const std::string& url, json::Value* out, bool* net_err) {
    std::string body;
    int st = 0;
    if (!f(url, &body, &st) || st == 429 || st >= 500 || st == 0) { *net_err = true; return false; }
    if (st != 200) return false;
    return json::parse(body, out);
}

}  // namespace

ResolveResult resolve_online(const Query& q, const Fetcher& fetch, Online* out) {
    *out = Online();
    const std::vector<std::string> plats = platform_qids(q.system);
    if (plats.empty()) { out->status = Online::NotFound; return ResolveResult::NotFound; }

    const std::vector<std::string> wants = title_variants(q);
    bool net_err = false;
    std::string qid, label;
    json::Value ent;   // the matched entity
    for (const std::string& want : wants) {
        std::string wn = normalize(want);
        json::Value sr;
        if (!get_json(fetch, url_search(want), &sr, &net_err)) {
            if (net_err) return ResolveResult::NetworkError;
            continue;
        }
        std::vector<std::string> cands;
        const json::Value* arr = sr.get("search");
        if (arr && arr->is_array())
            for (const auto& s : arr->a) {
                if (normalize(s.str("label")) != wn && normalize(path(s, {"match", "text"}) ? path(s, {"match", "text"})->s : "") != wn) continue;
                std::string id = s.str("id");
                if (!id.empty() && cands.size() < 5) cands.push_back(id);
            }
        if (cands.empty()) continue;
        json::Value er;
        if (!get_json(fetch, url_entities(cands), &er, &net_err)) {
            if (net_err) return ResolveResult::NetworkError;
            continue;
        }
        const json::Value* ents = er.get("entities");
        if (!ents) continue;
        for (const std::string& id : cands) {   // search order = relevance
            const json::Value* e = ents->get(id);
            const json::Value* cl = e ? e->get("claims") : nullptr;
            if (!cl) continue;
            bool game = false, onplat = false;
            for (const auto& s : statements(*cl, "P31")) if (s.id == "Q7889") game = true;
            for (const auto& s : statements(*cl, "P400"))
                for (const std::string& pq : plats) if (s.id == pq) onplat = true;
            if (game && onplat) { qid = id; ent = *e; break; }
        }
        if (!qid.empty()) break;
    }
    if (qid.empty()) { out->status = Online::NotFound; return ResolveResult::NotFound; }

    out->qid = qid;
    if (const json::Value* l = path(ent, {"labels", "en", "value"})) out->label = l->s;
    std::string wiki_title;
    if (const json::Value* t = path(ent, {"sitelinks", "enwiki", "title"})) wiki_title = t->s;
    const json::Value& cl = *ent.get("claims");

    // Statements we need labels for.
    std::set<std::string> need;
    auto first_ids = [&](const char* prop, size_t n) {
        std::vector<std::string> v;
        for (const auto& s : statements(cl, prop)) if (!s.id.empty() && v.size() < n) { v.push_back(s.id); need.insert(s.id); }
        return v;
    };
    std::vector<std::string> dev = first_ids("P178", 2), pub = first_ids("P123", 2), gen = first_ids("P136", 2);
    auto esrb = for_platform(statements(cl, "P852"), plats), pegi = for_platform(statements(cl, "P908"), plats);
    std::string esrb_id = esrb.empty() ? "" : esrb[0].id, pegi_id = pegi.empty() ? "" : pegi[0].id;
    if (!esrb_id.empty()) need.insert(esrb_id);
    if (!pegi_id.empty()) need.insert(pegi_id);
    struct Score { std::string value, src; };
    std::vector<Score> scores;
    for (const auto& s : for_platform(statements(cl, "P444"), plats)) {
        if (s.str.empty()) continue;
        Score sc{short_score(s.str), s.sources.empty() ? "" : s.sources[0]};
        if (!sc.src.empty()) need.insert(sc.src);
        scores.push_back(sc);
    }
    /* Release year: the earliest date released ON OUR PLATFORM, else the earliest unqualified one, else the earliest at all. Taking the
     * earliest of every statement showed "Released 2005" for Twilight Princess (GameCube, December 2006): the item carried a bare
     * year-precision "2005" (the original, never-met GameCube date) next to the platform-qualified 2006 releases. */
    {
        int y_ours = 0, y_plain = 0, y_any = 0;
        auto keep_min = [](int* dst, int y) { if (*dst == 0 || y < *dst) *dst = y; };
        for (const auto& s : statements(cl, "P577")) {
            const int y = year_of(s.str);
            if (y <= 1970) continue;
            keep_min(&y_any, y);
            if (s.platforms.empty()) keep_min(&y_plain, y);
            else if (on_any(s, plats)) keep_min(&y_ours, y);
        }
        out->year = y_ours ? y_ours : y_plain ? y_plain : y_any;
    }
    std::map<std::string, std::string> names;
    if (!need.empty()) {
        std::vector<std::string> ids(need.begin(), need.end());
        if (ids.size() > 50) ids.resize(50);
        json::Value lr;
        if (!get_json(fetch, url_labels(ids), &lr, &net_err)) { if (net_err) return ResolveResult::NetworkError; }
        else if (const json::Value* es = lr.get("entities"))
            for (const auto& kv : es->o) if (const json::Value* v = path(kv.second, {"labels", "en", "value"})) names[kv.first] = v->s;
    }
    auto nm = [&](const std::string& id) { auto it = names.find(id); return it == names.end() ? std::string() : it->second; };
    auto join = [&](const std::vector<std::string>& ids) {
        std::string o;
        for (const auto& id : ids) { std::string n = nm(id); if (n.empty()) continue; if (!o.empty()) o += ", "; o += n; }
        return o;
    };
    out->developer = join(dev);
    out->publisher = join(pub);
    out->genre = cap(join(gen));
    if (!esrb_id.empty()) out->esrb = esrb_letter(nm(esrb_id));
    if (!pegi_id.empty()) out->pegi = nm(pegi_id);
    std::vector<Rating> wikidata_scores;
    for (const auto& sc : scores) wikidata_scores.push_back({sc.src.empty() ? "Score" : nm(sc.src), sc.value});
    wikidata_scores.erase(std::remove_if(wikidata_scores.begin(), wikidata_scores.end(), [](const Rating& r) { return r.source.empty(); }), wikidata_scores.end());

    std::vector<Rating> article_scores;
    if (!wiki_title.empty()) {
        std::string body;
        int st = 0;
        if (!fetch(url_summary(wiki_title), &body, &st) || st == 429 || st >= 500) return ResolveResult::NetworkError;
        json::Value sm;
        bool article = false;
        if (st == 200 && json::parse(body, &sm) && sm.str("type") == "standard") {
            article = true;
            std::string item = sm.str("wikibase_item");
            /* The enwiki sitelink of the matched item is authoritative even when the page it names is a redirect to a shared article
             * (Pokemon Black -> "Pokemon Black and White"), whose own wikibase item differs. */
            (void)item;
            out->description = sm.str("extract");
            out->source = "Wikipedia";
            if (const json::Value* u = path(sm, {"content_urls", "desktop", "page"})) out->page_url = u->s;
            /* Lead image = the infobox image = the box art for a game. The full-size file is small for these (non-free covers are kept
             * low resolution, ~250-400 px wide); a free photo can be huge, so past 1600 px the ~330 px thumbnail is enough. */
            auto take = [&](const char* key) {
                const json::Value* im = sm.get(key);
                if (!im || !im->is_object()) return false;
                std::string u = clean_image_url(im->str("source"));
                if (u.empty()) return false;
                out->image_url = u;
                out->image_w = (int)im->i64("width");
                out->image_h = (int)im->i64("height");
                return true;
            };
            const json::Value* orig = sm.get("originalimage");
            const bool huge = orig && orig->i64("width") > 1600 && sm.get("thumbnail");
            if (huge || !take("originalimage")) take("thumbnail");
        }
        /* The review table lives in the article body: one more request, only for a real article (not a missing page or a
         * disambiguation). Same rules as the others: no answer or 429 / 5xx -> NetworkError, so the whole lookup is retried later
         * instead of caching a result without scores for 90 days; 404 / a missing page -> no scores. */
        if (article) {
            json::Value wr;
            if (!get_json(fetch, url_wikitext(wiki_title), &wr, &net_err)) {
                if (net_err) return ResolveResult::NetworkError;
            } else if (const json::Value* pages = path(wr, {"query", "pages"}); pages && pages->is_array() && !pages->a.empty()) {
                const json::Value& pg = pages->a[0];
                const json::Value* revs = pg.get("revisions");
                const json::Value* content = revs && revs->is_array() && !revs->a.empty() ? path(revs->a[0], {"slots", "main", "content"}) : nullptr;
                if (content && content->is_string()) article_scores = parse_review_scores(content->s, q.system);
            }
        }
    }
    /* One chip per outlet: the article's table (it names the outlet and gives the score for OUR platform) wins over Wikidata, whose
     * P444 is rarely filled and often has two OpenCritic metrics. */
    out->ratings = merge_ratings(article_scores, wikidata_scores);
    out->status = Online::Ok;
    return ResolveResult::Ok;
}

std::string cache_name(const Query& q) {
    std::string n = normalize(q.alt_title.empty() ? clean_title(q.title) : q.alt_title);
    if (n.size() > 80) n.resize(80);
    if (n.empty()) n = "untitled";
    return q.system + "_" + n + ".json";
}

std::string cache_to_json(const Online& o) {
    json::Value v = json::make_object();
    auto put = [&](const char* k, json::Value x) { v.o.emplace_back(k, std::move(x)); };
    put("v", json::make_int(1));
    put("status", json::make_string(o.status == Online::Ok ? "ok" : o.status == Online::NotFound ? "none" : "unknown"));
    put("fetched", json::make_int(o.fetched));
    put("qid", json::make_string(o.qid));
    put("label", json::make_string(o.label));
    put("description", json::make_string(o.description));
    put("url", json::make_string(o.page_url));
    put("source", json::make_string(o.source));
    put("rev", json::make_int(o.rev));
    put("esrb", json::make_string(o.esrb));
    put("pegi", json::make_string(o.pegi));
    put("developer", json::make_string(o.developer));
    put("publisher", json::make_string(o.publisher));
    put("genre", json::make_string(o.genre));
    put("year", json::make_int(o.year));
    put("image", json::make_string(o.image_url));
    put("image_w", json::make_int(o.image_w));
    put("image_h", json::make_int(o.image_h));
    json::Value ra = json::make_array();
    for (const auto& r : o.ratings) {
        json::Value p = json::make_array();
        p.a.push_back(json::make_string(r.source));
        p.a.push_back(json::make_string(r.text));
        ra.a.push_back(p);
    }
    put("ratings", ra);
    return json::stringify(v);
}

bool cache_from_json(const std::string& text, Online* o) {
    json::Value v;
    if (!json::parse(text, &v) || !v.is_object() || v.i64("v") != 1) return false;
    *o = Online();
    std::string st = v.str("status");
    o->status = st == "ok" ? Online::Ok : st == "none" ? Online::NotFound : Online::Unknown;
    o->fetched = v.i64("fetched");
    o->qid = v.str("qid"); o->label = v.str("label"); o->description = v.str("description"); o->page_url = v.str("url"); o->source = v.str("source"); o->rev = (int)v.i64("rev");
    if (o->source.empty() && !o->description.empty()) o->source = "Wikipedia";
    o->esrb = v.str("esrb"); o->pegi = v.str("pegi"); o->developer = v.str("developer"); o->publisher = v.str("publisher");
    o->genre = v.str("genre"); o->year = (int)v.i64("year");
    o->image_url = clean_image_url(v.str("image"));   // a hand-edited / foreign file cannot smuggle a non-https or SVG URL to the art loader
    if (!o->image_url.empty()) { o->image_w = (int)v.i64("image_w"); o->image_h = (int)v.i64("image_h"); }
    if (const json::Value* ra = v.get("ratings"); ra && ra->is_array())
        for (const auto& p : ra->a) if (p.is_array() && p.a.size() == 2) o->ratings.push_back({p.a[0].s, p.a[1].s});
    return true;
}

bool cache_stale(const Online& o, int64_t now) {
    const int64_t day = 86400;
    /* Written by older code: looked up again once, whatever it holds (rev 3 added the review table, the lead image, Xbox Series and the
     * platform's own release year). The new entry carries kCacheRev, so this never repeats; the worker leaves a result it could not
     * fetch (network error) unwritten, and a game waiting for its GameTDB database is written with rev 0 on purpose. */
    if (o.rev < kCacheRev) return true;
    if (o.status == Online::Ok) return now - o.fetched > 90 * day;
    if (o.status == Online::NotFound) return now - o.fetched > 7 * day;
    return true;
}

/* ============================ review scores from the article's wikitext ============================ */
/* The {{Video game reviews}} table of an English Wikipedia game article (Module:Video game reviews), read straight from the wikitext.
 * Wikidata's P444 is filled for few games; nearly every game article has this table. Real-world shapes handled (fixtures from Super
 * Mario 64, Twilight Princess, Donkey Kong Bananza, Grand Theft Auto VI, Melee, Emerald in testdata/gameinfo):
 *   | MC = 94/100<ref>...</ref>                       single platform
 *   | MC_NGC = 96/100{{efn|...}}<ref ...>               multi-platform columns (the module's "code_PLATFORM" form)
 *   | GSpot = 9.4/10 (N64),<ref/><br /> 8/10 (Wii)     several versions in one cell
 *   | Fam = 10/10, 9/10, 9/10, 10/10{{efn|...}}         a reviewer panel
 *   | rev1 = ''[[Digitiser]]'' / | rev1Score = 96%     custom outlets (aggN / aggNScore for custom aggregates)
 *   | Edge = <!-- 10/10<ref ...> -->                     commented out = absent */

namespace {

bool starts_at(const std::string& s, size_t i, const char* lit) {
    const size_t n = std::strlen(lit);
    return s.size() >= i + n && s.compare(i, n, lit) == 0;
}

bool starts_at_ci(const std::string& s, size_t i, const char* lit) {
    const size_t n = std::strlen(lit);
    if (s.size() < i + n) return false;
    for (size_t k = 0; k < n; ++k)
        if (std::tolower((unsigned char)s[i + k]) != std::tolower((unsigned char)lit[k])) return false;
    return true;
}

size_t find_ci(const std::string& s, const char* lit, size_t from) {
    for (size_t i = from; i < s.size(); ++i) if (starts_at_ci(s, i, lit)) return i;
    return std::string::npos;
}

std::string trim_ws(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

/* "Video_game  Reviews " / "Template:VG reviews" -> "video game reviews" / "vg reviews" */
std::string template_key(const std::string& name) {
    std::string o;
    for (char c : name) {
        char d = (c == '_' || std::isspace((unsigned char)c)) ? ' ' : (char)std::tolower((unsigned char)c);
        if (d == ' ' && (o.empty() || o.back() == ' ')) continue;
        o += d;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    if (o.rfind("template:", 0) == 0) o = trim_ws(o.substr(9));
    return o;
}

bool is_reviews_template(const std::string& key) {
    /* the template and its redirects (Special:WhatLinksHere, 2026-12): "Video game awards" / "VG Awards" are redirects too but hold
     * no scores */
    static const char* names[] = {"video game reviews", "video game review", "vg reviews", "vgreviews", "vg reception",
                                  "video game multiple platforms reviews", "video game multiple console reviews", "scores vg", "scores cvg"};
    for (const char* n : names) if (key == n) return true;
    return false;
}

size_t comment_end(const std::string& s, size_t i) {   // i at "<!--": index after its "-->" (an unclosed comment runs to the end)
    size_t e = s.find("-->", i + 4);
    return e == std::string::npos ? s.size() : e + 3;
}

std::string strip_comments(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (starts_at(s, i, "<!--")) { i = comment_end(s, i); continue; }
        o += s[i++];
    }
    return o;
}

/* Index just past the "}}" that closes the template opening at i, skipping comments (a "}}" in a comment closes nothing); npos when
 * the text ends first. */
size_t template_end(const std::string& s, size_t i) {
    int depth = 0;
    for (size_t j = i; j < s.size();) {
        if (starts_at(s, j, "<!--")) { j = comment_end(s, j); continue; }
        if (starts_at(s, j, "{{")) { ++depth; j += 2; continue; }
        if (starts_at(s, j, "}}")) {
            j += 2;
            if (--depth == 0) return j;
            continue;
        }
        ++j;
    }
    return std::string::npos;
}

/* <ref ...>...</ref> and <ref .../> removed (citations: their {{cite web}} titles hold dates and numbers that are no score). */
std::string strip_refs(const std::string& s) {
    std::string o;
    size_t i = 0;
    while (i < s.size()) {
        const size_t p = find_ci(s, "<ref", i);
        if (p == std::string::npos) { o.append(s, i, std::string::npos); break; }
        const char c = p + 4 < s.size() ? s[p + 4] : '>';
        if (!(c == '>' || c == '/' || std::isspace((unsigned char)c))) { o.append(s, i, p + 4 - i); i = p + 4; continue; }   // "<references", ...
        o.append(s, i, p - i);
        const size_t gt = s.find('>', p);
        if (gt == std::string::npos) { i = s.size(); break; }   // a broken tag: the rest is citation noise
        if (s[gt - 1] == '/') { i = gt + 1; continue; }         // <ref name="x" />
        const size_t close = find_ci(s, "</ref", gt);
        if (close == std::string::npos) { i = gt + 1; continue; }   // never closed: drop the opening tag only
        const size_t cgt = s.find('>', close);
        i = cgt == std::string::npos ? s.size() : cgt + 1;
    }
    return o;
}

/* Splits at `sep` outside {{ }} and [[ ]] (template and link pipes are not parameter separators). */
std::vector<std::string> split_top(const std::string& s, char sep) {
    std::vector<std::string> v;
    std::string cur;
    int dt = 0, dl = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (starts_at(s, i, "{{")) { ++dt; cur += "{{"; ++i; continue; }
        if (dt > 0 && starts_at(s, i, "}}")) { --dt; cur += "}}"; ++i; continue; }
        if (starts_at(s, i, "[[")) { ++dl; cur += "[["; ++i; continue; }
        if (dl > 0 && starts_at(s, i, "]]")) { --dl; cur += "]]"; ++i; continue; }
        if (s[i] == sep && dt == 0 && dl == 0) { v.push_back(cur); cur.clear(); continue; }
        cur += s[i];
    }
    v.push_back(cur);
    return v;
}

/* "key = value" -> true; a positional argument (no '=' before any nested template / link) -> false */
bool split_named(const std::string& p, std::string* key, std::string* value) {
    const size_t eq = p.find('=');
    if (eq == std::string::npos || p.find("{{") < eq || p.find("[[") < eq) return false;
    *key = trim_ws(p.substr(0, eq));
    *value = trim_ws(p.substr(eq + 1));
    return !key->empty();
}

std::string expand_templates(const std::string& s, int depth);

/* One template inside a score cell -> its visible text, as far as a score needs it. Formatting and list templates keep their content;
 * footnotes ({{efn}}, {{sfn}}, {{r}}), maintenance tags ({{cn}}), "N/A" and everything unknown vanish. */
std::string expand_one(const std::string& inner, int depth) {
    const std::vector<std::string> args = split_top(inner, '|');
    const std::string name = template_key(args[0]);
    std::vector<std::string> pos;   // positional arguments, expanded
    for (size_t i = 1; i < args.size(); ++i) {
        std::string k, v;
        if (!split_named(args[i], &k, &v)) pos.push_back(expand_templates(args[i], depth + 1));
    }
    auto arg = [&](size_t n) { return n < pos.size() ? pos[n] : std::string(); };
    if (name == "nbsp" || name == "space" || name == "spaces" || name == "thinsp") return " ";
    if (name == "!") return "|";
    if (name == "snd" || name == "spnd" || name == "ndash" || name == "mdash" || name == "spaced ndash" || name == "dash") return " - ";
    if (name == "nowrap" || name == "nobr" || name == "small" || name == "big" || name == "em" || name == "strong" || name == "sup" ||
        name == "sub" || name == "nobold" || name == "noitalic" || name == "abbr" || name == "tooltip" || name == "tip" || name == "abbrlink")
        return arg(0);   // {{abbr|GC|GameCube}} shows "GC"
    if (name == "lang") return arg(1);
    if (name == "rating") return arg(0).empty() ? std::string() : trim_ws(arg(0)) + "/" + (arg(1).empty() ? std::string("5") : trim_ws(arg(1)));   // stars
    static const char* lists[] = {"ubl", "unbulleted list", "unbulletedlist", "ublist", "plainlist", "plain list", "flatlist", "flat list",
                                  "hlist", "bulleted list", "bulletedlist", "collapsible list", "br separated entries"};
    for (const char* l : lists)
        if (name == l) {
            std::string o;
            for (const auto& p : pos) { o += '\n'; o += p; }
            return o + '\n';
        }
    return "";
}

std::string expand_templates(const std::string& s, int depth) {
    if (depth > 8) return "";   // hostile nesting
    std::string o;
    for (size_t i = 0; i < s.size();) {
        if (starts_at(s, i, "{{")) {
            const size_t e = template_end(s, i);
            if (e == std::string::npos) break;   // unterminated: drop the rest
            o += expand_one(s.substr(i + 2, e - i - 4), depth);
            i = e;
            continue;
        }
        o += s[i++];
    }
    return o;
}

/* A score cell (refs already gone) -> its visible lines: templates expanded, <br> / list items = line breaks, links -> their text,
 * other tags, bold / italic quotes and entities removed. */
std::vector<std::string> plain_lines(const std::string& cell) {
    /* pass 1: templates, then links -> their text. The text goes through pass 2 like everything else: it carries markup of its own
     * ("[[Some Site|Some&nbsp;Site]]", "[[X|''X'']]"). */
    const std::string s0 = expand_templates(cell, 0);
    std::string s;
    for (size_t i = 0; i < s0.size();) {
        if (starts_at(s0, i, "[[")) {
            const size_t e = s0.find("]]", i + 2);
            if (e == std::string::npos) { i += 2; continue; }
            const std::string in = s0.substr(i + 2, e - i - 2);
            const size_t bar = in.rfind('|');
            s += bar == std::string::npos ? in : in.substr(bar + 1);
            i = e + 2;
            continue;
        }
        if (s0[i] == '[' && (starts_at(s0, i + 1, "http") || starts_at(s0, i + 1, "//"))) {   // [https://... text]
            const size_t e = s0.find(']', i);
            if (e == std::string::npos) { ++i; continue; }
            const std::string in = s0.substr(i + 1, e - i - 1);
            const size_t sp = in.find(' ');
            if (sp != std::string::npos) s += in.substr(sp + 1);
            i = e + 1;
            continue;
        }
        s += s0[i++];
    }
    /* pass 2: tags (line-breaking ones become newlines), bold / italic quotes, entities */
    std::string o;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '<' && i + 1 < s.size() && (std::isalpha((unsigned char)s[i + 1]) || s[i + 1] == '/')) {
            const size_t gt = s.find('>', i);
            if (gt == std::string::npos) { ++i; continue; }
            size_t a = i + 1;
            if (s[a] == '/') ++a;
            std::string tag;
            while (a < gt && std::isalpha((unsigned char)s[a])) tag += (char)std::tolower((unsigned char)s[a++]);
            if (tag == "br" || tag == "p" || tag == "li" || tag == "div") o += '\n';
            i = gt + 1;
            continue;
        }
        if (starts_at(s, i, "''")) { while (i < s.size() && s[i] == '\'') ++i; continue; }   // '' italic / ''' bold
        if (c == '&') {
            static const std::pair<const char*, const char*> ents[] = {{"&nbsp;", " "}, {"&#160;", " "}, {"&thinsp;", ""}, {"&#8201;", ""},
                                                                       {"&ndash;", "-"}, {"&mdash;", "-"}, {"&minus;", "-"}, {"&amp;", "&"},
                                                                       {"&#58;", ":"}, {"&#47;", "/"}};
            bool hit = false;
            for (const auto& en : ents)
                if (starts_at_ci(s, i, en.first)) { o += en.second; i += std::strlen(en.first); hit = true; break; }
            if (hit) continue;
        }
        if (starts_at(s, i, "\xC2\xA0")) { o += ' '; i += 2; continue; }                      // U+00A0
        if (starts_at(s, i, "\xE2\x80\x93") || starts_at(s, i, "\xE2\x88\x92")) { o += '-'; i += 3; continue; }   // en dash, minus
        o += c;
        ++i;
    }
    std::vector<std::string> lines;
    for (const std::string& l : split(o, '\n')) {
        std::string t = trim_ws(l);
        while (!t.empty() && (t[0] == '*' || t[0] == '#' || t[0] == ':')) t = trim_ws(t.substr(1));   // list bullets
        std::string c2;
        for (char ch : t) {
            if (std::isspace((unsigned char)ch)) { if (!c2.empty() && c2.back() != ' ') c2 += ' '; }
            else c2 += ch;
        }
        if (!c2.empty()) lines.push_back(c2);
    }
    return lines;
}

/* ---- platforms ---- */

/* How a table names a library system: the module's column codes (NGC, WII, WIIU, NS, XSXS, ...) and the usual free-text labels.
 * Compared case-insensitively after the cell's label is split at '/' ("PS4/XONE: 7.5/10" is two labels). */
const std::vector<const char*>& platform_labels(const std::string& sys) {
    static const std::map<std::string, std::vector<const char*>> m = {
        {"n64", {"N64", "Nintendo 64"}},
        {"gc", {"NGC", "GC", "GCN", "GameCube", "Nintendo GameCube"}},
        {"wii", {"WII"}},
        {"wiiu", {"WIIU", "Wii U"}},
        {"gba", {"GBA", "Game Boy Advance"}},
        {"gb", {"GB", "Game Boy"}},
        {"gbc", {"GBC", "Game Boy Color"}},
        {"nds", {"DS", "NDS", "Nintendo DS"}},
        {"3ds", {"3DS", "Nintendo 3DS"}},
        {"ps1", {"PS", "PS1", "PSX", "PlayStation"}},
        {"ps2", {"PS2", "PlayStation 2"}},
        {"psp", {"PSP", "PlayStation Portable"}},
        {"switch", {"NS", "NS2", "NSW", "Switch", "Switch 2", "Nintendo Switch", "Nintendo Switch 2"}},   // one library system for both
        {"nes", {"NES"}},
        {"snes", {"SNES", "Super NES"}},
        {"xbox", {"XSXS", "XSX", "XSS", "XBSX", "Xbox Series X", "Xbox Series S", "Xbox Series"}},   // "Xbox Series X/S" splits to "Xbox Series X"
    };
    static const std::vector<const char*> none;
    auto it = m.find(sys);
    return it == m.end() ? none : it->second;
}

bool label_is(const std::string& label, const std::string& sys) {
    const std::string l = lower_ascii(trim_ws(label));
    for (const char* a : platform_labels(sys)) if (l == lower_ascii(a)) return true;
    return false;
}

/* ---- one cell -> one score ---- */

struct CellEntry { std::vector<std::string> labels; std::string text; };

std::vector<std::string> split_any(const std::string& s, const char* seps) {
    std::vector<std::string> v(1);
    for (char c : s) {
        if (std::strchr(seps, c)) v.emplace_back();
        else v.back() += c;
    }
    return v;
}

bool has_alpha(const std::string& s) {
    for (char c : s) if (std::isalpha((unsigned char)c)) return true;
    return false;
}

/* "PS5: 97/100" / "(N64) 9.4/10" / "9.4/10 (N64)" -> label + rest; a plain "10/10" has no label. "(1996)" is a label too (it just
 * never names a platform). */
bool segment_label(const std::string& seg, std::string* label, std::string* rest) {
    const std::string t = trim_ws(seg);
    label->clear();
    *rest = t;
    if (!t.empty() && t[0] == '(') {
        const size_t c = t.find(')');
        if (c != std::string::npos && c > 1 && c <= 33) { *label = trim_ws(t.substr(1, c - 1)); *rest = trim_ws(t.substr(c + 1)); return true; }
    }
    const size_t colon = t.find(':');
    if (colon != std::string::npos && colon > 0 && colon <= 32 && has_alpha(t.substr(0, colon))) {
        *label = trim_ws(t.substr(0, colon));
        *rest = trim_ws(t.substr(colon + 1));
        return true;
    }
    if (t.size() > 2 && t.back() == ')') {
        const size_t o = t.rfind('(');
        if (o != std::string::npos && t.size() - o - 2 <= 32 && t.size() - o - 2 > 0) {
            *label = trim_ws(t.substr(o + 1, t.size() - o - 2));
            *rest = trim_ws(t.substr(0, o));
            return true;
        }
    }
    return false;
}

/* The versions in one cell: every labelled segment starts one; unlabelled segments after it belong to it (a panel "10/10, 9/10"). */
std::vector<CellEntry> cell_entries(const std::vector<std::string>& lines) {
    std::vector<CellEntry> out;
    for (const std::string& line : lines) {
        bool open = false;
        for (const std::string& seg : split_any(line, ",;")) {
            std::string label, rest;
            if (trim_ws(seg).empty()) continue;
            if (segment_label(seg, &label, &rest)) {
                CellEntry e;
                for (const std::string& l : split_any(label, "/|,&")) if (!trim_ws(l).empty()) e.labels.push_back(trim_ws(l));
                e.text = rest;
                out.push_back(e);
                open = true;
            } else if (open) {
                out.back().text += ", " + rest;
            } else {
                out.push_back({{}, rest});
                open = true;
            }
        }
    }
    return out;
}

struct ScoreTok { enum Kind { Frac, Pct, Num } kind; double a = 0, b = 0; std::string text; };

size_t scan_number(const std::string& t, size_t i, std::string* num) {   // digits[.digits] at i; returns the end
    size_t j = i;
    while (j < t.size() && std::isdigit((unsigned char)t[j])) ++j;
    if (j + 1 < t.size() && t[j] == '.' && std::isdigit((unsigned char)t[j + 1])) {
        ++j;
        while (j < t.size() && std::isdigit((unsigned char)t[j])) ++j;
    }
    *num = t.substr(i, j - i);
    return j;
}

std::vector<ScoreTok> score_tokens(const std::string& t) {
    std::vector<ScoreTok> v;
    for (size_t i = 0; i < t.size();) {
        if (!std::isdigit((unsigned char)t[i]) || (i > 0 && (std::isalnum((unsigned char)t[i - 1]) || t[i - 1] == '.'))) { ++i; continue; }
        std::string a, b;
        size_t j = scan_number(t, i, &a);
        size_t k = j;
        while (k < t.size() && t[k] == ' ') ++k;
        ScoreTok tok;
        tok.a = std::atof(a.c_str());
        if (k < t.size() && t[k] == '/') {
            size_t m = k + 1;
            while (m < t.size() && t[m] == ' ') ++m;
            if (m < t.size() && std::isdigit((unsigned char)t[m])) {
                const size_t e = scan_number(t, m, &b);
                tok.kind = ScoreTok::Frac; tok.b = std::atof(b.c_str()); tok.text = a + "/" + b;
                if (tok.b > 0) v.push_back(tok);
                i = e;
                continue;
            }
        }
        if (k < t.size() && t[k] == '%') {
            tok.kind = ScoreTok::Pct; tok.b = 100; tok.text = a + "%";
            v.push_back(tok);
            i = k + 1;
            continue;
        }
        if (starts_at_ci(t, k, "out of ")) {   // "8 out of 10"
            size_t m = k + 7;
            while (m < t.size() && t[m] == ' ') ++m;
            if (m < t.size() && std::isdigit((unsigned char)t[m])) {
                const size_t e = scan_number(t, m, &b);
                tok.kind = ScoreTok::Frac; tok.b = std::atof(b.c_str()); tok.text = a + "/" + b;
                if (tok.b > 0) v.push_back(tok);
                i = e;
                continue;
            }
        }
        tok.kind = ScoreTok::Num; tok.text = a;
        v.push_back(tok);
        i = j;
    }
    return v;
}

bool is_grade(const std::string& t) {   // A+ ... F (1UP.com, GameRevolution)
    if (t.empty() || t.size() > 2 || t[0] < 'A' || t[0] > 'F' || t[0] == 'E') return false;
    return t.size() == 1 || t[1] == '+' || t[1] == '-';
}

std::string fmt_score(double x) {   // 38 -> "38", 9.5 -> "9.5", 8.25 -> "8.3"
    const double r = std::round(x * 10.0) / 10.0;
    char b[32];
    if (std::fabs(r - std::round(r)) < 1e-9) std::snprintf(b, sizeof b, "%.0f", r);
    else std::snprintf(b, sizeof b, "%.1f", r);
    return b;
}

/* The score in one version's text: a letter grade on its own, else the first fraction / percentage ("98% recommend" -> "98%"); a panel
 * of fractions over one scale becomes Famitsu's total or the average; a bare number counts only for an aggregate ("MC = 92"). */
std::string score_of(const std::string& text, bool famitsu, bool aggregate) {
    std::string t = trim_ws(text);
    while (!t.empty() && (t.back() == ',' || t.back() == ';' || t.back() == '.')) t.pop_back();
    t = trim_ws(t);
    if (is_grade(t)) return t;
    const std::vector<ScoreTok> toks = score_tokens(t);
    std::vector<ScoreTok> real;
    for (const auto& k : toks) if (k.kind != ScoreTok::Num) real.push_back(k);
    if (real.empty()) {
        if (aggregate && toks.size() == 1 && toks[0].a > 0 && toks[0].a <= 100) return toks[0].text;
        return "";
    }
    bool panel = real.size() >= 2 && !aggregate;   // an aggregate has one number per platform, never a panel
    for (const auto& k : real) if (k.kind != ScoreTok::Frac || k.b != real[0].b) panel = false;
    if (panel) {
        double sum = 0;
        for (const auto& k : real) sum += k.a;
        const double n = (double)real.size();
        if (famitsu) return fmt_score(sum) + "/" + fmt_score(real[0].b * n);   // Famitsu's four 10s are read as one score out of 40
        return fmt_score(sum / n) + "/" + fmt_score(real[0].b);
    }
    const ScoreTok& f = real[0];
    if (f.kind == ScoreTok::Pct && aggregate) return fmt_score(std::round(f.a)) + "%";   // aggregates are whole numbers ("76.65%" -> "77%")
    return f.text;
}

/* A cell -> the score for our platform: the version labelled with it, else the first one. */
std::string cell_score(const std::string& cell, const std::string& sys, bool famitsu, bool aggregate) {
    const std::vector<CellEntry> es = cell_entries(plain_lines(cell));
    const CellEntry* pick = nullptr;
    for (const auto& e : es) {
        for (const auto& l : e.labels) if (label_is(l, sys)) { pick = &e; break; }
        if (pick) break;
    }
    if (!pick && !es.empty()) pick = &es[0];
    return pick ? score_of(pick->text, famitsu, aggregate) : std::string();
}

/* ---- the table ---- */

struct Outlet { const char* code; const char* name; };

const Outlet kAggregators[] = {{"MC", "Metacritic"}, {"OC", "OpenCritic"}, {"GR", "GameRankings"}};

/* Module:Video game reviews/data (2026-12), names without the wiki markup. */
const Outlet kReviewers[] = {
    {"1UP", "1Up.com"}, {"4P", "4Players"}, {"ACE", "ACE"}, {"AdvGamers", "Adventure Gamers"}, {"Allgame", "AllGame"},
    {"ASM", "Aktueller Software Markt"}, {"AmAction", "Amiga Action"}, {"AmComputing", "Amiga Computing"}, {"AmForce", "Amiga Force"},
    {"AmFormat", "Amiga Format"}, {"AmPower", "Amiga Power"}, {"AmUI", "Amiga User International"}, {"AAction", "Amstrad Action"},
    {"Amtix", "Amtix"}, {"AppSpy", "AppSpy"}, {"AVC", "The A.V. Club"}, {"BMD", "Beep! MegaDrive"}, {"CNG", "CNET Gamecenter"},
    {"CU", "Commodore User"}, {"CGR", "Computer Game Review"}, {"CGM", "Computer Games Magazine"}, {"cdmag", "Computer Games Magazine"},
    {"CGSP", "Computer Games Strategy Plus"}, {"CGW", "Computer Gaming World"}, {"CP", "Consoles +"}, {"CRASH", "Crash"},
    {"CVG", "Computer and Video Games"}, {"Destruct", "Destructoid"}, {"DT", "Digital Trends"}, {"Dragon", "Dragon"}, {"EZA", "Easy Allies"},
    {"Edge", "Edge"}, {"EGM", "Electronic Gaming Monthly"}, {"EPD", "EP Daily"}, {"EuroG", "Eurogamer"}, {"Fam", "Famitsu"}, {"G4", "G4"},
    {"GI", "Game Informer"}, {"GP", "Game Players"}, {"GD", "GameDaily"}, {"GameFan", "GameFan"}, {"Gamekult", "Gamekult"},
    {"GamePro", "GamePro"}, {"GameRev", "GameRevolution"}, {"GMaster", "GamesMaster"}, {"GSpot", "GameSpot"}, {"GSpy", "GameSpy"},
    {"GRadar", "GamesRadar+"}, {"GStar", "GameStar"}, {"GTM", "GamesTM"}, {"GX", "Games-X"}, {"GT", "GameTrailers"},
    {"Gamezebo", "Gamezebo"}, {"GameZone", "GameZone"}, {"GPCE", "Gekkan PC Engine"}, {"Gen4", "G\xC3\xA9n\xC3\xA9ration 4"},
    {"GB", "Giant Bomb"}, {"HCG", "Hardcore Gamer"}, {"HC", "HobbyConsolas"}, {"Hyper", "Hyper"}, {"IGN", "IGN"}, {"IW", "Impress Watch"},
    {"JXV", "Jeuxvideo.com"}, {"JP", "Joypad"}, {"JS", "Joystick"}, {"Joystiq", "Joystiq"}, {"KS", "Kill Screen"}, {"MG", "M! Games"},
    {"ML", "MacLife"}, {"MW", "Macworld"}, {"MPCE", "Marukatsu PC Engine"}, {"MaxPC", "Maximum PC"}, {"MM", "Mean Machines"},
    {"MMS", "Mean Machines Sega"}, {"MF", "Mega Fun"}, {"MS", "MeriStation"}, {"MIC", "Microman\xC3\xAD" "a"}, {"N64", "N64 Magazine"},
    {"NGen", "Next Generation"}, {"NG", "NGamer"}, {"NGC", "NGC Magazine"}, {"NLife", "Nintendo Life"}, {"NP", "Nintendo Power"},
    {"NWR", "Nintendo World Report"}, {"NME", "NME"}, {"ONM", "Official Nintendo Magazine"},
    {"OPMAU", "PlayStation Official Magazine \xE2\x80\x93 Australia"}, {"OPMUK", "PlayStation Official Magazine \xE2\x80\x93 UK"},
    {"OPM", "Official U.S. PlayStation Magazine"}, {"OXMUK", "Official Xbox Magazine (UK)"}, {"OXM", "Official Xbox Magazine (US)"},
    {"PALGN", "PALGN"}, {"PCA", "PC Accelerator"}, {"PCEF", "PC Engine Fan"}, {"PCF", "PC Format"}, {"PCGUK", "PC Gamer (UK)"},
    {"PCGUS", "PC Gamer (US)"}, {"PCG", "PC Games (DE)"}, {"GPPCG", "PC Games (US)"}, {"PCPP", "PC PowerPlay"}, {"PCZone", "PC Zone"},
    {"PCGN", "PCGamesN"}, {"PCM", "PCMag"}, {"Play", "Play"}, {"PG", "Pocket Gamer"}, {"Poly", "Polygon"}, {"PO", "Player One"},
    {"PSM", "PlayStation: The Official Magazine"}, {"PSM3", "PSM3"}, {"PSQ", "Push Square"}, {"Raze", "Raze"}, {"Retro", "Retro Gamer"},
    {"RPG", "RPGamer"}, {"RPGFan", "RPGFan"}, {"SN", "Shacknews"}, {"SUser", "Sinclair User"}, {"STAction", "ST Action"},
    {"STFormat", "ST Format"}, {"STRev", "ST Review"}, {"SJ", "Superjuegos"}, {"SGP", "Super Game Power"}, {"SP", "Super Play"},
    {"TX", "TeamXbox"}, {"TR", "TechRadar"}, {"TELE", "The Telegraph"}, {"TGM", "The Games Machine (UK)"},
    {"TGMIt", "The Games Machine (Italy)"}, {"TG", "The Guardian"}, {"T1", "The One"}, {"TILT", "Tilt"}, {"TOT", "Total!"},
    {"TA", "TouchArcade"}, {"TRev", "Trusted Reviews"}, {"USG", "USgamer"}, {"VB", "VentureBeat"}, {"VGC", "Video Games Chronicle"},
    {"VG247", "VG247"}, {"VGS", "Video Games (DE)"}, {"VG", "VideoGamer.com"}, {"VGCE", "VideoGames & Computer Entertainment"},
    {"XPlay", "X-Play"}, {"YSinclair", "Your Sinclair"}, {"Zero", "Zero"}, {"Z64", "Zzap!64"},
};

bool is_aggregate_code(const std::string& code) {
    for (const auto& a : kAggregators) if (lower_ascii(code) == lower_ascii(a.code)) return true;
    return false;
}

/* "rev3" -> ('r', 3), "agg1Score" -> ('a', 1) with *score_suffix; 0 = not a custom key */
char custom_key(const std::string& key, int* n, bool* score_suffix) {
    const std::string l = lower_ascii(key);
    char kind = l.rfind("rev", 0) == 0 ? 'r' : l.rfind("agg", 0) == 0 ? 'a' : 0;
    if (!kind) return 0;
    size_t i = 3, j = 3;
    while (j < l.size() && std::isdigit((unsigned char)l[j])) ++j;
    if (j == i) return 0;
    const std::string tail = l.substr(j);
    if (!tail.empty() && tail != "score") return 0;
    *n = std::atoi(l.substr(i, j - i).c_str());
    *score_suffix = !tail.empty();
    return kind;
}

/* One source of the table, its cells by column ("" = the single-platform cell). */
struct Source { std::string name; bool aggregate = false, famitsu = false; std::vector<std::pair<std::string, std::string>> cells; };

struct Table { std::vector<Source> sources; std::set<std::string> columns; };

Table read_table(const std::string& tpl) {
    Table t;
    std::string body = strip_refs(strip_comments(tpl));
    if (body.size() >= 4) body = body.substr(2, body.size() - 4);   // inside "{{" ... "}}"
    std::map<std::string, size_t> idx;            // source key -> index in t.sources
    std::map<std::string, std::string> custom_names;   // "r3" -> "Digitiser"
    auto source = [&](const std::string& key, const std::string& name, bool agg) -> Source& {
        auto it = idx.find(key);
        if (it != idx.end()) return t.sources[it->second];
        idx[key] = t.sources.size();
        Source s;
        s.name = name;
        s.aggregate = agg;
        s.famitsu = name == "Famitsu";
        t.sources.push_back(s);
        return t.sources.back();
    };
    const std::vector<std::string> parts = split_top(body, '|');
    for (size_t i = 1; i < parts.size(); ++i) {   // [0] is the template name
        std::string key, value;
        if (!split_named(parts[i], &key, &value)) continue;
        std::string base = key, col;
        const size_t us = key.find('_');
        if (us != std::string::npos) { base = key.substr(0, us); col = key.substr(us + 1); }
        int n = 0;
        bool score_suffix = false;
        if (const char kind = custom_key(base, &n, &score_suffix)) {
            const std::string ck = std::string(1, kind) + std::to_string(n);
            if (!score_suffix && col.empty()) {   // "rev1 = ''[[Digitiser]]''": the outlet's name
                const std::vector<std::string> nl = plain_lines(value);
                custom_names[ck] = nl.empty() ? std::string() : nl[0];
                continue;
            }
            source(ck, "", kind == 'a').cells.push_back({col, value});   // "rev1Score = 96%" / "rev1_WIIU = 8.5/10"
            if (!col.empty()) t.columns.insert(col);
            continue;
        }
        std::string name;
        bool agg = false;
        for (const auto& a : kAggregators) if (lower_ascii(base) == lower_ascii(a.code)) { name = a.name; agg = true; }
        if (name.empty()) name = review_source_name(base);
        if (name.empty()) continue;   // title, state, na, award1, platform switches ("NGC = true" is the column switch, not NGC Magazine), unknown codes
        const std::string lv = lower_ascii(value);
        if (lv == "true" || lv == "false" || lv == "yes" || lv == "no") continue;
        source(lower_ascii(base), name, agg).cells.push_back({col, value});
        if (!col.empty()) t.columns.insert(col);
    }
    for (const auto& kv : idx) {   // custom outlets get their own row's name, wherever it stood ("rev1 = ''[[Digitiser]]''")
        Source& s = t.sources[kv.second];
        auto it = custom_names.find(kv.first);
        if (!s.name.empty() || it == custom_names.end()) continue;
        s.name = it->second;
        s.famitsu = s.name == "Famitsu";
    }
    return t;
}

bool table_has_column_for(const Table& t, const std::string& sys) {
    for (const auto& c : t.columns) if (label_is(c, sys)) return true;
    return false;
}

std::vector<Rating> scores_of(const Table& t, const std::string& sys) {
    std::vector<Rating> out;
    const bool ours = table_has_column_for(t, sys);
    for (const Source& s : t.sources) {
        if (s.name.empty()) continue;
        /* the cell to read: our column; the single-platform cell (it covers every version); without a column for us, the first column */
        const std::string* cell = nullptr;
        for (const auto& c : s.cells) if (!c.first.empty() && label_is(c.first, sys)) { cell = &c.second; break; }
        if (!cell) for (const auto& c : s.cells) if (c.first.empty()) { cell = &c.second; break; }
        if (!cell && !ours && !s.cells.empty()) cell = &s.cells[0].second;
        if (!cell) continue;   // only other versions' columns (Twilight Princess HD's Nintendo Life review on a GameCube page)
        const std::string lv = lower_ascii(trim_ws(*cell));
        if (lv.empty() || lv == "wikidata") continue;   // "wikidata": the module pulls Wikidata's P444, which resolve_online reads itself
        std::string sc = cell_score(*cell, sys, s.famitsu, s.aggregate);
        if (sc.empty()) continue;
        sc = short_score(sc);
        if (s.name == "Metacritic" && !sc.empty() && sc.back() == '%') sc.pop_back();   // a Metascore is out of 100, not a percentage
        out.push_back({s.name, sc});
    }
    return out;
}

std::string source_key(const std::string& s) {   // "GamesRadar+" -> "gamesradar"
    std::string o;
    for (unsigned char c : s) if (std::isalnum(c)) o += (char)std::tolower(c);
    return o;
}

}  // namespace

std::string review_source_name(const std::string& code) {
    const std::string l = lower_ascii(code);
    for (const auto& a : kAggregators) if (l == lower_ascii(a.code)) return a.name;
    for (const auto& r : kReviewers) if (l == lower_ascii(r.code)) return r.name;
    return "";
}

std::vector<std::string> review_templates(const std::string& w) {
    std::vector<std::string> out;
    for (size_t i = 0; i < w.size();) {
        if (starts_at(w, i, "<!--")) { i = comment_end(w, i); continue; }
        if (!starts_at(w, i, "{{")) { ++i; continue; }
        size_t k = i + 2;   // the name runs to the first '|', '}', newline or comment ("{{Video game reviews<!-- Per ... -->")
        while (k < w.size() && w[k] != '|' && w[k] != '}' && w[k] != '{' && w[k] != '\n' && w[k] != '<') ++k;
        if (is_reviews_template(template_key(w.substr(i + 2, k - i - 2)))) {
            const size_t e = template_end(w, i);
            if (e == std::string::npos) break;   // cut off: nothing reliable after this
            out.push_back(w.substr(i, e - i));
            i = e;
            continue;
        }
        i += 2;
    }
    return out;
}

std::vector<Rating> parse_review_scores(const std::string& wikitext, const std::string& system) {
    std::vector<Table> tables;
    for (const std::string& tpl : review_templates(wikitext)) tables.push_back(read_table(tpl));
    if (tables.empty()) return {};
    const Table* pick = &tables[0];
    for (const Table& t : tables) if (table_has_column_for(t, system)) { pick = &t; break; }
    std::vector<Rating> out;
    for (const Rating& r : scores_of(*pick, system)) {
        bool dup = false;
        for (const Rating& o : out) if (source_key(o.source) == source_key(r.source)) dup = true;
        if (!dup) out.push_back(r);
    }
    return out;
}

std::vector<Rating> merge_ratings(const std::vector<Rating>& primary, const std::vector<Rating>& extra) {
    std::vector<Rating> out;
    std::set<std::string> seen;
    for (const auto* list : {&primary, &extra})
        for (const Rating& r : *list) {
            const std::string k = source_key(r.source);
            if (k.empty() || r.text.empty() || !seen.insert(k).second) continue;
            out.push_back(r);
        }
    return out;
}

double score_fraction(const std::string& source, const std::string& text) {
    const std::string t = trim_ws(text);
    if (is_grade(t)) {
        static const std::pair<const char*, double> g[] = {{"A+", 0.98}, {"A", 0.95}, {"A-", 0.9}, {"B+", 0.85}, {"B", 0.8}, {"B-", 0.72},
                                                           {"C+", 0.68}, {"C", 0.62}, {"C-", 0.55}, {"D+", 0.45}, {"D", 0.4}, {"D-", 0.35}, {"F", 0.2}};
        for (const auto& x : g) if (t == x.first) return x.second;
        return -1;
    }
    const std::vector<ScoreTok> toks = score_tokens(t);
    if (toks.empty()) return -1;
    const ScoreTok& k = toks[0];
    double den = k.b;
    if (k.kind == ScoreTok::Num) {
        const std::string s = source_key(source);
        den = s == "famitsu" ? 40 : s == "edge" ? 10 : 100;
    }
    if (den <= 0) return -1;
    const double f = k.a / den;
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

std::string clean_image_url(const std::string& url) {
    if (url.rfind("https://", 0) != 0) return "";
    const std::string u = url.substr(0, url.find_first_of("?#"));
    const std::string l = lower_ascii(u);
    if (l.find(".svg") != std::string::npos) return "";   // "…/Logo.svg/330px-Logo.svg.png" is a rasterised logo, never a box
    for (const char* ext : {".jpg", ".jpeg", ".png", ".webp"}) {
        const size_t n = std::strlen(ext);
        if (l.size() > n && l.compare(l.size() - n, n, ext) == 0) return u;
    }
    return "";
}

/* ============================ GameTDB fallback + generated text ============================ */

namespace {

std::string excerpt(const std::string& syn) {
    std::string t = syn;
    for (const char* cut : {"Key Features", "KEY FEATURES", "Features:", "*"}) {   // marketing bullet lists and footnotes
        size_t p = t.find(cut);
        if (p != std::string::npos && p > 80) t.resize(p);
    }
    while (!t.empty() && std::isspace((unsigned char)t.back())) t.pop_back();
    for (size_t p; (p = t.find("\n\n\n")) != std::string::npos;) t.erase(p, 1);
    const size_t kMax = 650;
    if (t.size() > kMax) {
        size_t cut = t.find_last_of(".!?", kMax);
        t.resize(cut != std::string::npos && cut > 200 ? cut + 1 : kMax);
    }
    for (char& c : t) if (c == '\n') c = ' ';
    for (size_t p; (p = t.find("  ")) != std::string::npos;) t.erase(p, 1);
    return t;
}

const char* gametdb_site(const std::string& system) {
    std::string d = gametdb::db_name(system);
    return d == "wii" ? "Wii" : d == "wiiu" ? "WiiU" : d == "ds" ? "DS" : d == "3ds" ? "3DS" : d == "switch" ? "Switch" : "";
}

}  // namespace

ResolveResult resolve_description(const Query& q, const Fetcher& fetch, const TdbFinder& tdb, Online* out) {
    ResolveResult r = resolve_online(q, fetch, out);
    if (r == ResolveResult::NetworkError) return r;
    if (!tdb || !out->description.empty()) return r;   // Wikipedia answered: GameTDB (and any database download behind it) is not consulted
    std::optional<gametdb::Rec> found = tdb(q);
    if (!found) return r;
    const gametdb::Rec* rec = &*found;
    if (!rec->synopsis.empty()) {
        out->description = excerpt(rec->synopsis);
        out->source = "GameTDB";
        const char* site = gametdb_site(q.system);
        out->page_url = *site ? std::string("https://www.gametdb.com/") + site + "/" + rec->id : "";
    }
    if (out->developer.empty()) out->developer = rec->developer;
    if (out->publisher.empty()) out->publisher = rec->publisher;
    if (out->genre.empty() && !rec->genre.empty()) {
        std::string g = rec->genre.substr(0, rec->genre.find(','));
        if (!g.empty()) g[0] = (char)std::toupper((unsigned char)g[0]);
        out->genre = g;
    }
    if (out->esrb.empty()) out->esrb = rec->esrb;
    if (out->pegi.empty()) out->pegi = rec->pegi;
    if (!out->year) out->year = rec->year;
    if (out->status != Online::Ok && (!out->description.empty() || !out->developer.empty())) {
        out->status = Online::Ok;
        r = ResolveResult::Ok;
    }
    return r;
}

std::string system_display_name(const std::string& s, bool nx2) {
    if (s == "n64") return "Nintendo 64";
    if (s == "gc") return "Nintendo GameCube";
    if (s == "wii") return "Wii";
    if (s == "gba") return "Game Boy Advance";
    if (s == "gb") return "Game Boy";
    if (s == "gbc") return "Game Boy Color";
    if (s == "nds") return "Nintendo DS";
    if (s == "3ds") return "Nintendo 3DS";
    if (s == "wiiu") return "Wii U";
    if (s == "ps1") return "PlayStation";
    if (s == "ps2") return "PlayStation 2";
    if (s == "psp") return "PlayStation Portable";
    if (s == "switch") return nx2 ? "Nintendo Switch 2" : "Nintendo Switch";
    if (s == "nes") return "NES";
    if (s == "snes") return "Super Nintendo";
    if (s == "xbox") return "Xbox Series X|S";
    return s;
}

std::string generated_description(const Query& q, const Meta& m, const Online& o, bool nx2, const std::string& fan_base) {
    const std::string console = system_display_name(q.system, nx2);
    const std::string on = "the " + console;
    if (!fan_base.empty()) {   // ROM hack / mod
        std::string base = fan_base == "*" ? "" : fan_base;
        return base.empty() ? "A fan-made modification for " + on + "." : "A fan-made modification of " + base + " for " + on + ".";
    }
    std::string genre = !m.genre.empty() ? m.genre : o.genre;
    genre = lower_ascii(genre);
    for (const char* suf : {" video game", " game"}) {
        size_t n = std::strlen(suf);
        if (genre.size() > n && genre.compare(genre.size() - n, n, suf) == 0) genre.resize(genre.size() - n);
    }
    size_t comma = genre.find(',');
    if (comma != std::string::npos) genre.resize(comma);
    while (!genre.empty() && std::isspace((unsigned char)genre.back())) genre.pop_back();
    const int year = m.year ? m.year : o.year;
    std::string who = !m.developer.empty() ? m.developer : !o.developer.empty() ? o.developer : !m.publisher.empty() ? m.publisher : o.publisher;
    std::string noun = genre.empty() ? "game" : genre + " game";
    std::string lead = year ? std::to_string(year) + " " + noun : noun;
    const char first = lead[0];
    std::string text = std::string(std::strchr("aeiouAEIOU", first) ? "An " : "A ") + lead + " for " + on;
    if (!who.empty()) text += " by " + who;
    std::string pl = players_text(m.players);
    if (!pl.empty()) {
        text += ", for " + pl;
    }
    return text + ".";
}

/* ============================ presentation ============================ */

std::vector<Chip> rating_chips(const Meta& m, const Online& o, size_t max) {
    std::vector<Chip> all;
    for (const auto& r : o.ratings) all.push_back({r.source, r.text});
    auto has = [&](const char* s) { for (const auto& c : all) if (lower_ascii(c.label) == s) return true; return false; };
    if (m.famitsu > 0 && !has("famitsu")) all.push_back({"Famitsu", std::to_string(m.famitsu) + "/40"});
    if (m.edge > 0 && !has("edge")) all.push_back({"Edge", std::to_string(m.edge) + "/10"});
    /* aggregates first (the critical consensus), then the outlets players know best, then everything else in stored (table) order;
     * keys are lowercase alphanumerics ("GamesRadar+" -> "gamesradar") */
    static const char* order[] = {"metacritic", "opencritic", "gamerankings",
                                  "famitsu", "ign", "gamespot", "edge", "gameinformer", "eurogamer", "nintendolife", "gamesradar",
                                  "destructoid", "polygon", "electronicgamingmonthly", "nintendopower", "nintendoworldreport",
                                  "officialnintendomagazine", "gamespy", "1upcom", "pushsquare", "officialxboxmagazineus"};
    auto rank = [&](const Chip& c) {
        std::string l;
        for (unsigned char ch : c.label) if (std::isalnum(ch)) l += (char)std::tolower(ch);
        for (size_t i = 0; i < sizeof order / sizeof *order; ++i) if (l == order[i]) return (int)i;
        return 100;
    };
    std::stable_sort(all.begin(), all.end(), [&](const Chip& a, const Chip& b) { return rank(a) < rank(b); });
    if (all.size() > max) all.resize(max);
    return all;
}

std::string age_badge(const Meta& m, const Online& o) {
    std::string e = !m.esrb.empty() ? m.esrb : o.esrb;
    if (!e.empty()) return "ESRB " + e;
    if (!o.pegi.empty()) return o.pegi;
    return "";
}

std::string players_text(int n) {
    if (n <= 0) return "";
    return n == 1 ? "1 player" : "1-" + std::to_string(n) + " players";
}

std::string release_text(const Meta& m, const Online& o) {
    static const char* mon[] = {"", "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    int y = m.year ? m.year : o.year;
    if (!y) return "";
    if (m.year && m.month >= 1 && m.month <= 12) return std::string(mon[m.month]) + " " + std::to_string(y);
    return std::to_string(y);
}

} // namespace gameinfo
