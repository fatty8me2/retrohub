#pragma once
/* Game page layout rules (no ImGui), shared by both hosts of the page (game_page_view.cpp): the full-window page over the hub
 * (Traditional) and the Library desk's right-hand pane. Unit tested by hub_gamepage_test.
 *
 *  - The pinned header shrinks on a short sheet (a 1024x600 or 1280x720 window, a UI size of 150 % or more, the desk pane): a smaller
 *    cover, a one-line title, the buttons beside the title, and round icon buttons when the labels do not fit. The scrolling body keeps
 *    the rest of the height.
 *  - The body keeps text and option rows at a readable width on a wide sheet; the About tab gets a second column when there is room.
 * Every length is in pixels; `u` is one spacing unit (ui::sp(1)), so the rules scale with the UI size. */

#include <algorithm>

namespace hubui::gp {

enum class Tier { Full, Compact, Tight, Mini };

/* How roomy the header may be, from the sheet's height. Full: 1080p (and 900p) at 100 %. Compact: 720p and 600p at 100 %, 1080p at
 * 150 % and 200 %. Tight: 720p and 600p at 150 %, 900p at 200 %, and the desk pane on a 1024x600 window. Mini: the desk pane at 150 % on
 * a 1280x720 window, or at 125 % on 1024x600: one header line (the title in the body font, icon buttons), lower tabs, less padding, so
 * the body keeps about half the pane. */
inline Tier tier_for(float sheet_h, float u) {
    if (sheet_h >= 95.f * u) return Tier::Full;
    if (sheet_h >= 64.f * u) return Tier::Compact;
    if (sheet_h >= 48.f * u) return Tier::Tight;
    return Tier::Mini;
}

struct HeaderIn {
    float avail_w = 0.f;   // the header's width
    float sheet_h = 0.f;   // the sheet's height (the whole window for the full-window page, the pane's height in the desk)
    float u = 8.f;         // one spacing unit
    float play_w = 0.f;    // Play / Resume with its label
    float online_w = 0.f;  // Play Online (or "Offline only" / "Online soon") with its label
    float more_w = 0.f;    // More with its label
    float close_w = 0.f;   // Close with its label; 0 = no Close button (the desk pane)
    float aspect = 1.3f;   // cover width / height
    float title_w = 0.f;   // the title's width on one line in the compact title font (0 = unknown): icons win when they let it show whole
    bool short_pane = false;   // a short desk pane (pane_short_h): the Mini header whatever the height
};

struct HeaderPlan {
    Tier tier = Tier::Full;
    float cover_h = 0.f, cover_w = 0.f;   // 0 = no cover
    float text_x = 0.f;    // left edge of the title column, from the header's left
    float btn_h = 0.f;     // button height
    float gap = 0.f;       // between buttons
    bool icons = false;    // Play Online, More and Close are round icon buttons (their names in tooltips); Play keeps its label
    bool beside = false;   // the buttons sit at the right end of the title line (true) or on a row under the title text (false)
    float buttons_w = 0.f; // the button row's width as planned
    int title_lines = 1;   // the title wraps to at most this many lines (then "...")
    bool time_line = true; // the play-time line has a line of its own (false: it joins the facts line)
    /* Tight and Mini only (the defaults keep the other tiers as they were) */
    bool play_icon = false;   // Play is a round icon button too (its name in the tooltip)
    bool facts = true;        // the facts line shows (Mini: the title's tooltip carries it)
    bool small_title = false; // the title in the bold body font
    float tabs_h = 0.f;       // tab bar height (5 units; Tight 4.5, Mini 4)
    float pad = -1.f;         // the sheet's padding (-1 = the sheet's own choice; Tight 2 units, Mini 1.5)
    float body_gap = -1.f;    // between header, body and footer (-1 = the sheet's own; Tight 1.25 units, Mini 1)
    int help_lines_max = 3;   // the Settings tab's help strip keeps at most this many lines (Tight and Mini 2)
};

/* The most lines the Settings tab's help strip keeps (the rest of a long help is cut with "..."): 3, or 2 on a short sheet. */
inline int help_lines_max(Tier t) { return (t == Tier::Tight || t == Tier::Mini) ? 2 : 3; }

/* A short desk pane (a 1024x600 window, 150 % UI size on 1280x720; `pane_h` = the pane's whole height, the setup banner's place
 * included: under 60 units) gives its body every line it can, so a few whole option rows show on the Settings tab:
 *   - the page uses the Mini header (one line: the title, round icon buttons; lower tabs, less padding) whatever its own tier;
 *   - the help strip keeps ONE line (heading and help run in, cut with "..."; the whole help is its tooltip, and shows on a taller pane);
 *   - the tab's lead line ("Changes here are for this game only ...") is left out;
 *   - the setup banner above the pane is one slim line (the title and its buttons, the steps in its tooltip, less padding).
 * A taller pane (1280x720 at 100 % and up) and the full-window page keep their layout. */
constexpr float kPaneShortUnits = 60.f;
inline bool pane_short_h(float pane_h, float u) { return pane_h < kPaneShortUnits * u; }
inline Tier pane_tier(float sheet_h, float u, bool short_pane) { return short_pane ? Tier::Mini : tier_for(sheet_h, u); }
inline int pane_help_lines_max(Tier t, bool short_pane) { return short_pane ? 1 : help_lines_max(t); }
/* ... and a little less air than Mini: the gaps between header, body and footer 0.5 units (Mini 1), the tab bar 3.25 units (Mini 4), the
 * padding 1.25 units (Mini 1.5; the header still starts low enough for the focused Play button's glow, pane_header_inset) */
constexpr float kPaneShortGapUnits = 0.5f, kPaneShortTabsUnits = 3.25f, kPaneShortPadUnits = 1.25f;

/* The sheet padding and gaps of a tier (they are set before the header is laid out): Tight 2 and 1.25 units, Mini 1.5 and 1, the
 * others the sheet's own (-1). */
inline void sheet_spacing(Tier t, float u, float* pad, float* body_gap) {
    *pad = t == Tier::Mini ? 1.5f * u : t == Tier::Tight ? 2.f * u : -1.f;
    *body_gap = t == Tier::Mini ? 1.f * u : t == Tier::Tight ? 1.25f * u : -1.f;
}

inline float title_min_w(float u) { return 28.f * u; }   // the title column never gets narrower than this beside the buttons

/* The desk pane cuts off whatever is drawn past its edge. A focused Play button glows 2.5 units past its edge (ui_kit.cpp glow), so in the
 * pane the header starts lower when the sheet's padding leaves less than that plus half a unit of air above it (Tight 2, Mini 1.5, a small
 * pane 2 units). The full-window page keeps its layout (it is the whole window). */
constexpr float kPlayGlowUnits = 2.5f, kGlowAirUnits = 0.5f;
inline float pane_header_inset(float pad, float u) { return std::max(0.f, (kPlayGlowUnits + kGlowAirUnits) * u - pad); }

inline HeaderPlan plan_header(const HeaderIn& in) {
    const float u = in.u;
    HeaderPlan p;
    p.tier = pane_tier(in.sheet_h, u, in.short_pane);
    p.tabs_h = 5.f * u;
    if (p.tier == Tier::Mini) {   // one line: the title (cut with "...") and round icon buttons beside it, Play included
        p.btn_h = 4.f * u;
        p.gap = 1.f * u;
        p.beside = p.icons = p.play_icon = true;
        p.facts = p.time_line = false;
        p.small_title = true;
        const int n = in.close_w > 0.f ? 4 : 3;
        p.buttons_w = (float)n * p.btn_h + (float)(n - 1) * p.gap;
        p.tabs_h = 4.f * u;
        sheet_spacing(p.tier, u, &p.pad, &p.body_gap);
        p.help_lines_max = 2;
        if (in.short_pane) {   // a short desk pane: a little less air (pane_short_h)
            p.tabs_h = kPaneShortTabsUnits * u;
            p.body_gap = kPaneShortGapUnits * u;
            p.pad = kPaneShortPadUnits * u;
            p.help_lines_max = 1;
        }
        return p;
    }
    p.cover_h = p.tier == Tier::Full ? 16.f * u : p.tier == Tier::Compact ? 8.5f * u : 0.f;
    if (in.avail_w < 60.f * u) p.cover_h = 0.f;   // a very narrow sheet: the title gets the width
    p.cover_w = p.cover_h * in.aspect;
    p.text_x = p.cover_w > 0.f ? p.cover_w + 2.5f * u : 0.f;
    p.btn_h = p.tier == Tier::Full ? 5.5f * u : p.tier == Tier::Compact ? 5.f * u : 4.5f * u;
    p.gap = 1.25f * u;
    const int extra = in.close_w > 0.f ? 3 : 2;   // buttons after Play
    const float full = in.play_w + in.online_w + in.more_w + in.close_w + p.gap * (float)extra;
    const float icons = in.play_w + (p.btn_h + p.gap) * (float)extra;
    const float text_w = std::max(0.f, in.avail_w - p.text_x);
    const float title_gap = 2.f * u;
    if (p.tier == Tier::Full) {   // room to spare: title, facts and play time, then the buttons under them
        p.beside = false;
        p.icons = full > text_w;
        p.title_lines = 2;
    } else if (text_w - full - title_gap >= title_min_w(u) &&
               !(in.title_w > text_w - full - title_gap && in.title_w <= text_w - icons - title_gap)) {   // labels, unless only icons keep the title whole
        p.beside = true;
    } else if (text_w - icons - title_gap >= title_min_w(u)) {
        p.beside = true;
        p.icons = true;
    } else {
        p.beside = false;
        p.icons = full > text_w;
        p.title_lines = p.tier == Tier::Compact ? 2 : 1;
    }
    p.buttons_w = p.icons ? icons : full;
    p.time_line = p.tier != Tier::Tight;
    if (p.tier == Tier::Tight) {   // a little lower tab bar and less padding; the help strip keeps two lines
        p.tabs_h = 4.5f * u;
        p.help_lines_max = 2;
        sheet_spacing(p.tier, u, &p.pad, &p.body_gap);
    }
    return p;
}

/* ---- body ---- */

/* Text and option rows stop at about 900 px (100 % UI size), like the kit's option rows. */
inline float readable_w(float avail, float u) { return std::min(avail, 112.f * u); }

/* The About tab on a wide body: the main column (description, the game's sections) and a side column (play-time stats, facts). */
struct AboutCols {
    bool side = false;
    float main_w = 0.f;
    float side_x = 0.f;    // from the body's left
    float side_w = 0.f;
};
inline AboutCols about_columns(float avail, float u) {
    AboutCols c;
    const float main_min = 80.f * u, side_min = 36.f * u, side_max = 56.f * u, gap = 4.f * u;
    if (avail >= main_min + gap + side_min) {
        c.side = true;
        c.side_w = std::max(side_min, std::min(side_max, avail * 0.32f));
        c.side_w = std::min(c.side_w, avail - gap - main_min);   // the main column keeps at least main_min
        c.main_w = std::min(readable_w(avail, u), avail - gap - c.side_w);
        c.side_x = c.main_w + gap;
    } else {
        c.main_w = readable_w(avail, u);
    }
    return c;
}

/* ---- backdrop: the game's soft background art behind the header (game_page_view.cpp draw_backdrop) ---- */

/* How the art is toned down so the header text stays readable: the art is drawn at `art_bright` (1 = as it is), then the sheet's own
 * background colour lies over it, `scrim_top` opaque at the top edge, `scrim_mid` at `mid_t` of the band, fully opaque at the band's
 * bottom (the tab bar), so the art fades into the page. A light theme washes the art out (light scrim) instead of darkening it.
 * The scrim is two layers, so no edge of one meets the other mid-band (a seam shows there): a rounded one over the whole band, rising in
 * a straight line through (mid_t, scrim_mid) to scrim_end_a(), and a plain one from nothing at mid_t to opaque at the bottom. */
struct BackdropLook {
    float art_bright = 0.74f;
    float scrim_top = 0.30f, scrim_mid = 0.58f, mid_t = 0.55f;
};
inline BackdropLook backdrop_look(bool light_theme) {
    BackdropLook l;
    if (light_theme) { l.art_bright = 1.f; l.scrim_top = 0.52f; l.scrim_mid = 0.72f; }
    return l;
}
/* The first (whole-band) layer's opacity at the band's bottom. */
inline float backdrop_scrim_end_a(const BackdropLook& l) {
    const float m = std::max(1e-4f, l.mid_t);
    return std::max(0.f, std::min(1.f, l.scrim_top + (l.scrim_mid - l.scrim_top) / m));
}
/* The scrim's opacity at t (0 = the band's top, 1 = its bottom): the two layers over each other. */
inline float backdrop_scrim_at(const BackdropLook& l, float t) {
    t = std::max(0.f, std::min(1.f, t));
    const float a = std::min(1.f, l.scrim_top + (backdrop_scrim_end_a(l) - l.scrim_top) * t);
    const float b = t <= l.mid_t ? 0.f : (t - l.mid_t) / std::max(1e-4f, 1.f - l.mid_t);
    return 1.f - (1.f - a) * (1.f - b);
}
/* Is a colour light (perceived luminance over one half)? Packed like IM_COL32 (r | g << 8 | b << 16). */
inline bool is_light_color(unsigned int col) {
    const float r = (float)(col & 0xFF), g = (float)((col >> 8) & 0xFF), b = (float)((col >> 16) & 0xFF);
    return (0.299f * r + 0.587f * g + 0.114f * b) > 127.5f;
}
/* The part of a tw x th image that fills a bw x bh band without stretching (cropped, never letterboxed): uv0 / uv1 in 0..1. focus_y picks
 * which horizontal slice of a tall image shows (0 = its top, 0.5 = the middle). */
struct Uv { float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f; };
inline Uv backdrop_uv(float tw, float th, float bw, float bh, float focus_y) {
    Uv r;
    if (tw <= 0.f || th <= 0.f || bw <= 0.f || bh <= 0.f) return r;
    const float img = tw / th, band = bw / bh;
    if (img > band) {   // wider than the band: a centred vertical slice
        const float fw = band / img;
        r.u0 = (1.f - fw) * 0.5f;
        r.u1 = r.u0 + fw;
    } else {            // taller: a horizontal slice around focus_y
        const float fh = img / band;
        const float c = std::max(fh * 0.5f, std::min(1.f - fh * 0.5f, focus_y));
        r.v0 = c - fh * 0.5f;
        r.v1 = r.v0 + fh;
    }
    return r;
}

/* ---- hosts ---- */

/* What differs between the two hosts. The full-window page is modal: it has Close and a footer with the controller hints (it covers
 * the hub's footer). The desk pane sits beside the game list: no Close, and the hub's own footer carries its hints. */
struct HostMetrics {
    bool close_button = true;
    bool footer_hints = true;
    bool keep_tab = false;     // another game keeps the shown tab when it has it (the pane follows the list); the page opens on About
};
inline HostMetrics host_metrics(bool pane) {
    HostMetrics m;
    m.close_button = !pane;
    m.footer_hints = !pane;
    m.keep_tab = pane;
    return m;
}

}  // namespace hubui::gp
