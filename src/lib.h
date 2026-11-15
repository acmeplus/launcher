#pragma once
#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ================================================================ colors

struct Col {
    Uint8 r = 0, g = 0, b = 0, a = 255;
};

constexpr Col hex(unsigned c, Uint8 a = 255) {
    return Col{(Uint8)((c >> 16) & 0xff), (Uint8)((c >> 8) & 0xff), (Uint8)(c & 0xff), a};
}

inline Col lerpCol(Col a, Col b, double t) {
    auto m = [t](Uint8 x, Uint8 y) { return (Uint8)(x + (y - x) * t + 0.5); };
    return Col{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), (Uint8)(a.a + (b.a - a.a) * t + 0.5)};
}

// css hsl(h, s, l); h in degrees, s/l in 0..1
inline Col hsl(double hdeg, double s, double l) {
    double c = (1.0 - std::fabs(2.0 * l - 1.0)) * s;
    double hp = std::fmod(hdeg, 360.0) / 60.0;
    if (hp < 0) hp += 6;
    double x = c * (1.0 - std::fabs(std::fmod(hp, 2.0) - 1.0));
    double m = l - c / 2;
    double r, g, b;
    if (hp < 1) { r = c; g = x; b = 0; }
    else if (hp < 2) { r = x; g = c; b = 0; }
    else if (hp < 3) { r = 0; g = c; b = x; }
    else if (hp < 4) { r = 0; g = x; b = c; }
    else if (hp < 5) { r = x; g = 0; b = c; }
    else { r = c; g = 0; b = x; }
    return Col{(Uint8)(255 * (r + m) + 0.5), (Uint8)(255 * (g + m) + 0.5),
               (Uint8)(255 * (b + m) + 0.5), 255};
}

// ============================================================== numerics

inline double clampd(double v, double lo, double hi) { return std::clamp(v, lo, hi); }
inline int clampi(int v, int lo, int hi) { return std::clamp(v, lo, hi); }
// Wrap any integer (negative included) into [0, n)
inline int wrapIndex(int i, int n) { return ((i % n) + n) % n; }
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }
// exponential approach; frame-rate independent
inline double damp(double cur, double target, double rate, double dt) {
    return cur + (target - cur) * (1.0 - std::exp(-rate * dt));
}

// ================================================================ strings

inline std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return (char)std::tolower(c);
    });
    return s;
}

inline std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// "super_mario-world" -> "super mario world"
inline std::string prettify(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '_' || c == '-') out += ' ';
        else if (c == '+') out += " + ";
        else out += c;
    }
    // collapse runs of whitespace
    std::string r;
    r.reserve(out.size());
    for (char c : out) {
        if (c == ' ' && !r.empty() && r.back() == ' ') continue;
        r += c;
    }
    return trim(r);
}

// Drop the romset cruft that a filename carries but a player never wants to
// read: "[T+Spa1.0_Wave]", "(JU)", "(En,Ja)", "set 2". Only tags, never words
// that belong to the title, so "Metal Slug - 1st Mission" stays as it is.
inline std::string cleanTitle(const std::string& s) {
    static const std::unordered_set<std::string> regions = {
        "w", "e", "u", "usa", "ue", "ju", "ja", "world", "europe", "usa/europe",
        "japan", "en", "en,ja", "en,fr", "fr", "de", "es", "it", "sv", "nl",
        "multi", "multilanguage", "worldwide"
    };
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        char c = s[i];
        if (c == '[') {
            size_t j = s.find(']', i);
            if (j == std::string::npos) { out += c; ++i; continue; }
            i = j + 1;
            continue;
        }
        if (c == '(') {
            size_t j = s.find(')', i);
            if (j == std::string::npos) { out += c; ++i; continue; }
            std::string tag = lower(trim(s.substr(i + 1, j - i - 1)));
            bool setVariant = tag.compare(0, 4, "set ") == 0 || tag.compare(0, 4, "rev ") == 0;
            if (!regions.count(tag) && !setVariant) out += s.substr(i, j - i + 1);
            i = j + 1;
            continue;
        }
        out += c;
        ++i;
    }
    return trim(out);
}

// "gameboy" -> "Gameboy", "mega drive" -> "Mega Drive"
inline std::string titleCase(const std::string& s) {
    std::string r = s;
    bool up = true;
    for (char& c : r) {
        if (std::isalpha((unsigned char)c)) {
            c = up ? (char)std::toupper((unsigned char)c) : (char)std::tolower((unsigned char)c);
            up = false;
        } else if (c == ' ' || c == '-') up = true;
    }
    return r;
}

