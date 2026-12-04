#pragma once
/* RetroHub UI kit: palette, fonts, theme, vector icons, custom-drawn widgets, cover-art drawing.
 * Depends only on Dear ImGui (+ SDL_Texture handles); no app state, so main.cpp stays about the pages. */

#include "imgui.h"
#include "theme.h"
#include "glyph_logic.h"

#include <string>
#include <vector>

struct SDL_Texture;

namespace ui {

extern float S;                 // DPI scale (1.0 = 96 dpi) times the player's UI size
extern bool reduce_motion;      // Settings > Reduce motion: no slides, pans, spins or shelf tilt (anim() snaps; animations check it)
extern hubglyph::Kind pad_kind; // family of the pad in use (glyph_ui.cpp keeps it current): hints print Xbox / PlayStation / Switch labels
inline float sp(float n) { return n * 8.f * S; }   // 8-pt spacing scale: sp(1)=8px, sp(0.5)=4px, sp(2)=16px ...

struct Fonts {
    ImFont *cap = nullptr, *body = nullptr, *bold = nullptr, *h2 = nullptr, *title = nullptr, *hero = nullptr, *big = nullptr;
    /* Small atlas fonts (2x vertical oversampling) for text drawn much smaller than the fonts above, e.g. the fine print on a
     * game case's back: shrinking a 15-19 px glyph to ~7 px drops its 1-px strokes ("GENRE" read "GFNRF"). */
    ImFont *tiny = nullptr, *tiny_bold = nullptr;
};
extern Fonts F;

/* ---- palette: one accent, neutral surfaces, semantic colours ---- */
extern ImU32 BG;
extern ImU32 SIDEBAR;
extern ImU32 PANEL;
extern ImU32 PANEL2;
extern ImU32 PANEL3;
extern ImU32 HAIRLINE;
extern ImU32 TEXT;
extern ImU32 TEXT2;
extern ImU32 TEXT3;
extern ImU32 ACCENT;
extern ImU32 GOOD;
extern ImU32 BAD;
extern ImU32 WARN;
extern ImU32 FRAME;
extern ImU32 FRAME_HOV;
extern ImU32 FRAME_ACT;
extern ImU32 HILITE;
extern ImU32 GHOST;
extern ImU32 HERO_BASE;
extern ImU32 SCRIM;
extern ImU32 WASH, WASH2, NOART0, NOART1, RING, ON_WASH, PILL_FG;   // friend-game cover tiles (see theme.h)

/* Runtime palette (theme.h presets): these globals are rewritten by apply_palette(), so colours are looked up at draw time. */
void apply_palette(const hubtheme::Palette& p);
ImU32 veil(float a);                       // HILITE (white on dark themes, black on light ones) at alpha 0..1
ImU32 mix(ImU32 a, ImU32 b, float t);
ImU32 with_alpha(ImU32 c, float a);        // sets alpha (0..1)
ImU32 scale_alpha(ImU32 c, float k);       // multiplies alpha
float anim(float& v, float target, float rate = 14.f);   // time-based smoothing using io.DeltaTime; returns v

void setup_fonts(float scale);
void setup_theme(float scale);

/* ---- drawing primitives ---- */
void gradient_round_rect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 c0, ImU32 c1, float rounding);   // diagonal
/* One colour whose alpha ramps from a_top (y=p0) to a_bot (y=p1); flags = ImDrawFlags_RoundCorners*. */
void vfade_round_rect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 col, float rounding, ImDrawFlags flags, float a_top, float a_bot);
/* Same, ramping left (p0.x) to right (p1.x). */
void hfade_round_rect(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 col, float rounding, ImDrawFlags flags, float a_left, float a_right);
void shadow(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float rounding, float strength = 1.f, float dy = 0.f);   // layered soft shadow
void glow(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float rounding, ImU32 col, float amount);                // outer coloured halo
void focus_ring(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float rounding);   // bright animated ring for keyboard/gamepad focus
void shimmer(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float rounding, ImU32 base = PANEL2);   // skeleton block with moving highlight
void text_shadowed(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 col, const char* text);

/* Word-wraps to at most max_lines lines; the last line is cut with "..." when the text does not fit. */
std::vector<std::string> wrap_lines(ImFont* f, float size, const std::string& text, float max_w, int max_lines);
std::string ellipsize(ImFont* f, float size, const std::string& text, float max_w);

