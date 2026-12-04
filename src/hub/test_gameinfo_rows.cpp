/* The shared game-detail info rows (gameinfo_rows.cpp): the one ordered list both the owned game page and the
 * ghost modal render - unknown rows hidden, the age rating folded into the Released row, duplicates dropped. */
#include "gameinfo_rows.h"

#include <cstdio>
#include <string>
#include <vector>

using gameinfo_rows::build;
using gameinfo_rows::Fact;
using gameinfo_rows::Input;
using gameinfo_rows::Row;

namespace {
int failures = 0;

void check(bool cond, const char* what) {
    if (!cond) {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

std::string key(const Row& r) { return r.label + "=" + r.value; }
bool has(const std::vector<Row>& rows, const std::string& want) {
    for (const Row& r : rows) if (key(r) == want) return true;
    return false;
}
bool has_label(const std::vector<Row>& rows, const std::string& want) {
    for (const Row& r : rows) if (r.label == want) return true;
    return false;
}
int index_of(const std::vector<Row>& rows, const std::string& want) {
    for (size_t i = 0; i < rows.size(); ++i) if (rows[i].label == want) return static_cast<int>(i);
    return -1;
}
/* no row may ever be shown with nothing to say: a labelled row always has a value, and a row with no label
 * (a critic score or the blurb) is itself the value */
void check_no_empty(const std::vector<Row>& rows, const char* what) {
    for (const Row& r : rows)
        check(!r.value.empty(), what);   // nothing here is ever a bare label with nothing to say
}
}  // namespace

int main() {
    /* everything known: order is facts -> Console -> Players -> Released -> scores -> blurb -> owned rows */
    {
        Input in;
        in.facts = {{"Genre", "Platformer"}, {"Maker", "Nintendo EAD"}};
        in.console = "Nintendo 64";
        in.players = "1-4 players";
        in.online_players = 4;
        in.year = "2001";
        in.age_rating = "ESRB T";
        in.scores = {"Metacritic 94", "IGN 9.3"};
        in.description = "A landmark 3D platformer.";
        in.owned = {{"Play time", "12 hours"}, {"Launches", "5"}, {"Last played", "yesterday"}};
        std::vector<Row> rows = build(in);
        check(rows.size() == 11, "every known datum keeps a row");
        check(has(rows, "Genre=Platformer"), "genre row kept");
        check(has(rows, "Maker=Nintendo EAD"), "maker row kept");
        check(has(rows, "Console=Nintendo 64"), "console row kept");
        check(has(rows, "Players=1-4 players, 4 online"), "online seats folded into the players row");
        check(has(rows, "Released=2001 - Rated T"), "age rating folded into Released, ESRB prefix stripped");
        check(has(rows, "=Metacritic 94"), "critic score row (no label)");
        check(has(rows, "=IGN 9.3"), "second critic score kept");
        check(has(rows, "=A landmark 3D platformer."), "blurb row (no label)");
        check(has(rows, "Play time=12 hours"), "owned play-time row kept");
        check(index_of(rows, "Genre") < index_of(rows, "Console"), "facts before Console");
        check(index_of(rows, "Console") < index_of(rows, "Players"), "Console before Players");
        check(index_of(rows, "Players") < index_of(rows, "Released"), "Players before Released");
        check(index_of(rows, "Released") < index_of(rows, "Play time"), "Released before owned rows");
        check(index_of(rows, "Play time") < index_of(rows, "Last played"), "owned rows keep their order");
        check_no_empty(rows, "no empty values");
    }
    /* unknown rows hidden: only the known data gets a row, nothing renders as an empty label */
    {
        Input in;
        in.facts = {{"Genre", "Platformer"}, {"Maker", ""}, {"Players", "  "}};   // whitespace = unknown
        in.console = "Nintendo 64";
        in.year = "2001";
        std::vector<Row> rows = build(in);
        check(rows.size() == 3, "only the known data makes rows");
        check(has(rows, "Genre=Platformer"), "known genre kept");
        check(!has_label(rows, "Maker"), "unknown maker hidden");
        check(!has_label(rows, "Players"), "whitespace-only players hidden");
        check(has(rows, "Released=2001"), "a year without a rating reads plain, never 'Released: 2001 - Rated '");
        check(!has(rows, "Released=-"), "no stray dash row");
        check_no_empty(rows, "no empty values");
    }
    /* the age rating alone still states itself */
    {
        Input in;
        in.age_rating = "T";
        std::vector<Row> rows = build(in);
        check(rows.size() == 1, "rating alone makes one row");
        check(has(rows, "Released=Rated T"), "rating without a year reads 'Rated T'");
    }
    /* online seats without a local count: the row says the online part alone */
    {
        Input in;
        in.online_players = 2;
        std::vector<Row> rows = build(in);
        check(rows.size() == 1, "online seats alone make one row");
        check(has(rows, "Players=2 online"), "online seats read '2 online'");
    }
    /* duplicates dropped: one fact stated once, the first answer wins */
    {
        Input in;
        in.facts = {{"Genre", "Platformer"}, {"Genre", "Action"}};
        in.console = "Nintendo 64";
        std::vector<Row> rows = build(in);
        check(rows.size() == 2, "a repeated fact stays one row");
        check(has(rows, "Genre=Platformer"), "the first answer wins");
        check(!has(rows, "Genre=Action"), "the duplicate is dropped");
    }
    std::printf(failures == 0 ? "gameinfo rows OK\n" : "gameinfo rows: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
