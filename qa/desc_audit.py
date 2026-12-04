#!/usr/bin/env python3
"""desc_audit.py -- audit description coverage and accuracy for a RetroHub library.

The description shown on the back of the carousel case and on the Game info page comes from a per-game JSON cache
(<data dir>/gameinfo/<system>_<normalized title>.json, written by gameinfo::cache_to_json), backed by Wikidata /
Wikipedia or GameTDB, with a generated factual fallback line built from the bundled data/gameinfo.tsv facts.
This script reads the library (<data dir>/library_cache.json, gameinfo.cpp / library.cpp field names) and reports,
per game, which of these problems it has:

  NO_CACHE        no gameinfo cache file yet (the back shows only a generated line until it is fetched)
  EMPTY           cache present but its description is empty
  SHORT           description under 60 characters
  MARKUP          contains HTML tags, entities (&amp; / &#...;), wiki refs like [1], or leftover template text
  NON_ENGLISH     more than 30% non-ASCII-letter characters in text that should be English
  TRUNCATED       description does not end with sentence punctuation
  STALE_REV       cache "rev" != gameinfo::kCacheRev (written by older code; it is looked up again)
  TITLE_MISMATCH  the cached label / page URL shares no word with the library title: probably the wrong article
  FACTS_ONLY      the game has a row in data/gameinfo.tsv but no description at all

Field names used (read from the C++ sources, not guessed):
  library_cache.json  {"version":N,"files":[{"p","s","m","ok","sk","k","sys","t","sn","c","is","lp","ss","us","nx2"}]}
                      (library.cpp cache_load / cache_save); only ok entries with a "k" and "sys" count as games.
  gameinfo cache      {"v":1,"status":"ok|none|unknown","fetched","qid","label","description","url","source","rev",
                      "esrb","pegi","developer","publisher","genre","year","image","image_w","image_h","ratings"}
                      (gameinfo.cpp cache_to_json / cache_from_json); kCacheRev = 3 (gameinfo.h).
  gameinfo.tsv        # comment lines, then sys title serials developer publisher genre year month players esrb
                      famitsu edge (tab separated; gameinfo.cpp Db::load).

Usage:
  python3 -I qa/desc_audit.py [--data-dir DIR] [--repo DIR] [--json] [--max N] [--selftest]

--data-dir defaults to the RetroHub data dir. On macOS an app bundle keeps its data in
~/Library/Application Support/RetroHub/userdata/ (games.cpp data_dir(), gameinfo_ui.cpp "gameinfo/"); a loose build
keeps userdata/ beside the exe. If that path does not exist --data-dir is REQUIRED.
--repo defaults to the repository root (this file lives in <repo>/qa), used to find data/gameinfo.tsv.
Exit code is always 0 for a normal audit (it is an audit, not a gate); --selftest exits 1 on failure.

Note: src/hub/testdata/gameinfo/*.json are recorded Wikipedia REST summary / Action API responses (keys "type",
"title", "extract", ...), NOT gameinfo caches (no "v"/"rev"/"description"); they are therefore skipped here.
"""

import argparse
import json
import os
import re
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))

# kCacheRev from src/common/gameinfo.h ("constexpr int kCacheRev = 3").
K_CACHE_REV = 3
# kCacheVersion from library.cpp cache_load ("constexpr int kCacheVersion = 14"): only informational; the audit reads any version.
LIB_CACHE_VERSION_HINT = 14

SHORT_LEN = 60
NON_ENGLISH_RATIO = 0.30

SENTENCE_END = ".!?…。"

FLAGS = ["NO_CACHE", "EMPTY", "SHORT", "MARKUP", "NON_ENGLISH", "TRUNCATED", "STALE_REV", "TITLE_MISMATCH", "FACTS_ONLY"]


# ------------------------------------------------------------------ title helpers (mirror gameinfo.cpp)

