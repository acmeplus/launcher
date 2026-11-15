#pragma once
#include <SDL.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <fstream>
#include <mutex>
#include <vector>

// Minimal CI (case-insensitive) hash for std::unordered_map<std::string, T>
struct ci_hash {
    size_t operator()(const std::string& s) const {
        size_t h = 0;
        for (unsigned char c : s) {
            h = h * 31 + std::tolower(c);
        }
        return h;
    }
};

struct ci_eq {
    bool operator()(const std::string& a, const std::string& b) const {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); i++) {
            if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
        }
        return true;
    }
};

using AliasMap = std::unordered_map<std::string, std::string, ci_hash, ci_eq>;

inline AliasMap loadAliases(const std::string& path) {
    AliasMap aliases;
    std::ifstream f(path);
    if (!f) return aliases;
    std::string line;
    while (std::getline(f, line)) {
        // Skip comments and empty lines
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos || line[start] == '#' || line[start] == ';') continue;
        // Find first '='
        size_t eq = line.find('=', start);
        if (eq == std::string::npos) continue;
        std::string stem = line.substr(start, eq - start);
        std::string title = line.substr(eq + 1);
        // Trim trailing whitespace
        size_t end = title.find_last_not_of(" \t\r\n");
        if (end != std::string::npos) title = title.substr(0, end + 1);
        if (!stem.empty()) aliases[stem] = title;
    }
    return aliases;
}

// Global cache (one-time initialization). baseDir is the app directory that
// holds alias.txt; without it we fall back to the usual dev/install locations.
static const AliasMap& getAliasCache(const std::string& baseDir = "") {
    static AliasMap aliases;
    static std::once_flag flag;
    std::call_once(flag, [baseDir]() {
        std::vector<std::string> candidates;
        if (!baseDir.empty()) candidates.push_back(baseDir + "alias.txt");
        char* base = SDL_GetBasePath();
        if (base) {
            std::string exeDir = base;
            SDL_free(base);
            if (!exeDir.empty() && exeDir.back() == '/') exeDir.pop_back();
            candidates.push_back(exeDir + "/../alias.txt");
            candidates.push_back(exeDir + "/alias.txt");
        }
        candidates.push_back("/usr/share/launcher/alias.txt");
        for (const auto& path : candidates) {
            aliases = loadAliases(path);
            if (!aliases.empty()) break;
        }
    });
    return aliases;
}

// Resolve a ROM stem to its proper name, or return the stem unchanged if no alias exists
static std::string resolveAlias(const std::string& romStem, const std::string& baseDir = "") {
    const auto& aliases = getAliasCache(baseDir);
    auto it = aliases.find(romStem);
    if (it != aliases.end()) return it->second;
    return romStem;
}

// Resolve a full ROM filename (with extension) to its proper name
static std::string resolveRomName(const std::string& romFilename, const std::string& baseDir = "") {
    // Extract stem (remove extension)
    std::string stem;
    size_t dot = romFilename.find_last_of('.');
    if (dot != std::string::npos) {
        stem = romFilename.substr(0, dot);
    } else {
        stem = romFilename;
    }
    return resolveAlias(stem, baseDir);
}