/* ---- icons ---- */
enum class Icon { None, Home, Globe, Cloud, Gamepad, Gear, Info, Search, Refresh, Plus, Star, StarFilled, Play, ChevronL, ChevronR,
                  Dots, Folder, Close, Check, Bolt };
void icon(ImDrawList* dl, Icon ic, ImVec2 center, float size, ImU32 col);

/* ---- widgets (custom drawn; all honour gamepad/keyboard focus) ---- */
bool button(const char* label, ImVec2 size = ImVec2(0, 0), bool primary = false, bool enabled = true, Icon ic = Icon::None);
bool icon_button(const char* id, Icon ic, float size, bool active = false, const char* tooltip = nullptr, ImU32 active_col = ACCENT);
bool chip(const char* label, bool on, ImU32 col);
/* Inside a modal: true on the frame B (pad) or Esc is pressed while this modal has the focus. ImGui never closes modals on its own. */
bool modal_back();
/* Menu sounds for a custom widget, as the widgets above use them: Move when the focus lands on it, Select when it is pressed. */
void item_sound(bool focused, bool pressed);
/* Pill-style segmented control; returns the (possibly new) selected index. */
int segmented(const char* id, const char* const* labels, int n, int cur, int hot = -1);
/* `hot` (>= 0) marks one segment as the main attraction: a logo-palette (cyan to pink, tinted by the theme accent) gradient border and
 * glow when unselected, a full gradient fill with dark text when selected. One soft shimmer every few seconds (none under Reduce motion). */
float pill_at(ImDrawList* dl, ImVec2 p, const char* text, ImU32 bg, ImU32 fg = IM_COL32_WHITE, ImFont* font = nullptr);
void pill(const char* text, ImU32 bg, ImU32 fg = IM_COL32_WHITE);
/* Controller/keyboard hint ("(A) Play"). Draws at p, returns the width used. pad = show the gamepad glyph, else the key cap. */
float key_hint(ImDrawList* dl, ImVec2 p, bool pad, const char* pad_btn, const char* key, const char* label);
float key_hint_width(bool pad, const char* pad_btn, const char* key, const char* label);

/* ---- cover art ---- */
/* Draws `tex` inside [p0,p1]: cropped to fill when the aspect fits the tile, otherwise letterboxed over a
 * dimmed, magnified copy of itself so the tile never looks empty. brightness 1 = normal, <1 = dimmed. */
void draw_art(ImDrawList* dl, SDL_Texture* tex, int tw, int th, ImVec2 p0, ImVec2 p1, float rounding, float brightness = 1.f,
              float alpha = 1.f);
/* Always crops to fill (used for ambient backdrops). */
void draw_art_bg(ImDrawList* dl, SDL_Texture* tex, int tw, int th, ImVec2 p0, ImVec2 p1, float rounding, float brightness, float alpha = 1.f);

/* Full-window backdrop behind a game page opened over the hub: the cover's own colours as a blurred mesh (a vertical gradient of `c0`/`c1` while
 * there is no art or it is still loading), the cover stretched to cover at `art_brightness`, and dark scrims top and bottom so text on top reads.
 * `c0`/`c1` are the fallback pair (entry / console colours). */
void draw_game_backdrop(ImDrawList* dl, SDL_Texture* tex, int tw, int th, ImU32 c0, ImU32 c1, ImVec2 p0, ImVec2 p1,
                        float art_brightness = 0.25f, float alpha = 1.f);

} // namespace ui

/* RetroHub brand mark: the "Candy D-pad" (violet D-pad cross with four candy buttons and a play glyph), vector-drawn to match
 * assets/brand/retrohub-mark.svg (hinted per size, like the .ico). `pos` is the top-left, `size` the square's edge in pixels. No texture needed. */
void ui_draw_brand_logo(ImDrawList* dl, ImVec2 pos, float size);
/* The "RetroHub" wordmark (violet, yellow "o", pink hard shadow) built from round-capped strokes. `pos` = top-left of the cap box,
 * `cap_h` = cap height in px, `alpha` 0..1, `light_bg` picks the darker violet for light themes. Returns the width drawn. */
float ui_draw_brand_wordmark(ImDrawList* dl, ImVec2 pos, float cap_h, float alpha, bool light_bg);
