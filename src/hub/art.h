#pragma once
/* Cover art for the library: box art / title screens fetched on demand from the
 * libretro-thumbnails project (the same source RetroArch uses), cached on disk,
 * uploaded to SDL textures. Nothing is shipped with the app.
 *
 * Usage from the UI thread:
 *   hubart::init(renderer, hub::data_dir() + "art\\");
 *   every frame: hubart::pump();
 *   when drawing a card: if (SDL_Texture* t = hubart::get(entry, hubart::Kind::Boxart, &w, &h)) draw it,
 *                        else draw the gradient placeholder (a fetch is queued automatically). */

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct SDL_Renderer;
struct SDL_Texture;

namespace hub { struct GameEntry; }

namespace hubart {

/* Boxart: the front cover (libretro-thumbnails Named_Boxarts; for Switch, the game's own icon from its .nup / an online cover).
 * Title / Snap: a title screen / in-game screenshot (libretro Named_Titles / Named_Snaps).
 * FullCover: a scan of the whole cover sheet laid flat, left to right BACK | SPINE | FRONT (GameTDB "coverfull"); only GameCube,
 * Wii U, DS and 3DS games have one, every other game gets nullptr (remembered as a miss like the other kinds). The spine strip is
 * the part between two equal-width covers: see fullcover_split() below. */
enum class Kind { Boxart, Title, Snap, FullCover };

/* Splits a FullCover image of w x h pixels into its three parts, given the front cover's expected width / height ratio (the case's
 * cover aspect). Outputs x ranges in pixels: back [0, back_x1), spine [back_x1, front_x0), front [front_x0, w). Uses equal-width back
 * and front; when the computed spine is implausible (< 2% or > 14% of w) falls back to a 5% spine. Pure, no texture needed. */
void fullcover_split(int w, int h, float front_aspect, int* back_x1, int* front_x0);

void init(SDL_Renderer* renderer, const std::string& cache_dir);
void shutdown();

/* Upload finished downloads to textures; cheap when idle. Call once per frame. */
void pump();

/* Texture if available; otherwise nullptr and a background fetch is queued
 * (at most once per game+kind per session; misses are remembered on disk so
 * a game without art isn't re-requested every launch). */
SDL_Texture* get(const hub::GameEntry& game, Kind kind, int* w, int* h);

/* Same, for catalog entries the player doesn't own (no GameEntry): by system + No-Intro name. */
SDL_Texture* get_by_name(const std::string& system_short, const std::string& nointro_name, Kind kind, int* w, int* h);

/* Cover for a friend's game you do not own (Kind::FullCover too: GameCube / Wii U / DS / 3DS): same name resolution as an owned copy (catalog, serial/crc from the key,
 * DAT title, fuzzy title) so it gets the same art; loads that system's DAT on demand even if you own nothing there. */
SDL_Texture* get_ghost(const std::string& system_short, const std::string& key, const std::string& catalog_id,
                       const std::string& title, Kind kind, int* w, int* h, const std::string& hint = "");

/* ---- audit (UI thread): what a texture slot holds, without queueing anything ---- */
enum class SlotState { None, Pending, Ready, Failed };
struct SlotInfo { SlotState state = SlotState::None; int w = 0, h = 0; std::string name, err; bool transient = false; };
std::string game_slot_id(const std::string& key, Kind kind);
std::string ghost_slot_id(const std::string& system_short, const std::string& key, const std::string& title, Kind kind);
SlotInfo slot_info(const std::string& slot_id);

/* The public https address the game's box art was downloaded from (Discord Rich Presence shows the cover by URL), "" when the box art
 * is not loaded yet, is the game package's own icon, or its address is unknown. UI thread; reads one tiny file (<cache>.png.src). */
std::string boxart_source_url(const hub::GameEntry& game);

/* The catalog id the loose title match gives a game of that console ("" = none): the rule ghost art uses, so the ghost list can drop games you own. */
std::string catalog_id_for(const std::string& system_short, const std::string& title);

/* The No-Intro name already cached for a game key (names.json), "" if none. Cheap: never loads a DAT or touches the network. */
std::string cached_name(const std::string& key);

/* ---- the game page's background art ("backdrop") ----
 * The game's in-game screenshot (Kind::Snap), else its title screen (Kind::Title), else its box art (every Boxart source, the fallback
 * URL below included), turned ON THE ART WORKER into a small, softly blurred copy (at most kBackdropMax px a side) that the page draws
 * stretched with linear filtering: nothing is blurred per frame and the UI thread only uploads the small result. nullptr while it is
 * being made, when the game has no art at all, or while "Download cover art" is off. queue = false: only look (a slot that is ready is
 * returned), never start a job (the desk cursor is still moving, a game runs). boxart = false: never from the box art (the player gave
 * the game a cover of their own; only a screenshot / title screen then). *from = the art it was made from. */
constexpr int kBackdropMax = 192;
SDL_Texture* backdrop(const hub::GameEntry& game, int* w, int* h, Kind* from = nullptr, bool queue = true, bool boxart = true);

/* ---- last-resort box art from a URL ----
 * Called on the UI thread for a game whose every normal Boxart source missed (libretro-thumbnails, GameTDB, a Switch package icon), when
 * a get() / get_ghost() / backdrop() call sees that slot again. It returns an https URL of a PNG / JPEG image for the game, or "" when it
 * has none (yet). "" is never remembered: the provider is asked again on a later call (after 1 s, then 2, 4 ... up to 60 s), so one
 * whose own lookup is still running can answer later. The art worker downloads the URL (the same queue and politeness gate as every
 * other cover, at most 8 MB, Content-Type image/png or image/jpeg only, https only: see detail::fallback_url_ok) and caches the image as
 * <cache>/<system>/boxart/url_<hash>.png; a URL that is not found or not an image is remembered as a miss for that URL only (and not
 * fetched again while the provider keeps giving it). Pass an empty function to turn it off. UI thread only (set and called there). */
using UrlProvider = std::function<std::string(const hub::GameEntry&)>;
void set_fallback_url_provider(UrlProvider provider);

/* Average saturated colour of a texture returned by get() (packed r|g<<8|b<<16|255<<24), 0 if unknown / greyscale. */
uint32_t average_color(SDL_Texture* tex);

/* An 8x8 box-averaged copy of the art as 64 packed colours (row-major, IM_COL32 layout): made once when the art is uploaded and freed with it
 * (nullptr = unknown). Cases view draws it as a smooth colour mesh under a square icon. Valid until the next pump(). */
const uint32_t* blur_colors(SDL_Texture* tex);
/* The 8x8 RGBA box average (alpha-weighted) of an RGBA image, for headless tools; false when the image has no visible pixel (`out` is then not usable). */
bool blur8(const unsigned char* rgba, int w, int h, unsigned char out[8 * 8 * 4]);

bool enabled();             // user setting "Download cover art" (default on)
void set_enabled(bool on);

/* ---- internal, exposed for tests / headless tools (no renderer, no worker thread) ---- */
namespace detail {
void init_headless(const std::string& cache_dir);
/* Writes names.json / misses.json now (they are otherwise written at most every 2 s). Call before a headless process exits. */
void flush();
/* The pre-allocation image check: known format (PNG / JPEG), each side <= 8192 px, at most 16 Mpx. Header bytes only. */
bool image_header_ok(const std::string& bytes, int* w, int* h);
/* Name resolution as the worker does it (names.json -> catalog nointro -> DAT). how: cache/catalog/md5/crc/serial/title. */
bool resolve_name(const hub::GameEntry& game, std::string* name, std::string* how);
/* Same for a ghost (friend / pack-only game): hint = the pack entry name without extension, "" if none. */
bool resolve_ghost(const std::string& system_short, const std::string& key, const std::string& catalog_id,
                   const std::string& title, const std::string& hint, std::string* name, std::string* how);
/* What the worker does for one game and kind, synchronously (the headless coverage tool): resolve the name, fall back to GameTDB's front
 * cover / the Switch .nup icon for a Boxart, FullCover from GameTDB. *how: cache/catalog/md5/crc/serial/title/gametdb/nupicon. png_path = the
 * cache file (JPEG bytes are cached under the same .png name: the decoder sniffs the content). On failure *err says why. */
bool fetch_game(const hub::GameEntry& game, Kind kind, int* w, int* h, std::string* err, std::string* how, std::string* png_path, std::string* name = nullptr);
/* The same for a ghost (friend / pack game): the stand-in entry is built exactly like get_ghost() does. *name = the art name that loaded. */
bool fetch_ghost(const std::string& system_short, const std::string& key, const std::string& catalog_id, const std::string& title,
                 const std::string& hint, Kind kind, int* w, int* h, std::string* err, std::string* name);
/* Download (or read cache) + decode + downscale; returns dimensions. On failure *err says why
 * (a 404 is recorded in misses.json). png_path gets the cache file path. */
bool fetch_decode(const std::string& system_short, const std::string& nointro_name, Kind kind,
                  int* w, int* h, std::string* err, std::string* png_path);
/* UI-thread variants: "no network" mode. They use only what is already on disk / in memory (names.json, cached DATs, cached images) and return
 * false at once otherwise; they never download, never wait for the worker's DAT download, and record no miss. */
bool resolve_name_cached(const hub::GameEntry& game, std::string* name, std::string* how);
bool fetch_decode_cached(const std::string& system_short, const std::string& nointro_name, Kind kind,
                         int* w, int* h, std::string* err, std::string* png_path);
/* How many fetches the no-network mode has refused so far (a test asserts "would have downloaded"). */
int offline_refused_count();
/* The backdrop recipe (pure): an RGBA image -> an opaque copy at most max_side px a side (area-averaged, transparent parts filled with
 * the picture's mean colour), blurred with `passes` box blurs of `radius` px (about a Gaussian). False for an empty image. */
bool make_backdrop(const unsigned char* rgba, int w, int h, int max_side, int radius, int passes, std::vector<unsigned char>* out,
                   int* ow, int* oh);
/* A fallback art URL the worker may fetch: https only, at most 2048 bytes, a host name (letters, digits, dots, dashes; not an IP
 * address, not localhost), optional port, no user info, no spaces or control characters. */
bool fallback_url_ok(const std::string& url);
/* A Content-Type the fallback download accepts (image/png, image/jpeg; parameters and case ignored). */
bool image_content_type_ok(const std::string& content_type);
/* The art name a fallback URL is cached under: "url:" + 16 hex digits of its FNV-1a hash (the file is url_<hex>.png). */
std::string url_art_name(const std::string& url);
/* Fetch (or read from the cache) a fallback URL's image for a game of that system, synchronously (tests, the headless tool). */
bool fetch_url(const std::string& system_short, const std::string& url, int* w, int* h, std::string* err, std::string* png_path);
} // namespace detail

} // namespace hubart
