#include "gameinfo_rows.h"

#include <cctype>

namespace gameinfo_rows {
namespace {
std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) ++a;
    while (b > a && isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}
/* One row, hidden when it has nothing to say: a row is never shown with an empty label or a lone colon. */
void add(std::vector<Row>& rows, const std::string& label, std::string value) {
    value = trim(value);
    if (value.empty()) return;
    rows.push_back({trim(label), std::move(value)});
}
}  // namespace

std::vector<Row> build(const Input& in) {
    std::vector<Row> rows;
    /* the metadata answers first, in the order the caller listed them (the shared builder drops any duplicates:
     * the section's own answers and the catalog's must not both land here) */
    std::vector<std::string> seen;
    auto add_fact = [&](const Fact& f) {
        const std::string lab = trim(f.label);
        bool dupe = false;
        for (const std::string& s : seen) if (s == lab) dupe = true;
        if (dupe) return;
        seen.push_back(lab);
        add(rows, lab, f.value);
    };
    for (const Fact& f : in.facts) add_fact(f);

    /* the library's own facts, merged where one fact extends another: the age rating folds into the year row
     * ("1999 - Rated T") rather than becoming a row of its own, the way the detail page has always stated it */
    add(rows, "Console", in.console);
    std::string pl = trim(in.players);
    if (in.online_players > 0) pl = pl.empty() ? std::to_string(in.online_players) + " online" : pl + ", " + std::to_string(in.online_players) + " online";
    add(rows, "Players", pl);
    std::string yr = trim(in.year);
    std::string age = trim(in.age_rating);
    if (age.compare(0, 5, "ESRB ") == 0) age.erase(0, 5);   // the row says "Rated", so the badge alone reads better
    if (!age.empty()) yr = yr.empty() ? "Rated " + age : yr + " - Rated " + age;
    add(rows, "Released", yr);

    for (const std::string& s : in.scores) add(rows, std::string(), s);   // critic scores speak for themselves ("Metacritic 92")
    add(rows, std::string(), in.description);
    for (const Row& r : in.owned) add(rows, r.label, r.value);   // the owned game's stats: play time / launches / last played
    return rows;
}

}  // namespace gameinfo_rows
