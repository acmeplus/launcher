#pragma once
// EmulationStation gamelist metadata.
//
// knulli/ES keep per-system metadata next to the ROMs:
//   <romsDir>/<system>/gamelist.xml
//     <game>
//       <path>./1941.zip</path>
//       <name>1941: Counter Attack</name>
//       <desc>Long description, possibly across several lines...</desc>
//       <image>./media/images/1941.png</image>
//       <releasedate>19920101T000000</releasedate>
//       <developer>Capcom</developer>
//       <publisher>Capcom</publisher>
//       <genre>Beat em up</genre>
//       <players>2</players>
//     </game>
//
// The files are small (a few hundred kB at most) and the tags are flat, so a
// couple of string searches are simpler and cheaper than a real XML parser.
// Anything the gamelist does not carry stays empty and is skipped when drawn.

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "lib.h"

struct RomMeta {
    std::string name;       // <name>
    std::string desc;       // <desc>, newlines collapsed to single spaces
    std::string developer;
    std::string publisher;
    std::string genre;
    std::string image;      // cover path as written in the gamelist
    int year = 0;
    int players = 0;
    int rating = 0;         // always normalised to 0..100 percent

    bool hasInfo() const {
        return !desc.empty() || !genre.empty() || !developer.empty() ||
               !publisher.empty() || year > 0 || players > 0 || rating > 0;
    }
};