inline bool ciEq(const std::string& a, const std::string& b) {
    return lower(a) == lower(b);
}

inline int ciCompare(const std::string& a, const std::string& b) {
    int n = (int)std::min(a.size(), b.size());
    for (int i = 0; i < n; i++) {
        int d = std::tolower((unsigned char)a[i]) - std::tolower((unsigned char)b[i]);
        if (d) return d;
    }
    return (int)a.size() - (int)b.size();
}

// ============================================================== filesystem

inline bool fileExists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

inline bool isDirectory(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

// True when a folder holds at least one image, so an empty art directory is not
// offered as a choice.
inline bool dirHasImage(const std::string& path) {
    DIR* d = opendir(path.c_str());
    if (!d) return false;
    bool found = false;
    struct dirent* ent;
    while ((ent = readdir(d)) != nullptr) {
        std::string n = ent->d_name;
        if (n.size() < 5) continue;
        std::string ext = n.substr(n.size() - 4);
        for (char& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp" || ext == ".bmp") {
            found = true;
            break;
        }
    }
    closedir(d);
    return found;
}

inline bool isFile(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

inline std::string joinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (a.back() == '/') return a + b;
    return a + "/" + b;
}

inline std::string baseName(const std::string& path) {
    size_t i = path.find_last_of('/');
    return i == std::string::npos ? path : path.substr(i + 1);
}

// "foo bar.sfc" -> "foo bar"
inline std::string pathStem(const std::string& p) {
    std::string n = baseName(p);
    size_t i = n.find_last_of('.');
    if (i == 0 || i == std::string::npos) return n;
    return n.substr(0, i);
}

// "foo bar.SFC" -> "sfc"
inline std::string pathExt(const std::string& p) {
    std::string n = baseName(p);
    size_t i = n.find_last_of('.');
    if (i == 0 || i == std::string::npos) return "";
    return lower(n.substr(i + 1));
}

inline std::vector<std::string> listDir(const std::string& dir) {
    std::vector<std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        out.push_back(n);
    }
    closedir(d);
    return out;
}

