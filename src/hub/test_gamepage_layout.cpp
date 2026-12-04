#include "game_page_layout.h"
#include "score_logic.h"

#include <cmath>
#include <cstdio>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

int main() {
    using namespace hubui::gp;

    /* ---- tiers: the sheet's height in spacing units ---- */
    CHECK(tier_for(1080.f, 8.f) == Tier::Full);      // 1080p at 100 %
    CHECK(tier_for(900.f, 8.f) == Tier::Full);
    CHECK(tier_for(760.f, 8.f) == Tier::Full);       // boundary: 95 units
    CHECK(tier_for(759.f, 8.f) == Tier::Compact);
    CHECK(tier_for(720.f, 8.f) == Tier::Compact);    // 1280x720 at 100 %
    CHECK(tier_for(600.f, 8.f) == Tier::Compact);    // 1024x600 at 100 %
    CHECK(tier_for(1080.f, 12.f) == Tier::Compact);  // 1080p at 150 %
    CHECK(tier_for(768.f, 12.f) == Tier::Compact);   // boundary: 64 units
    CHECK(tier_for(767.f, 12.f) == Tier::Tight);
    CHECK(tier_for(720.f, 12.f) == Tier::Tight);     // 720p at 150 %
    CHECK(tier_for(600.f, 12.f) == Tier::Tight);     // 1024x600 at 150 %
    CHECK(tier_for(1080.f, 16.f) == Tier::Compact);  // 1080p at 200 %
    CHECK(tier_for(900.f, 16.f) == Tier::Tight);     // 900p at 200 %
    CHECK(tier_for(512.f, 8.f) == Tier::Compact && tier_for(511.f, 8.f) == Tier::Tight);   // the desk pane at 1024x600 is about 440 tall: tight

    /* ---- header plan ---- */
    HeaderIn in;
    in.u = 8.f;
    in.play_w = 136.f; in.online_w = 146.f; in.more_w = 106.f; in.close_w = 106.f;   // full row = 494 + 3 gaps of 10 = 524

    /* 1920x1080 page: big cover, labels under the title */
    in.avail_w = 1872.f; in.sheet_h = 1080.f;
    HeaderPlan p = plan_header(in);
    CHECK(p.tier == Tier::Full && near(p.cover_h, 128.f) && near(p.cover_w, 166.4f) && near(p.text_x, 186.4f));
    CHECK(!p.beside && !p.icons && p.title_lines == 2 && p.time_line && near(p.buttons_w, 524.f) && near(p.btn_h, 44.f));

    /* 1280x720 page: compact header, labels beside the title */
    in.avail_w = 1232.f; in.sheet_h = 720.f;
    p = plan_header(in);
    CHECK(p.tier == Tier::Compact && near(p.cover_h, 68.f) && p.beside && !p.icons && p.title_lines == 1 && p.time_line);
    CHECK(p.cover_h < 128.f && p.btn_h < 44.f);   // smaller than the full header

    /* the desk pane at 1280x720: no Close; three labels still fit beside the title */
    HeaderIn pn = in;
    pn.close_w = 0.f; pn.avail_w = 800.f; pn.sheet_h = 640.f;
    p = plan_header(pn);
    CHECK(p.beside && !p.icons && near(p.buttons_w, 408.f));
    /* a long title that the labels would cut but the icons leave whole: icons */
    pn.title_w = 400.f;   // 691.6 - 408 - 16 = 267.6 < 400 <= 691.6 - 136 - 100 - 16 = 439.6
    p = plan_header(pn);
    CHECK(p.beside && p.icons);
    pn.title_w = 500.f;   // cut either way: keep the labels
    p = plan_header(pn);
    CHECK(p.beside && !p.icons);
    pn.title_w = 200.f;   // fits beside the labels
    p = plan_header(pn);
    CHECK(p.beside && !p.icons);
    pn.title_w = 0.f;
    /* the same width with a Close button: the labels give way to icons, still beside the title */
    pn.close_w = 106.f;
    p = plan_header(pn);
    CHECK(p.beside && p.icons && near(p.buttons_w, 136.f + 3.f * (40.f + 10.f)));
    CHECK(pn.avail_w - p.text_x - p.buttons_w - 16.f >= title_min_w(8.f));   // the title keeps its minimum

    /* 1024x600 at 150 %: tight, no cover, icons beside the title, play time joins the facts line */
    HeaderIn t;
    t.u = 12.f; t.avail_w = 976.f; t.sheet_h = 600.f;
    t.play_w = 144.f; t.online_w = 194.f; t.more_w = 149.f; t.close_w = 154.f;
    p = plan_header(t);
    CHECK(p.tier == Tier::Tight && p.cover_h == 0.f && p.text_x == 0.f && p.beside && p.icons && !p.time_line && near(p.btn_h, 54.f));

    /* ---- Mini: the desk pane at 150 % on 1280x720 (about 485 px tall), or at 125 % on 1024x600 ---- */
    CHECK(tier_for(485.f, 12.f) == Tier::Mini);      // 40 units
    CHECK(tier_for(395.f, 10.f) == Tier::Mini);      // 1024x600 at 125 %, the pane
    CHECK(tier_for(576.f, 12.f) == Tier::Tight && tier_for(575.f, 12.f) == Tier::Mini);   // boundary: 48 units
    CHECK(tier_for(600.f, 12.f) == Tier::Tight);     // the full-window page at 1024x600 150 % stays Tight
    HeaderIn m;
    m.u = 12.f; m.avail_w = 600.f; m.sheet_h = 485.f;
    m.play_w = 144.f; m.online_w = 194.f; m.more_w = 149.f; m.close_w = 0.f;
    p = plan_header(m);
    CHECK(p.tier == Tier::Mini && p.cover_h == 0.f && p.beside && p.icons && p.play_icon && !p.facts && !p.time_line && p.small_title);
    CHECK(near(p.btn_h, 48.f) && near(p.buttons_w, 3.f * 48.f + 2.f * 12.f) && p.title_lines == 1);
    CHECK(near(p.tabs_h, 48.f) && near(p.pad, 18.f) && near(p.body_gap, 12.f) && p.help_lines_max == 2);
    m.close_w = 154.f;   // the full-window page at Mini (720p at 200 %): Close is a fourth round button
    p = plan_header(m);
    CHECK(near(p.buttons_w, 4.f * 48.f + 3.f * 12.f));
    /* the other tiers keep their defaults */
    p = plan_header(in);
    CHECK(!p.play_icon && p.facts && !p.small_title && near(p.tabs_h, 40.f) && p.pad < 0.f && p.body_gap < 0.f && p.help_lines_max == 3);
    float pad = 0.f, gap = 0.f;
    sheet_spacing(Tier::Mini, 8.f, &pad, &gap);
    CHECK(near(pad, 12.f) && near(gap, 8.f));
    sheet_spacing(Tier::Tight, 8.f, &pad, &gap);
    CHECK(near(pad, 16.f) && near(gap, 10.f));
    sheet_spacing(Tier::Compact, 8.f, &pad, &gap);
    CHECK(pad < 0.f && gap < 0.f);
    CHECK(help_lines_max(Tier::Full) == 3 && help_lines_max(Tier::Compact) == 3 && help_lines_max(Tier::Tight) == 2 && help_lines_max(Tier::Mini) == 2);
    p = plan_header(t);   // 1024x600 at 150 %: Tight, a lower tab bar, less padding
    CHECK(near(p.tabs_h, 54.f) && near(p.pad, 24.f) && near(p.body_gap, 15.f) && p.help_lines_max == 2 && !p.play_icon && p.facts);

    /* very narrow: no cover, the buttons go under the title as icons */
    in.avail_w = 400.f; in.sheet_h = 700.f;
    p = plan_header(in);
    CHECK(p.cover_h == 0.f && !p.beside && p.icons && p.title_lines == 2);

    /* full tier but a narrow text column: icons under the title */
    in.avail_w = 600.f; in.sheet_h = 900.f;
    p = plan_header(in);
    CHECK(p.tier == Tier::Full && p.cover_h > 0.f && !p.beside && p.icons);

    /* ---- body ---- */
    CHECK(near(readable_w(1872.f, 8.f), 896.f));
    CHECK(near(readable_w(700.f, 8.f), 700.f));
    CHECK(near(readable_w(1872.f, 12.f), 1344.f));   // scales with the UI size

    AboutCols c = about_columns(1840.f, 8.f);   // 1920 wide page
    CHECK(c.side && near(c.side_w, 448.f) && near(c.main_w, 896.f) && near(c.side_x, 928.f));
    c = about_columns(1196.f, 8.f);             // 1280 wide page
    CHECK(c.side && c.main_w >= 640.f && near(c.side_x, c.main_w + 32.f) && c.side_x + c.side_w <= 1196.f + 0.01f);
    c = about_columns(960.f, 8.f);              // just wide enough: the main column keeps its minimum
    CHECK(c.side && near(c.main_w, 640.f) && near(c.side_w, 288.f));
    c = about_columns(940.f, 8.f);              // 1024 wide page, or the desk pane: one column
    CHECK(!c.side && near(c.main_w, 896.f));
    c = about_columns(500.f, 8.f);
    CHECK(!c.side && near(c.main_w, 500.f));
    for (float w = 300.f; w < 3000.f; w += 37.f) {   // never wider than the body, the main column never squeezed
        const AboutCols k = about_columns(w, 8.f);
        CHECK(k.main_w <= w + 0.01f);
        if (k.side) CHECK(k.main_w >= 640.f - 0.01f && k.side_w >= 288.f - 0.01f && k.side_x + k.side_w <= w + 0.01f);
    }

    /* ---- hosts ---- */
    const HostMetrics ov = host_metrics(false), pa = host_metrics(true);
    CHECK(ov.close_button && ov.footer_hints && !ov.keep_tab);
    CHECK(!pa.close_button && !pa.footer_hints && pa.keep_tab);

    /* the desk pane: room above the header for the focused Play button's glow (2.5 units) and a little air, whatever the padding */
    for (float u : {8.f, 10.f, 12.f}) {
        for (Tier tr : {Tier::Full, Tier::Compact, Tier::Tight, Tier::Mini}) {
            float pad = -1.f, gap = -1.f;
            sheet_spacing(tr, u, &pad, &gap);
            for (float pd : {pad, 2.f * u, 3.f * u}) {   // the tier's padding, or the sheet's own (2 units on a small pane, else 3)
                if (pd < 0.f) continue;
                CHECK(pd + pane_header_inset(pd, u) >= 2.5f * u + 0.01f);   // the glow fits, with air
                CHECK(near(pd + pane_header_inset(pd, u), std::max(pd, 3.f * u)));
            }
        }
    }
    CHECK(near(pane_header_inset(18.f, 12.f), 18.f));   // Mini at 150 %: 1.5 units of padding, 1.5 more above the header
    CHECK(near(pane_header_inset(24.f, 8.f), 0.f));     // 3 units: room enough, nothing changes

    /* a short desk pane: the Mini header, one help line, the slim banner; a taller pane (1280x720 at 100 %, 1080p) keeps its layout */
    CHECK(!pane_short_h(560.f, 8.f));        // 1280x720 at 100 %: the pane (its banner's place included) is about 560 tall: unchanged
    CHECK(!pane_short_h(920.f, 8.f));        // 1920x1080 at 100 %
    CHECK(!pane_short_h(920.f, 12.f));       // 1920x1080 at 150 % (77 units)
    CHECK(pane_short_h(440.f, 8.f));         // 1024x600 at 100 %: about 440
    CHECK(pane_short_h(485.f, 12.f));        // 1280x720 at 150 %
    CHECK(!pane_short_h(480.f, 8.f) && pane_short_h(479.f, 8.f));   // boundary: 60 units
    CHECK(pane_tier(446.f, 8.f, true) == Tier::Mini && pane_tier(446.f, 8.f, false) == Tier::Tight);   // the 1280x720 page under its banner stays Tight
    CHECK(pane_help_lines_max(Tier::Tight, true) == 1 && pane_help_lines_max(Tier::Mini, true) == 1);
    CHECK(pane_help_lines_max(Tier::Tight, false) == help_lines_max(Tier::Tight) && pane_help_lines_max(Tier::Full, false) == help_lines_max(Tier::Full));
    {
        HeaderIn h; h.avail_w = 600.f; h.sheet_h = 440.f; h.u = 8.f; h.play_w = 96.f; h.online_w = 120.f; h.more_w = 80.f;
        CHECK(plan_header(h).tier == Tier::Tight);
        h.short_pane = true;
        const HeaderPlan p = plan_header(h);
        CHECK(p.tier == Tier::Mini && p.play_icon && p.beside && !p.facts);   // one header line
        CHECK(near(p.tabs_h, 3.25f * 8.f) && near(p.body_gap, 0.5f * 8.f) && near(p.pad, 1.25f * 8.f) && p.help_lines_max == 1);   // a little less air
    }

    /* ---- backdrop: the art fills the band without stretching, the scrim fades it into the page ---- */
    {
        Uv a = backdrop_uv(640.f, 480.f, 1000.f, 250.f, 0.45f);   // a 4:3 screenshot in a 4:1 band: a horizontal slice around 45 %
        CHECK(near(a.u0, 0.f) && near(a.u1, 1.f) && near(a.v1 - a.v0, 0.3333f) && near((a.v0 + a.v1) * 0.5f, 0.45f));
        Uv t = backdrop_uv(100.f, 140.f, 1000.f, 250.f, 0.f);     // a tall box cover, top slice: starts at its top edge
        CHECK(near(t.v0, 0.f) && near(t.v1, (100.f / 140.f) / 4.f));
        Uv b = backdrop_uv(100.f, 140.f, 1000.f, 250.f, 1.f);     // bottom slice: ends at the bottom edge
        CHECK(near(b.v1, 1.f));
        Uv w = backdrop_uv(1600.f, 200.f, 1000.f, 250.f, 0.5f);   // wider than the band: a centred vertical slice
        CHECK(near(w.v0, 0.f) && near(w.v1, 1.f) && near(w.u1 - w.u0, 0.5f) && near(w.u0, 0.25f));
        Uv z = backdrop_uv(0.f, 10.f, 100.f, 10.f, 0.5f);         // nothing to crop
        CHECK(near(z.u0, 0.f) && near(z.v1, 1.f));
        const BackdropLook dark = backdrop_look(false), light = backdrop_look(true);
        CHECK(dark.art_bright < 1.f && near(light.art_bright, 1.f));    // dark themes darken the art, light ones wash it out
        CHECK(light.scrim_top > dark.scrim_top);
        CHECK(near(backdrop_scrim_at(dark, 0.f), dark.scrim_top) && near(backdrop_scrim_at(dark, dark.mid_t), dark.scrim_mid) && near(backdrop_scrim_at(dark, 1.f), 1.f));
        CHECK(near(backdrop_scrim_at(dark, -1.f), dark.scrim_top) && near(backdrop_scrim_at(dark, 2.f), 1.f));
        float prev = 0.f;
        bool rising = true;
        for (int i = 0; i <= 20; ++i) { const float s = backdrop_scrim_at(light, (float)i / 20.f); rising = rising && s >= prev; prev = s; }
        CHECK(rising);
        for (const BackdropLook& l : {dark, light}) {   // the two scrim layers: the first stays within 0..1, no step at mid_t
            CHECK(backdrop_scrim_end_a(l) > l.scrim_mid && backdrop_scrim_end_a(l) <= 1.f);
            CHECK(std::fabs(backdrop_scrim_at(l, l.mid_t - 0.001f) - backdrop_scrim_at(l, l.mid_t + 0.001f)) < 0.01f);
        }
        CHECK(!is_light_color(0xFF2A1F1Au) && is_light_color(0xFFF4F2F0u) && !is_light_color(0xFF000000u) && is_light_color(0xFFFFFFFFu));
    }

    /* ---- review scores: a 0-100 value for the badge colour (the badge shows the original text) ---- */
    {
        using namespace hubui::score;
        auto n = [](const char* l, const char* t) { return normalize(l, t); };
        CHECK(near(n("Metacritic", "92/100"), 92.f) && near(n("Metacritic", "92"), 92.f) && near(n("OpenCritic", "90"), 90.f));
        CHECK(near(n("IGN", "9.5/10"), 95.f) && near(n("IGN", "9.5"), 95.f) && near(n("GameSpot", "9,5/10"), 95.f));
        CHECK(near(n("Famitsu", "37/40"), 92.5f) && near(n("Famitsu", "37"), 92.5f) && near(n("Famitsu", "9/9/10/9"), 92.5f));
        CHECK(near(n("Edge", "8/10"), 80.f) && near(n("Edge", "8"), 80.f));
        CHECK(near(n("AllGame", "4.5/5"), 90.f) && near(n("AllGame", "4/5 stars"), 80.f) && near(n("Common Sense", "3 stars"), 60.f));
        CHECK(near(n("GameRankings", "91.5%"), 91.5f) && near(n("Nintendo Power", "8.5 out of 10"), 85.f));
        CHECK(near(n("1UP.com", "A-"), 90.f) && near(n("EGM", "B+"), 87.f) && near(n("GamesRadar", "C"), 73.f) && near(n("X", "F"), 40.f) && near(n("X", "A+"), 97.f));
        CHECK(near(n("1UP.com", "A\xE2\x88\x92"), 90.f));   // U+2212 minus, as Wikipedia writes it
        CHECK(near(n("Metacritic", "PS2: 85/100"), 85.f) && near(n("GameSpot", "X360 9/10"), 90.f) && near(n("IGN", "3DS 8/10"), 80.f));   // a console's name is not the score
        CHECK(near(n("Metacritic", "92/100 (PC)"), 92.f));
        CHECK(n("IGN", "") < 0.f && n("IGN", "N/A") < 0.f && n("X", "Excellent") < 0.f && n("X", "Average") < 0.f && n("X", "5/0") < 0.f && n("X", "250") < 0.f);
        CHECK(near(n("X", "120/100"), 100.f));   // clamped
        CHECK(band(92.f) == Band::High && band(75.f) == Band::High && band(74.9f) == Band::Mid && band(50.f) == Band::Mid && band(49.f) == Band::Low && band(-1.f) == Band::None);
        CHECK(letter_grade("B") > 80.f && letter_grade("8") < 0.f && letter_grade("E") < 0.f);
        auto sp = parse_spec("Metacritic=92/100;OpenCritic=90; IGN = 9.5/10 ;bad;=7;Edge=;Famitsu=37/40");
        CHECK(sp.size() == 4 && sp[0].first == "Metacritic" && sp[0].second == "92/100" && sp[2].first == "IGN" && sp[2].second == "9.5/10" && sp[3].first == "Famitsu");
        CHECK(parse_spec("").empty());
        auto rows = wrap_rows({100.f, 100.f, 100.f, 300.f}, 10.f, 320.f);   // 100+10+100+10+100 = 320 fits; 300 wraps
        CHECK(rows.size() == 4 && rows[0] == 0 && rows[2] == 0 && rows[3] == 1);
        auto lone = wrap_rows({500.f, 50.f}, 10.f, 320.f);                  // too wide for any row: a row of its own
        CHECK(lone[0] == 0 && lone[1] == 1);
    }

    if (fails) { std::printf("%d failure(s)\n", fails); return 1; }
    std::printf("hub_gamepage_test ok\n");
    return 0;
}
