#pragma once
/* Review score badges on the game page (game_page.cpp draw_ratings): pure logic, no ImGui. Unit tested by hub_gamepage_test.
 *
 * The page shows each score's ORIGINAL text ("9.5/10", "37/40", "A-", "92"); normalize() only turns it into a 0-100 value that picks
 * the badge colour (Metacritic-style bands: 75 and up green, 50-74 yellow, under 50 red, unreadable = neutral). */

#include <cctype>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace hubui::score {

namespace detail {
inline std::string lower(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }
inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}
/* U+2212 minus, U+2013 en dash, U+2014 em dash -> '-' (letter grades on Wikipedia use them) */
inline std::string ascii_dashes(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c == 0xE2 && i + 2 < s.size() &&
            (((unsigned char)s[i + 1] == 0x88 && (unsigned char)s[i + 2] == 0x92) ||
             ((unsigned char)s[i + 1] == 0x80 && ((unsigned char)s[i + 2] == 0x93 || (unsigned char)s[i + 2] == 0x94)))) {
            r += '-';
            i += 2;
        } else r += (char)c;
    }
    return r;
}
/* A number at s[*i] ("9.5", "9,5", "92"); advances *i past it. False when there is no digit there. */
inline bool read_number(const std::string& s, size_t* i, double* out) {
    size_t p = *i;
    std::string num;
    bool digits = false, point = false;
    while (p < s.size()) {
        const char c = s[p];
        if (std::isdigit((unsigned char)c)) { num += c; digits = true; ++p; }
        else if ((c == '.' || c == ',') && !point && digits && p + 1 < s.size() && std::isdigit((unsigned char)s[p + 1])) { num += '.'; point = true; ++p; }
        else break;
    }
    if (!digits) return false;
    *out = std::atof(num.c_str());
    *i = p;
    return true;
}
inline void skip_spaces(const std::string& s, size_t* i) { while (*i < s.size() && std::isspace((unsigned char)s[*i])) ++*i; }
inline bool label_is(const std::string& l, const char* const* names, size_t n) {
    for (size_t k = 0; k < n; ++k) if (l.find(names[k]) != std::string::npos) return true;
    return false;
}
}  // namespace detail

/* A letter grade ("A+", "B-", "C") -> 0-100, -1 when the text does not start with one. */
inline float letter_grade(const std::string& text) {
    const std::string t = detail::trim(detail::ascii_dashes(text));
    if (t.empty()) return -1.f;
    const char g = (char)std::toupper((unsigned char)t[0]);
    if (g < 'A' || g > 'F' || g == 'E') return -1.f;
    size_t i = 1;
    char mod = 0;
    if (i < t.size() && (t[i] == '+' || t[i] == '-')) mod = t[i++];
    if (i < t.size() && std::isalnum((unsigned char)t[i])) return -1.f;   // a word ("Average", "Excellent"), not a grade
    static const float base[] = {93.f, 83.f, 73.f, 63.f, 0.f, 40.f};   // A B C D (E) F
    float v = base[g - 'A'];
    if (g != 'F') v += mod == '+' ? 4.f : mod == '-' ? -3.f : 0.f;
    return v;
}

/* The score text of a source -> 0-100 (for the badge colour only), -1 = not a score we can read. `label` decides the scale of a bare
 * number: Famitsu out of 40, Metacritic / OpenCritic / GameRankings / MobyGames out of 100, anything else <= 10 out of 10, <= 100 out of
 * 100. "x/y" and "x out of y" divide; "a/b/c/d" with every part <= 10 is the sum out of 10 per part (Famitsu's four reviewers); "85%" is
 * 85; "4 stars" with no scale is out of 5; letter grades map A+ 97 ... F 40. */