inline bool startsWith(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

inline bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

inline bool isHidden(const std::string& name) {
    return startsWith(name, ".");
}

// Returns true when the content of a (...) or [...] group looks like region,
// language or version metadata: "USA, Europe", "En,Fr,De,Es,It", "V1.1",
// "U", "UE", "J", "Rev 1", etc.
inline bool looksLikeMetadataTag(const std::string& inside) {
    static const std::vector<std::string> known = {
        "usa","us","u","jpn","jp","j","eur","europe","e","eu","uk","gb","england",
        "aus","australia","ca","canada","fr","fra","france","es","spa","spain",
        "de","deu","ger","germany","it","ita","italy","pt","por","portugal",
        "nld","nl","swe","sv","dan","da","fin","fi","nor","no","pl","pol",
        "chs","cht","cn","zh","kor","kr","korea","hkg","twn","tw","russia","ru",
        "en","ja","ko","multi","multilanguage","world","w",
        "complete","arcade","demo","beta","final","retail","unreleased",
        "disc","cd","t","eng","translated"
    };
    std::string tok;
    bool anyAlpha = false;
    for (size_t i = 0; i <= inside.size(); ++i) {
        char c = (i < inside.size()) ? inside[i] : ' ';
        if (std::isalnum((unsigned char)c)) { tok += (char)std::tolower((unsigned char)c); continue; }
        if (tok.empty()) continue;
        anyAlpha = true;
        bool ok = false;
        for (auto& k : known) if (tok == k) { ok = true; break; }
        if (!ok && tok.size() <= 3) ok = true;                       // short region/lang codes
        if (!ok && tok[0] == 'v' && tok.size() > 1) ok = true;       // version tags: v1.0
        if (!ok && std::isdigit((unsigned char)tok[0])) ok = true;   // bare numbers: 1.5
        if (!ok) return false;
        tok.clear();
    }
    return anyAlpha;
}

// Tokenize a title into comparable words: metadata groups removed, roman
// numerals folded to digits, ", The" suffix dropped, common connectors like
// "and" folded (so "Mega Man & Bass" == "Mega Man and Bass"), and well-known
// abbreviations expanded ("DK" -> "donkey kong").
inline std::vector<std::string> titleTokens(const std::string& s) {
    // Drop metadata groups; keep meaningful ones (rare).
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ) {
        char c = s[i];
        if (c == '(' || c == '[' || c == '{') {
            char close = (c == '(') ? ')' : (c == '[' ? ']' : '}');
            size_t j = s.find(close, i + 1);
            if (j != std::string::npos) {
                std::string inside = s.substr(i + 1, j - i - 1);
                if (!looksLikeMetadataTag(inside)) { out += ' '; out += inside; out += ' '; }
                i = j + 1;
                continue;
            }
        }
        out += c;
        ++i;
    }
    static const std::unordered_map<std::string, std::string> romans = {
        {"i","1"}, {"ii","2"}, {"iii","3"}, {"iv","4"}, {"v","5"},
        {"vi","6"}, {"vii","7"}, {"viii","8"}, {"ix","9"}, {"x","10"}
    };
    static const std::unordered_map<std::string, std::string> abbrevs = {
        {"dk", "donkey kong"}, {"ff", "final fantasy"}
    };

    std::vector<std::string> toks;
    std::string tok;
    bool afterComma = false;
    auto flush = [&]() {
        if (tok.empty()) return;
        if (tok == "the" && afterComma) { tok.clear(); afterComma = false; return; }
        if (tok == "and") { tok.clear(); return; } // "Mega Man and Bass" == "Mega Man & Bass"
        auto ab = abbrevs.find(tok);
        if (ab != abbrevs.end()) {
            std::string expansion = ab->second;
            std::string piece;
            for (char c : expansion) {
                if (std::isalnum((unsigned char)c)) piece += c;
                else { if (!piece.empty()) toks.push_back(piece); piece.clear(); }
            }
            if (!piece.empty()) toks.push_back(piece);
            tok.clear();
            return;
        }
        auto it = romans.find(tok);
        toks.push_back(it != romans.end() ? it->second : tok);
        tok.clear();
    };
    for (char c : out) {
        if (std::isalnum((unsigned char)c)) { tok += (char)std::tolower((unsigned char)c); }
        else {
            flush();
            if (c == ',') afterComma = true;
            else if (!std::isspace((unsigned char)c)) afterComma = false;
            // spaces keep the flag so "Zelda, The" is still recognized
        }
    }
    flush();
    return toks;
}

// Canonical comparable form of a title: "Kirby - Nightmare in Dreamland (U) [!]"
// -> "kirbynightmareindreamland", "Final Fantasy IV Advance (USA)" -> "finalfantasy4advance"
inline std::string normalizeTitle(const std::string& s) {
    std::string norm;
    for (auto& t : titleTokens(s)) norm += t;
    return norm;
}

// Sorensen-Dice bigram similarity between two compact titles, in [0, 1].
inline double diceSimilarity(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return 0.0;
    std::unordered_map<std::string, int> ca, cb;
    int ta = 0, tb = 0;
    for (size_t i = 0; i + 1 < a.size(); ++i) { ca[a.substr(i, 2)]++; ++ta; }
    for (size_t i = 0; i + 1 < b.size(); ++i) { cb[b.substr(i, 2)]++; ++tb; }
    int inter = 0;
    for (auto& kv : ca) {
        auto it = cb.find(kv.first);
        if (it != cb.end()) inter += std::min(kv.second, it->second);
    }
    return 2.0 * (double)inter / (double)(ta + tb);
}