def _fold_accents(s):
    """gameinfo.cpp words_of: fold Latin-1 accents to base letters, drop other non-ASCII runs."""
    out = []
    for ch in s:
        o = ord(ch)
        if 0xC0 <= o <= 0xFF:
            # fold_latin1: * for Æ/æ (unmapped), / for đ (unmapped)
            base = unicodedata.normalize("NFKD", ch)
            base = "".join(c for c in base if not unicodedata.combining(c))
            out.append(base.lower() if base else "")
        elif o < 0x80:
            out.append(ch.lower() if ch.isalnum() else ("and" if ch == "&" else " "))
        # else: non-ASCII run -> dropped (flush)
    return " ".join("".join(out).split())


def normalize(title):
    """gameinfo::normalize: lowercase ASCII words, '&' -> 'and', leading 'the' and the word 'version' dropped,
    everything but [a-z0-9] removed (apostrophes join words)."""
    words = [w for w in re.split(r"\s+", _fold_accents(title)) if w]
    o = []
    for i, w in enumerate(words):
        if w == "version":
            continue
        if i == 0 and w == "the" and len(words) > 1:
            continue
        o.append(re.sub(r"[^a-z0-9]", "", w))
    return "".join(o)


def clean_title(s):
    """gameinfo::clean_title: tags in () [] dropped, trailing ', The/A/An' moved to the front, ' - ' -> ': '."""
    out = []
    depth = 0
    for c in s:
        if c in "([":
            depth += 1
        elif c in ")]" and depth > 0:
            depth -= 1
        elif not depth:
            out.append(c)
    o = "".join(out)
    o = o.strip()
    for art in (", The", ", A", ", An"):
        p = o.find(art)
        if p >= 0 and (p + len(art) == len(o) or o[p + len(art):p + len(art) + 3] == " - " or o[p + len(art):p + len(art) + 2] == ": "):
            # C++: o = art.substr(0, 2) + " " + o[:p] + rest  ->  "The " + head + rest (the comma is dropped with it)
            o = "The " + o[:p] + o[p + len(art):]   # C++ art.substr(0, 2) is "Th"; the C++ comment says "The Legend of Zelda"
            break
    o = o.replace(" - ", ": ")
    # collapse the whitespace the dropped tags left behind, then trim (the C++ trims only once, before the loop)
    o = re.sub(r"\s+", " ", o).strip()
    return o


def cache_name(system, title):
    """gameinfo::cache_name: '<system>_<normalized title>.json' (normalized title capped at 80 chars)."""
    n = normalize(clean_title(title))[:80] or "untitled"
    return "%s_%s.json" % (system, n)


# words compared for TITLE_MISMATCH: lowercase, punctuation stripped, region/edition tags in () [] ignored,
# "the", "of" and roman numerals ignored.
_ROMAN = re.compile(r"^(?:[ivxlcdm]+)$", re.I)
_STOP = {"the", "of"}
_TAG = re.compile(r"[\(\[][^)\]]*[\)\]]")


def match_words(title):
    t = _TAG.sub(" ", title)
    words = re.findall(r"[a-z0-9]+", t.lower())
    return {w for w in words if w not in _STOP and not _ROMAN.match(w)}


def url_words(page_url):
    """Words carried by a Wikipedia/GameTDB page URL: path segments split on / _ : - and %3A etc."""
    if not page_url:
        return set()
    u = page_url
    for a, b in (("%3A", ":"), ("%2C", ","), ("%20", " "), ("%3F", ""), ("%2F", "/")):
        u = u.replace(a, b)
    m = re.search(r"https?://[^/]+/(.*)$", u)
    path = m.group(1) if m else u
    path = path.split("?")[0].split("#")[0]
    # wikipedia REST summary: api/rest_v1/page/summary/<Title>
    path = re.sub(r"^(api/rest_v1/page/summary|wiki)/", "", path)
    return match_words(path.replace("_", " ").replace(":", " ").replace("-", " ").replace("/", " "))


# ------------------------------------------------------------------ description checks