inline float normalize(const std::string& label, const std::string& text) {
    const std::string t = detail::lower(detail::trim(detail::ascii_dashes(text)));
    if (t.empty()) return -1.f;
    const float lg = letter_grade(t);
    if (lg >= 0.f) return lg;
    size_t i = 0;
    double n = 0.0;
    for (;;) {   // the first number that is not part of a word: "PS2: 85/100", "X360 9/10", "3DS 8/10" skip the console's name
        while (i < t.size() && !std::isdigit((unsigned char)t[i])) ++i;
        if (i >= t.size()) return -1.f;
        size_t j = i;
        double x = 0.0;
        if (!detail::read_number(t, &j, &x)) return -1.f;
        const bool glued = (i > 0 && std::isalpha((unsigned char)t[i - 1])) || (j < t.size() && std::isalpha((unsigned char)t[j]));
        if (glued) { i = j; while (i < t.size() && std::isalnum((unsigned char)t[i])) ++i; continue; }
        n = x;
        i = j;
        break;
    }
    std::vector<double> parts{n};
    size_t j = i;
    detail::skip_spaces(t, &j);
    while (j < t.size() && t[j] == '/') {   // "9/10", "9 / 10", "9/9/10/9"
        ++j;
        detail::skip_spaces(t, &j);
        double d = 0.0;
        if (!detail::read_number(t, &j, &d)) break;
        parts.push_back(d);
        i = j;
        detail::skip_spaces(t, &j);
    }
    double v = -1.0;
    if (parts.size() >= 3) {
        bool all_small = true;   // not "small": windows.h (rpcndr.h) defines it as char
        double sum = 0.0;
        for (double p : parts) { all_small = all_small && p <= 10.0; sum += p; }
        if (all_small) v = sum / (10.0 * (double)parts.size()) * 100.0;
    } else if (parts.size() == 2) {
        v = parts[1] > 0.0 ? parts[0] / parts[1] * 100.0 : -1.0;
    } else {
        size_t k = i;
        detail::skip_spaces(t, &k);
        const std::string rest = t.substr(k);
        if (!rest.empty() && rest[0] == '%') v = n;
        else if (rest.compare(0, 6, "out of") == 0) {
            size_t m = k + 6;
            detail::skip_spaces(t, &m);
            double d = 0.0;
            if (detail::read_number(t, &m, &d) && d > 0.0) v = n / d * 100.0;
        } else if (rest.compare(0, 4, "star") == 0 && n <= 5.0) v = n / 5.0 * 100.0;
        else {
            const std::string l = detail::lower(label);
            static const char* const hundred[] = {"metacritic", "opencritic", "gamerankings", "mobygames", "metascore"};
            if (l.find("famitsu") != std::string::npos && n <= 40.0) v = n / 40.0 * 100.0;
            else if (detail::label_is(l, hundred, sizeof hundred / sizeof *hundred) && n <= 100.0) v = n;
            else if (n <= 10.0) v = n * 10.0;
            else if (n <= 100.0) v = n;
        }
    }
    if (v < 0.0) return -1.f;
    return (float)(v > 100.0 ? 100.0 : v);
}

enum class Band { None, Low, Mid, High };
inline Band band(float v) { return v < 0.f ? Band::None : v >= 75.f ? Band::High : v >= 50.f ? Band::Mid : Band::Low; }

/* HUB_SHOT_RATINGS (screenshot aid): "Metacritic=92/100;OpenCritic=90;IGN=9.5/10" -> {label, text} pairs, in that order; empty labels or
 * values are skipped. */
inline std::vector<std::pair<std::string, std::string>> parse_spec(const std::string& spec) {
    std::vector<std::pair<std::string, std::string>> out;
    size_t p = 0;
    while (p <= spec.size()) {
        size_t e = spec.find(';', p);
        if (e == std::string::npos) e = spec.size();
        const std::string one = spec.substr(p, e - p);
        const size_t eq = one.find('=');
        if (eq != std::string::npos) {
            const std::string l = detail::trim(one.substr(0, eq)), v = detail::trim(one.substr(eq + 1));
            if (!l.empty() && !v.empty()) out.push_back({l, v});
        }
        p = e + 1;
    }
    return out;
}

/* Badge row layout: badges of the given widths, `gap` apart, wrapped into rows no wider than `max_w` (a badge wider than max_w gets a row
 * of its own). Returns the row index of each badge. */
inline std::vector<int> wrap_rows(const std::vector<float>& widths, float gap, float max_w) {
    std::vector<int> rows(widths.size(), 0);
    int row = 0;
    float x = 0.f;
    for (size_t i = 0; i < widths.size(); ++i) {
        if (x > 0.f && x + widths[i] > max_w) { ++row; x = 0.f; }
        rows[i] = row;
        x += widths[i] + gap;
    }
    return rows;
}

}  // namespace hubui::score