// Find the best cover file for `romStem` inside `coverDir` using tiered
// matching:
//  1. identical normalized titles (region tags, "[!]", roman numerals like
//     "IV" -> "4", "Noun, The" suffixes all folded away),
//  2. one normalized title contained in the other (longest wins, so
//     "Mega Man Battle Network 3 - Blue" prefers the cover that also carries
//     the "3 - Blue" part instead of the bare base title),
//  3. fuzzy bigram similarity (>= 0.8) for genuinely different spellings
//     ("Aero the Acrobat" vs "Aero the Acro-Bat").
// When several region variants tie, USA > world > Europe > Japan > others.
inline std::string matchCoverFile(const std::string& coverDir, const std::string& romStem) {
    std::string normRom = normalizeTitle(romStem);
    if (normRom.empty()) return "";
    std::vector<std::string> romToks = titleTokens(romStem);

    auto entries = listDir(coverDir);
    std::sort(entries.begin(), entries.end()); // deterministic tie-breaking

    auto regionRank = [](const std::string& stem) {
        std::string l = lower(stem);
        if (l.find("usa") != std::string::npos) return 0;
        if (l.find("world") != std::string::npos || l.find("multi") != std::string::npos) return 1;
        if (l.find("eur") != std::string::npos) return 2;
        if (l.find("jpn") != std::string::npos || l.find("japan") != std::string::npos) return 3;
        return 4;
    };

    // One token set fully contained in the other: same title with words added
    // or dropped ("DK - King of Swing" vs "Donkey Kong - King of Swing").
    auto tokenSubset = [](const std::vector<std::string>& small,
                          const std::vector<std::string>& big) {
        for (auto& t : small)
            if (std::find(big.begin(), big.end(), t) == big.end()) return false;
        return true;
    };

    // Token Jaccard similarity for last-resort alias matching, with a guard so
    // sequel numbers never cross ("Pro Skater 2" must not match "Pro Skater 3").
    auto jaccard = [](const std::vector<std::string>& a, const std::vector<std::string>& b) {
        std::vector<std::string> ua = a, ub = b;
        std::sort(ua.begin(), ua.end()); ua.erase(std::unique(ua.begin(), ua.end()), ua.end());
        std::sort(ub.begin(), ub.end()); ub.erase(std::unique(ub.begin(), ub.end()), ub.end());
        int inter = 0;
        for (auto& t : ua) if (std::binary_search(ub.begin(), ub.end(), t)) ++inter;
        int uni = (int)ua.size() + (int)ub.size() - inter;
        return uni > 0 ? (double)inter / (double)uni : 0.0;
    };
    auto numbersMatch = [](const std::vector<std::string>& a, const std::vector<std::string>& b) {
        std::vector<std::string> na, nb;
        for (auto& t : a) if (!t.empty() && std::isdigit((unsigned char)t[0])) na.push_back(t);
        for (auto& t : b) if (!t.empty() && std::isdigit((unsigned char)t[0])) nb.push_back(t);
        std::sort(na.begin(), na.end());
        std::sort(nb.begin(), nb.end());
        if (!na.empty() && !nb.empty()) return na == nb;
        return true;
    };

    std::string bestPath, bestNorm;
    int bestTier = 0;
    int bestRank = 1000;
    double bestDice = 0.0;
    for (auto& e : entries) {
        if (isHidden(e)) continue;
        std::string ext = pathExt(e);
        if (ext != "png" && ext != "jpg" && ext != "jpeg") continue;
        std::string normCover = normalizeTitle(pathStem(e));
        if (normCover.empty()) continue;

        int tier = 0;
        double dice = 0.0;
        if (normCover == normRom) {
            tier = 1;
        } else if (normRom.find(normCover) != std::string::npos ||
                   normCover.find(normRom) != std::string::npos) {
            tier = 2;
        } else {
            dice = diceSimilarity(normRom, normCover);
            if (dice >= 0.80) tier = 3;
        }
        if (tier == 0) {
            std::vector<std::string> coverToks = titleTokens(pathStem(e));
            if (romToks.size() >= 2 && coverToks.size() >= 2 &&
                (tokenSubset(romToks, coverToks) || tokenSubset(coverToks, romToks))) {
                tier = 4;
            } else if (romToks.size() >= 2 && coverToks.size() >= 2 &&
                       numbersMatch(romToks, coverToks)) {
                double jac = jaccard(romToks, coverToks);
                if (jac >= 0.55) { tier = 5; dice = jac; }
            }
        }
        if (tier == 0) continue;

        int rank = regionRank(pathStem(e));
        bool better = false;
        if (bestTier == 0 || tier < bestTier) {
            better = true;
        } else if (tier == bestTier) {
            if (tier == 1) {
                better = rank < bestRank;
            } else if (tier == 2 || tier == 4) {
                if (normCover.size() > bestNorm.size()) better = true;
                else if (normCover.size() == bestNorm.size() && rank < bestRank) better = true;
            } else {
                better = dice > bestDice;
            }
        }
        if (better) {
            bestTier = tier;
            bestRank = rank;
            bestDice = dice;
            bestNorm = normCover;
            bestPath = joinPath(coverDir, e);
        }
    }
    return bestPath;
}

// ================================================================== hash

inline uint32_t fnv1a(const std::string& s) {
    uint32_t h = 0x811c9dc5u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 0x01000193u;
    }
    return h;
}