_HTML_TAG = re.compile(r"</?[a-zA-Z][^>]*>")
_ENTITY = re.compile(r"&(?:#\d+|#x[0-9a-fA-F]+|[a-zA-Z][a-zA-Z0-9]{1,31});")
_WIKI_REF = re.compile(r"\[\d+\s*(?:,[^\]]*)?\]")
_TEMPLATE = re.compile(r"\{\{[^{}]*\}\}|\{\s")
_TEMPLATEISH = re.compile(r"\|\s*class=|\bnowrap\b|\[\[|\]\]|<ref|</ref|<br\s*/?>")


def check_markup(desc):
    hits = []
    if _HTML_TAG.search(desc):
        hits.append("html tag")
    if _ENTITY.search(desc):
        hits.append("entity")
    if _WIKI_REF.search(desc):
        hits.append("wiki ref")
    if _TEMPLATE.search(desc):
        hits.append("template")
    if _TEMPLATEISH.search(desc):
        hits.append("wiki markup")
    return hits


def non_ascii_letter_ratio(desc):
    """Share of 'letters' (word characters that are not ASCII a-z) among ASCII letters + non-ASCII letters.
    Punctuation, digits and spaces are ignored so a few typographic quotes or dashes do not trip it."""
    ascii_letters = sum(1 for c in desc if "a" <= c <= "z" or "A" <= c <= "Z")
    other = sum(1 for c in desc if c.isalpha() and not ("a" <= c <= "z" or "A" <= c <= "Z"))
    tot = ascii_letters + other
    return (other / tot) if tot else 0.0


def check_truncated(desc):
    """Does not end with sentence punctuation. Trailing quotes/brackets after the punctuation are allowed."""
    t = desc.rstrip()
    while t and t[-1] in "\"')]}»”’":
        t = t[:-1].rstrip()
    if not t:
        return True
    return t[-1] not in SENTENCE_END


def audit_description(desc):
    """Flags for a non-empty description string (EMPTY / NO_CACHE decided by the caller)."""
    flags = []
    if len(desc) < SHORT_LEN:
        flags.append("SHORT")
    m = check_markup(desc)
    if m:
        flags.append("MARKUP")
    if non_ascii_letter_ratio(desc) > NON_ENGLISH_RATIO:
        flags.append("NON_ENGLISH")
    if check_truncated(desc):
        flags.append("TRUNCATED")
    return flags, m


# ------------------------------------------------------------------ inputs

def load_library(data_dir):
    """library_cache.json -> list of game dicts. Skips entries that are not real games (not ok, no key/system)
    exactly like library.cpp cache_load (`if (r.e.key.empty() || system Unknown) continue`)."""
    path = os.path.join(data_dir, "library_cache.json")
    if not os.path.isfile(path):
        return None, path
    with open(path, "r", encoding="utf-8") as f:
        root = json.load(f)
    if not isinstance(root, dict) or not isinstance(root.get("files"), list):
        raise ValueError("library_cache.json has no 'files' array")
    games, skipped = [], 0
    for f_ in root["files"]:
        if not isinstance(f_, dict) or not f_.get("ok"):
            skipped += 1
            continue
        key, sys_short, title = f_.get("k"), f_.get("sys"), f_.get("t")
        if not key or not sys_short:
            skipped += 1
            continue
        games.append({
            "path": f_.get("p", ""), "key": key, "system": sys_short, "title": title or "",
            "serial": f_.get("sn", ""), "catalog_id": f_.get("c", ""),
        })
    return {"version": root.get("version"), "games": games, "skipped": skipped}, path


def load_cache_file(path):
    """gameinfo cache JSON -> dict, or None when it is missing / not our format (v != 1), like cache_from_json."""
    if not os.path.isfile(path):
        return None
    try:
        with open(path, "r", encoding="utf-8") as f:
            v = json.load(f)
    except (ValueError, UnicodeDecodeError):
        return {"_unparsable": True}
    if not isinstance(v, dict) or v.get("v") != 1:
        return {"_foreign": True}
    return v


