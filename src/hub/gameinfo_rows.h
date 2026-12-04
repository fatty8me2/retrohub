#pragma once
/* The game-detail info rows (the shared facts both the owned game page and the ghost modal show) as PURE logic:
 * one ordered list of (label, value) rows built from the metadata sources, unknown rows hidden so no row ever reads
 * "Label: " with nothing after it. Rendering lives in gameinfo_ui.cpp; this header + gameinfo_rows.cpp hold the
 * assembly alone so it is testable headless (test_gameinfo_rows.cpp). Mirrors src/common/gameinfo.cpp's own
 * "one fact, plain words, never plot" discipline. */
#include <string>
#include <vector>

namespace gameinfo_rows {

/* One row: a label and a value. A label-less row (a critic score, the blurb) states its value alone. */
struct Row {
    std::string label, value;
};

/* A plain text source of one fact (the section query's answers): label + value, value empty = "we do not know". */
struct Fact {
    std::string label, value;
};

struct Input {
    std::vector<Fact> facts;          // the metadata answers for this game, in display order (the section query's facts)
    std::string console;              // console display name ("Nintendo 64")
    std::string players, year;        // already-displayed strings ("1-4 players" / "1999")
    int online_players = 0;           // online seats when the game plays online (0 = no online play): folded into the Players row ("1-4 players, 4 online")
    std::string age_rating;           // "T" or "ESRB T" - folded into the Released row ("1999 - Rated T")
    std::vector<std::string> scores;  // critic scores, display strings ("Metacritic 92")
    std::string description;          // blurb or generated description; may be empty
    std::vector<Row> owned;           // the owned game's own rows (play time / launches / last played), drawn last
};

/* The rows in display order. Each row keeps its own value: a row with nothing to say is dropped, never shown
 * with an empty label or a lone colon. Players (with the online seats) and the year (with the age rating) are
 * merged into single rows; a repeated fact stays one row (the first answer wins). */
std::vector<Row> build(const Input& in);

}  // namespace gameinfo_rows