// Decode the entities ES writes (&amp; &lt; &gt; &quot; &apos; and numeric ones).
inline std::string xmlUnescape(std::string s) {
    static const struct { const char* from; const char* to; } ent[] = {
        {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"},
    };
    for (size_t i = 0; i < s.size();) {
        bool replaced = false;
        for (const auto& e : ent) {
            size_t n = std::strlen(e.from);
            if (i + n <= s.size() && s.compare(i, n, e.from) == 0) {
                s.replace(i, n, e.to);
                i += 1;
                replaced = true;
                break;
            }
        }
        if (replaced) continue;
        if (s[i] == '&') {
            size_t j = i + 1;
            int base = 10;
            if (j < s.size() && s[j] == '#') {
                j++;
                if (j < s.size() && (s[j] == 'x' || s[j] == 'X')) { base = 16; j++; }
            }
            std::string digits;
            while (j < s.size() && (std::isdigit((unsigned char)s[j]) ||
                                   (base == 16 && std::isxdigit((unsigned char)s[j])))) {
                digits += s[j++];
            }
            if (j < s.size() && s[j] == ';' && !digits.empty()) {
                long cp = std::strtol(digits.c_str(), nullptr, base);
                std::string out;
                if (cp > 0 && cp < 0x80) out = (char)cp;
                else if (cp < 0x800) out = (char)(0xC0 | (cp >> 6)), out += (char)(0x80 | (cp & 0x3F));
                else if (cp < 0x10000) {
                    out = (char)(0xE0 | (cp >> 12));
                    out += (char)(0x80 | ((cp >> 6) & 0x3F));
                    out += (char)(0x80 | (cp & 0x3F));
                }
                s.replace(i, j - i + 1, out);
                i += out.size();
                continue;
            }
        }
        i++;
    }
    return s;
}

// Unescape and squash the whitespace/indentation of a tag's content.
inline std::string xmlText(std::string s) {
    s = xmlUnescape(std::move(s));
    std::string out;
    out.reserve(s.size());
    bool inSpace = false;
    for (char c : s) {
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
            if (!out.empty() && !inSpace) { out += ' '; inSpace = true; }
        } else {
            out += c;
            inSpace = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Content of <tag>...</tag> inside one <game> block; "" when the tag is absent
// or self-closing.
inline std::string xmlTag(const std::string& block, const char* tag) {
    std::string open = std::string("<") + tag;
    size_t i = block.find(open);
    if (i == std::string::npos) return "";
    size_t j = block.find('>', i);
    if (j == std::string::npos || block[j] == '/') return "";
    size_t k = block.find(std::string("</") + tag + ">", j + 1);
    if (k == std::string::npos) return "";
    return block.substr(j + 1, k - j - 1);
}

// "19920101T000000", "1992-01-01" or plain "1992" -> 1992.
inline int parseYear(const std::string& s) {
    for (size_t i = 0; i + 3 < s.size(); i++) {
        if (!std::isdigit((unsigned char)s[i])) continue;
        int y = std::atoi(s.substr(i, 4).c_str());
        if (y >= 1900 && y <= 2100) return y;
    }
    return 0;
}

// ES/Skraper/ScreenScraper ratings are written as 0.9, 8.5 or 85 - normalise to
// a percentage so the display never has to guess.
inline int parseRating(const std::string& s) {
    double v = std::strtod(s.c_str(), nullptr);
    if (v <= 0.0) return 0;
    if (v <= 1.0) v *= 100.0;
    else if (v <= 10.0) v *= 10.0;
    return clampi((int)(v + 0.5), 0, 100);
}

// "1941 : Counter Attack" -> "1941: Counter Attack". Skraper/ScreenScraper put
// a space before the colon; titles read better without it.
inline std::string tidyName(std::string s) {
    for (size_t i = 1; i + 1 < s.size(); i++) {
        if (s[i] == ' ' && s[i + 1] == ':') s.erase(i, 1);
    }
    return s;
}

// One-line summary of what the gamelist knows about a rom: year · genre ·
// players · rating. Empty when the gamelist carries none of them.
inline std::string metaSummary(const RomMeta& m) {
    static const char* sep = "  \xc2\xb7  ";   // " · "
    std::string s;
    auto add = [&](const std::string& v) {
        if (v.empty()) return;
        if (!s.empty()) s += sep;
        s += v;
    };
    if (m.year) add(std::to_string(m.year));
    if (!m.genre.empty()) add(m.genre);
    if (m.players > 0) add(m.players == 1 ? "1 player" : std::to_string(m.players) + " players");
    if (m.rating > 0) add(std::to_string(m.rating) + "%");
    return s;
}

// Developer / publisher line, collapsing the two when they are the same.
inline std::string metaCredits(const RomMeta& m) {
    if (!m.developer.empty() && !m.publisher.empty())
        return (m.developer == m.publisher) ? m.developer : m.developer + " / " + m.publisher;
    return m.developer.empty() ? m.publisher : m.developer;
}

// Parse a gamelist.xml into rom-stem -> metadata. Roms without an entry simply
// have no metadata.
inline std::unordered_map<std::string, RomMeta> loadGameList(const std::string& path) {
    std::unordered_map<std::string, RomMeta> out;
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return out;
    std::string data;
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) data.append(buf, n);
    std::fclose(f);

    // Some gamelists start with a UTF-8 BOM.
    if (data.size() >= 3 && (unsigned char)data[0] == 0xEF &&
        (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) {
        data.erase(0, 3);
    }

    size_t pos = 0;
    while (true) {
        // "<game" alone also matches the <gameList> root, so the next character
        // has to close the tag or start an attribute.
        size_t start = pos;
        while (true) {
            start = data.find("<game", start);
            if (start == std::string::npos) break;
            char next = start + 5 < data.size() ? data[start + 5] : ' ';
            if (next == '>' || next == ' ' || next == '/') break;
            start += 5;
        }
        if (start == std::string::npos) break;
        size_t end = data.find("</game>", start);
        if (end == std::string::npos) break;
        const std::string block = data.substr(start, end - start);
        pos = end + 7;

        std::string romPath = xmlText(xmlTag(block, "path"));
        if (romPath.empty()) continue;

        RomMeta m;
        m.name       = tidyName(xmlText(xmlTag(block, "name")));
        m.desc       = xmlText(xmlTag(block, "desc"));
        m.developer  = xmlText(xmlTag(block, "developer"));
        m.publisher  = xmlText(xmlTag(block, "publisher"));
        m.genre      = xmlText(xmlTag(block, "genre"));
        m.image      = xmlText(xmlTag(block, "image"));
        m.year       = parseYear(xmlText(xmlTag(block, "releasedate")));
        m.players    = clampi(std::atoi(xmlText(xmlTag(block, "players")).c_str()), 0, 99);
        m.rating     = parseRating(xmlText(xmlTag(block, "rating")));

        std::string key = lower(pathStem(baseName(romPath)));
        if (!key.empty()) out[key] = m;
    }
    return out;
}