def load_tsv(repo):
    """data/gameinfo.tsv -> {(sys, normalized title): row}, and set of normalized serials per system.
    Mirrors gameinfo::Db::load (comment lines skipped, < 12 fields skipped, serials comma separated)."""
    path = os.path.join(repo, "data", "gameinfo.tsv")
    rows, by_serial = {}, {}
    if not os.path.isfile(path):
        return rows, by_serial, path
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            f_ = line.split("\t")
            if len(f_) < 12:
                continue
            sys_, title = f_[0], f_[1]
            rows[(sys_, normalize(title))] = {"sys": sys_, "title": title, "serials": f_[2], "developer": f_[3],
                                              "publisher": f_[4], "genre": f_[5], "year": f_[6], "month": f_[7],
                                              "players": f_[8], "esrb": f_[9], "famitsu": f_[10], "edge": f_[11]}
            for s in f_[2].split(","):
                s = s.strip()
                if s:
                    by_serial.setdefault(sys_, set()).add(normalize_serial(s))
    return rows, by_serial, path


def normalize_serial(s):
    """gameinfo::normalize_serial: dots dropped, '_' -> '-', uppercased."""
    return "".join("-" if c == "_" else c.upper() for c in s if c != ".")


# ------------------------------------------------------------------ audit

def audit(data_dir, repo):
    lib, lib_path = load_library(data_dir)
    if lib is None:
        return None, "library_cache.json not found in %s" % data_dir, lib_path
    tsv_rows, tsv_serials, tsv_path = load_tsv(repo)
    gameinfo_dir = os.path.join(data_dir, "gameinfo")

    results = []
    for g in sorted(lib["games"], key=lambda g: (g["system"], g["title"].lower(), g["key"])):
        flags, detail = [], {}
        sys_, title = g["system"], g["title"]
        cfile = os.path.join(gameinfo_dir, cache_name(sys_, title))
        detail["cache_file"] = os.path.relpath(cfile, data_dir) if cfile.startswith(data_dir) else cfile
        detail["cache_name"] = os.path.basename(cfile)

        cache = load_cache_file(cfile)
        desc = ""
        if cache is None:
            flags.append("NO_CACHE")
        elif cache.get("_unparsable"):
            flags.append("NO_CACHE")
            detail["note"] = "cache file exists but is not valid JSON"
        elif cache.get("_foreign"):
            flags.append("NO_CACHE")
            detail["note"] = "cache file exists but is not a gameinfo cache (v != 1); treated as missing"
        else:
            desc = (cache.get("description") or "").strip()
            rev = cache.get("rev")
            if not isinstance(rev, int) or rev != K_CACHE_REV:
                flags.append("STALE_REV")
                detail["rev"] = rev
            if not desc:
                flags.append("EMPTY")
            else:
                dflags, m = audit_description(desc)
                flags.extend(dflags)
                if m:
                    detail["markup"] = m
                detail["desc_len"] = len(desc)
                # TITLE_MISMATCH: the cached label / page title / URL must share a word with the library title.
                if title:
                    lib_w = match_words(title)
                    label_w = match_words(cache.get("label") or "") if isinstance(cache.get("label"), str) else set()
                    page_w = url_words(cache.get("url") or "")
                    cand = label_w | page_w
                    if lib_w and cand and not (lib_w & cand):
                        flags.append("TITLE_MISMATCH")
                        detail["mismatch"] = {"label": cache.get("label", ""), "url": cache.get("url", ""),
                                              "library_words": sorted(lib_w)}
            # cache status worth reporting
            detail["status"] = cache.get("status", "")
            detail["source"] = cache.get("source", "")

        # FACTS_ONLY: a row in gameinfo.tsv (serial first, then title, like Db::lookup) but no description at all.
        facts = False
        if sys_ in tsv_serials and g["serial"] and normalize_serial(g["serial"]) in tsv_serials[sys_]:
            facts = True
        elif (sys_, normalize(clean_title(title))) in tsv_rows:
            facts = True
        detail["in_tsv"] = facts
        if facts and (cache is None or not desc):
            flags.append("FACTS_ONLY")

        results.append({"system": sys_, "title": title, "key": g["key"], "serial": g["serial"], "flags": flags, "detail": detail})

    summary = {"total": len(results), "by_system": {}, "flags": {fl: 0 for fl in FLAGS}}
    for r in results:
        s = summary["by_system"].setdefault(r["system"], {"total": 0, "ok": 0, "flags": {}})
        s["total"] += 1
        if not r["flags"]:
            s["ok"] += 1
        for fl in r["flags"]:
            summary["flags"][fl] += 1
            s["flags"][fl] = s["flags"].get(fl, 0) + 1
    return {"data_dir": data_dir, "repo": repo, "library_cache": lib, "library_path": lib_path,
            "tsv_path": tsv_path, "k_cache_rev": K_CACHE_REV, "results": results, "summary": summary}, None, lib_path


