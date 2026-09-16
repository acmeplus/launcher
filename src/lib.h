#pragma once
#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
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
    size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t");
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

inline bool isHidden(const std::string& name) {
    return startsWith(name, ".");
}

// Strip country/language suffixes: "Game (USA)" -> "Game", "Game (En Fr De)" -> "Game"
inline std::string stripRegionSuffix(const std::string& s) {
    std::string r = s;
    size_t paren = r.find_last_of('(');
    if (paren != std::string::npos) {
        // Check if the content inside parentheses looks like a region/language tag
        size_t close = r.find(')', paren);
        if (close != std::string::npos && close > paren + 1) {
            std::string inside = lower(trim(r.substr(paren + 1, close - paren - 1)));
            // Common region/language tags
            static const std::vector<std::string> regionTags = {
                "usa", "jpn", "eur", "aus", "fra", "spa", "ita", "deu", "por", "nld",
                "swe", "dan", "fin", "nor", "chs", "cht", "kor", "hkg", "twn",
                "en", "fr", "es", "de", "it", "pt", "ja", "ko", "zh",
                "en fr", "en es", "en de", "en fr de", "en es fr de",
                "en fr de it", "en es fr de it", "en fr de it ja",
                "en es fr de it ja", "en fr de es it",
                "multi", "multi-language", "world",
                "v1.0", "v1.1", "v1.2", "v2.0", "v2.1",
                "rev 1", "rev 2", "final", "retail", "non-dumped"
            };
            for (auto& tag : regionTags) {
                if (inside == tag) {
                    r = trim(r.substr(0, paren));
                    break;
                }
            }
        }
    }
    return r;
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