def render(a, max_rows=None):
    out = []
    s = a["summary"]
    out.append("RetroHub description audit")
    out.append("  data dir : %s" % a["data_dir"])
    out.append("  library  : %s (version %s, %d games, %d non-game/skipped entries)" %
               (a["library_path"], a["library_cache"]["version"], s["total"], a["library_cache"]["skipped"]))
    out.append("  facts tsv: %s" % a["tsv_path"])
    out.append("  kCacheRev: %d" % a["k_cache_rev"])
    out.append("")
    out.append("Summary per system:")
    out.append("  %-8s %6s %6s   %s" % ("system", "games", "clean", "flag counts"))
    for sys_ in sorted(s["by_system"]):
        e = s["by_system"][sys_]
        fl = " ".join("%s=%d" % (k, e["flags"][k]) for k in FLAGS if k in e["flags"])
        out.append("  %-8s %6d %6d   %s" % (sys_, e["total"], e["ok"], fl or "-"))
    out.append("  %-8s %6d %6d   %s" % ("ALL", s["total"], sum(e["ok"] for e in s["by_system"].values()),
                                        " ".join("%s=%d" % (k, s["flags"][k]) for k in FLAGS if s["flags"][k])))
    out.append("")
    rows = [r for r in a["results"] if r["flags"]]
    shown = rows if max_rows is None else rows[:max_rows]
    out.append("Problems (%d of %d games)%s:" % (len(rows), s["total"], "" if max_rows is None else ", showing first %d" % max_rows))
    for r in shown:
        out.append("  [%-4s] %s | %s | %s | %s" % (r["system"], r["title"], r["key"], r["serial"], ",".join(r["flags"])))
        d = r["detail"]
        if d.get("rev") is not None:
            out.append("           rev=%s (want %d); cache %s" % (d["rev"], a["k_cache_rev"], d["cache_file"]))
        if d.get("desc_len") is not None:
            out.append("           description %d chars; status=%s source=%s" % (d["desc_len"], d.get("status", ""), d.get("source", "")))
        if d.get("markup"):
            out.append("           markup: %s" % ", ".join(d["markup"]))
        if d.get("mismatch"):
            out.append("           mismatch: label=%r url=%r library_words=%s" %
                       (d["mismatch"]["label"], d["mismatch"]["url"], " ".join(d["mismatch"]["library_words"])))
        if d.get("note"):
            out.append("           note: %s" % d["note"])
    if len(rows) > len(shown):
        out.append("  ... %d more (raise --max)" % (len(rows) - len(shown)))
    if not rows:
        out.append("  (none)")
    return "\n".join(out)


# ------------------------------------------------------------------ self-test

def selftest():
    """Build/refresh qa/desc_audit_fixture and assert the flags for its 4 library entries. Returns 0/1."""
    root = os.path.join(HERE, "desc_audit_fixture")
    data_dir = os.path.join(root, "userdata")
    # The fixture keeps its own tiny tsv under qa/desc_audit_fixture/data/ so it never touches the repo's data/.
    repo = os.path.join(root, "repo")
    gi = os.path.join(data_dir, "gameinfo")
    os.makedirs(gi, exist_ok=True)

    def w(name, obj):
        with open(os.path.join(data_dir, name), "w", encoding="utf-8") as f:
            json.dump(obj, f, ensure_ascii=False, indent=1)

    # library_cache.json: 4 ok games + 1 skipped entry (ok:false). Fields per library.cpp cache_save.
    # The tsv row for the SNES game lives in the fixture tsv (see below).
    w("library_cache.json", {"version": LIB_CACHE_VERSION_HINT, "files": [
        {"p": "roms/n64/zelda.z64", "s": 1, "m": 2, "ok": True, "k": "n64:abc", "sys": "n64",
         "t": "The Legend of Zelda: Ocarina of Time (USA)", "sn": "NUS-ZSSE-USA", "c": "", "is": "", "lp": "roms/n64/zelda.z64"},
        {"p": "roms/snes/supermario.klg", "s": 1, "m": 2, "ok": True, "k": "snes:def", "sys": "snes",
         "t": "Super Mario All-Stars", "sn": "", "c": "", "is": "", "lp": "roms/snes/supermario.klg"},
        {"p": "roms/gba/advance.gba", "s": 1, "m": 2, "ok": True, "k": "gba:ghi", "sys": "gba",
         "t": "Mario & Luigi: Superstar Saga", "sn": "", "c": "", "is": "", "lp": "roms/gba/advance.gba"},
        {"p": "roms/ps1/disc.bin", "s": 1, "m": 2, "ok": True, "k": "ps1:jkl", "sys": "ps1",
         "t": "Ridge Racer Type 4 (Europe)", "sn": "SCES-00256", "c": "", "is": "", "lp": "roms/ps1/disc.bin"},
        {"p": "roms/n64/bios.z64", "s": 1, "m": 2, "ok": False, "sk": "no header", "sys": "", "t": ""},
    ]})

    # 1) NO_CACHE: no cache file for "The Legend of Zelda: Ocarina of Time". It has a tsv row (serial NUS-ZSSE-USA)
    #    and no description anywhere, so NO_CACHE + FACTS_ONLY (the back shows the generated line until fetched).
    # 2) EMPTY: cache present, description "", rev current; "Super Mario All-Stars" has a tsv row -> EMPTY + FACTS_ONLY.
    w("gameinfo/snes_supermarioallstars.json", {
        "v": 1, "status": "ok", "fetched": 1700000000, "qid": "Q123", "label": "Super Mario All-Stars",
        "description": "", "url": "https://en.wikipedia.org/wiki/Super_Mario_All-Stars", "source": "Wikipedia",
        "rev": K_CACHE_REV, "esrb": "E", "pegi": "", "developer": "Nintendo", "publisher": "Nintendo",
        "genre": "Platform", "year": 1996, "image": "", "image_w": 0, "image_h": 0, "ratings": []})
    # 3) MARKUP: HTML + entity + wiki ref + template; the description ends with ")</p>" so TRUNCATED fires too.
    #    Rev 2 != kCacheRev -> STALE_REV. Title "Mario & Luigi" normalizes to "marioandluigi..." (words_of maps
    #    '&' -> "and"), so the cache file is gameinfo/gba_marioandluigisuperstarsaga.json.
    w("gameinfo/gba_marioandluigisuperstarsaga.json", {
        "v": 1, "status": "ok", "fetched": 1700000000, "qid": "Q456", "label": "Mario & Luigi: Superstar Saga",
        "description": "<p>Mario &amp; Luigi [1] travel to the Beanbean Kingdom{{efn|note}} to stop the Queen.</p>",
        "url": "https://en.wikipedia.org/wiki/Mario_%26_Luigi:_Superstar_Saga", "source": "Wikipedia",
        "rev": 2, "esrb": "E", "pegi": "", "developer": "AlphaDream", "publisher": "Nintendo",
        "genre": "RPG", "year": 2003, "image": "", "image_w": 0, "image_h": 0, "ratings": []})
    # 4) TITLE_MISMATCH: cache for a different game (label / URL share no word with the library title). The library
    #    title "Ridge Racer Type 4 (Europe)" normalizes to "ridgeracertyp4", not "ridgeracertype4"; it has a tsv row
    #    and a description, so only TITLE_MISMATCH.
    w("gameinfo/ps1_ridgeracertype4.json", {
        "v": 1, "status": "ok", "fetched": 1700000000, "qid": "Q789", "label": "Wreck-It Ralph",
        "description": "A video game based on the Disney film of the same name. " * 3,
        "url": "https://en.wikipedia.org/wiki/Wreck-It_Ralph_(video_game)", "source": "Wikipedia",
        "rev": K_CACHE_REV, "esrb": "E", "pegi": "", "developer": "", "publisher": "",
        "genre": "", "year": 0, "image": "", "image_w": 0, "image_h": 0, "ratings": []})

    # fixture tsv: kept under qa/desc_audit_fixture/repo/data/. Rows for the NO_CACHE game (by serial) and the
    # EMPTY one (by title) so FACTS_ONLY fires; a clean row for the TITLE_MISMATCH game (it has a description).
    tsv = os.path.join(repo, "data", "gameinfo.tsv")
    os.makedirs(os.path.dirname(tsv), exist_ok=True)
    with open(tsv, "w", encoding="utf-8") as f:
        f.write("#gameinfo v1 fixture\n")
        f.write("#sys\ttitle\tserials\tdeveloper\tpublisher\tgenre\tyear\tmonth\tplayers\tesrb\tfamitsu\tedge\n")
        f.write("n64\tThe Legend of Zelda: Ocarina of Time\tNUS-ZSSE-USA,NZBO\tNintendo\tNintendo\tAction-Adventure\t1998\t11\t1\tE\t40\t10\n")
        f.write("snes\tSuper Mario All-Stars\tSLS-PSN,E-SMVS\tNintendo\tNintendo\tMisc.\t1994\t3\t1\tE\t\t\n")
        f.write("ps1\tRidge Racer Type 4\tSCES-00256\tNamco\tNamco\tRacing\t1998\t12\t1\tE\t\t\n")
    # drop stale cache files from earlier runs so the NO_CACHE entry stays missing
    if os.path.isfile(os.path.join(gi, cache_name("n64", "The Legend of Zelda: Ocarina of Time (USA)"))):
        os.remove(os.path.join(gi, cache_name("n64", "The Legend of Zelda: Ocarina of Time (USA)")))

    a, err, _ = audit(data_dir, repo)
    if err:
        print("SELFTEST FAIL: %s" % err)
        return 1
    got = {(r["system"], r["title"]): r["flags"] for r in a["results"]}
    expect = {
        ("n64", "The Legend of Zelda: Ocarina of Time (USA)"): ["NO_CACHE", "FACTS_ONLY"],          # tsv row by serial, no cache -> no description
        ("snes", "Super Mario All-Stars"): ["EMPTY", "FACTS_ONLY"],                                # cache present, empty description
        ("gba", "Mario & Luigi: Superstar Saga"): ["MARKUP", "TRUNCATED", "STALE_REV"],
        ("ps1", "Ridge Racer Type 4 (Europe)"): ["TITLE_MISMATCH"],                                # tsv row but has a description -> not FACTS_ONLY
    }
    fails = []
    for k, want in expect.items():
        g = got.get(k)
        if g is None:
            fails.append("missing entry %r" % (k,))
        elif sorted(g) != sorted(want):
            fails.append("%r: expected %s got %s" % (k, want, g))
    if len(got) != 4:
        fails.append("expected 4 audited games (skipped entry excluded), got %d: %r" % (len(got), sorted(got)))
    # sanity checks of the helpers themselves
    checks = [
        (normalize("Pokémon: Emerald Version"), "pokemonemerald"),
        (normalize("Mario & Luigi: Superstar Saga"), "marioandluigisuperstarsaga"),
        (clean_title("Legend of Zelda, The (USA) (Rev A)"), "The Legend of Zelda"),
        (clean_title("Legend of Zelda, The - Ocarina of Time (USA)"), "The Legend of Zelda: Ocarina of Time"),
        (cache_name("n64", "Zelda: The Wind Waker (USA)"), "n64_zeldathewindwaker.json"),
        (cache_name("ps1", "Ridge Racer Type 4 (Europe)"), "ps1_ridgeracertype4.json"),
        (check_truncated("A game by Rare."), False),
        (check_truncated("A game by Rare"), True),
        (check_truncated('A "classic."'), False),
        (non_ascii_letter_ratio(" abc "), 0.0),
        (non_ascii_letter_ratio("abcéèñü"), 4 / 7),
        (match_words("Ridge Racer Type 4 (Europe)"), {"ridge", "racer", "type", "4"}),
        (url_words("https://en.wikipedia.org/wiki/Super_Mario_All-Stars"), {"super", "mario", "all", "stars"}),
        (audit_description("A " + "long enough " * 10 + "game that is fine.")[0], []),
        (normalize_serial("slus-20062"), "SLUS-20062"),
        (normalize_serial("SLUS_200.62"), "SLUS-20062"),
    ]
    for g, want in checks:
        if g != want:
            fails.append("helper: got %r want %r" % (g, want))

    print(render(a))
    print("")
    if fails:
        print("SELFTEST FAIL (%d):" % len(fails))
        for f_ in fails:
            print("  - %s" % f_)
        return 1
    print("SELFTEST OK: %d entries, %d expected flag sets + %d helper checks all matched" % (len(got), len(expect), len(checks)))
    return 0


# ------------------------------------------------------------------ main

def default_data_dir():
    """games.cpp data_dir(): macOS app bundle -> ~/Library/Application Support/RetroHub/userdata/."""
    home = os.path.expanduser("~")
    mac = os.path.join(home, "Library", "Application Support", "RetroHub", "userdata")
    if sys.platform == "darwin" and os.path.isdir(mac):
        return mac
    return mac  # best guess; --data-dir is required to be certain if it is missing


def main(argv=None):
    ap = argparse.ArgumentParser(description="Audit RetroHub library descriptions (see the module docstring).",
                                 add_help=True)
    ap.add_argument("--data-dir", default=None, help="RetroHub data dir (contains library_cache.json and gameinfo/); "
                                                     "default: the platform RetroHub data dir")
    ap.add_argument("--repo", default=os.path.dirname(HERE), help="repository root (for data/gameinfo.tsv)")
    ap.add_argument("--json", action="store_true", dest="as_json", help="print machine-readable JSON")
    ap.add_argument("--max", type=int, default=None, help="limit the number of table rows printed")
    ap.add_argument("--selftest", action="store_true", help="run against qa/desc_audit_fixture and assert the expected flags")
    args = ap.parse_args(argv)

    if args.selftest:
        return selftest()

    data_dir = args.data_dir or default_data_dir()
    if not os.path.isdir(data_dir):
        print("error: data dir %r does not exist; pass --data-dir DIR (the folder holding library_cache.json and gameinfo/)."
              % data_dir, file=sys.stderr)
        return 0
    a, err, _ = audit(data_dir, os.path.abspath(args.repo))
    if err:
        print("error: %s" % err, file=sys.stderr)
        return 0
    if args.as_json:
        print(json.dumps(a, ensure_ascii=False, indent=1))
    else:
        print(render(a, args.max))
    return 0


if __name__ == "__main__":
    sys.exit(main())