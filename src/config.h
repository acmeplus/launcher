#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include <algorithm>
#include <cmath>

// Minimal INI parser.
// Returns a map of section -> key -> value.

inline std::unordered_map<std::string, std::unordered_map<std::string, std::string>>
parseIni(const std::string& path) {
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> result;
    // Read file contents
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return result;
    char line[4096];
    std::string currentSection;
    while (fgets(line, sizeof(line), f)) {
        // Trim
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        size_t len = strlen(p);
        while (len > 0 && (p[len-1] == '\n' || p[len-1] == '\r' || p[len-1] == ' ')) p[--len] = '\0';
        if (len == 0 || p[0] == '#' || p[0] == ';') continue;
        // Section header
        if (p[0] == '[') {
            size_t end = strrchr(p, ']') - p;
            currentSection = std::string(p+1, end-1);
            continue;
        }
        // Key = value
        size_t eq = strpbrk(p, "= \t") - p;
        if (eq == std::string::npos) continue;
        std::string key = std::string(p, eq);
        // Skip whitespace after =
        p += eq;
        while (*p == ' ' || *p == '=') p++;
        result[currentSection][key] = std::string(p);
    }
    fclose(f);
    return result;
}

// Split "a, b ,c" into trimmed tokens.
inline std::vector<std::string> splitList(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start < s.size()) {
        size_t end = s.find(',', start);
        std::string tok = (end == std::string::npos) ? s.substr(start) : s.substr(start, end - start);
        size_t a = tok.find_first_not_of(" \t");
        size_t b = tok.find_last_not_of(" \t");
        if (a != std::string::npos) out.push_back(tok.substr(a, b - a + 1));
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out;
}

// The art kinds the cover finder understands. Each kind names the folders that
// hold it, relative to roms/<system>/ and roms/<system>/<coverDir>/; "title" is
// the flat <rom>.png in the cover dir itself. A kind that has no folder on disk
// is simply not offered, so the View panel only lists art a system really has.
inline const std::vector<std::pair<std::string, std::vector<std::string>>>& artKinds() {
    static const std::vector<std::pair<std::string, std::vector<std::string>>> kinds = {
        {"title",   {}},                              // <coverDir>/<rom>.png
        {"snap",    {"images", "snap", "snaps", "screenshots", "titlescreens"}},
        {"box",     {"box", "boxarts", "boxes", "covers", "3dboxes"}},
        {"marquee", {"marquee", "marquees"}},
        {"logo",    {"wheel", "logos", "logo"}},
        {"cart",    {"carts", "cartridges", "physicalmedia"}},
    };
    return kinds;
}

// One core a system can run, as written in config.ini:
//   cores = fbalpha2012_neogeo | FB ALPHA, fbneo_neogeo | FB NEO
// The name before the bar is the libretro core (the file <name>_libretro.so);
// the text after it is the short label the View panel prints. Without a bar the
// core name itself is used as the label. The first entry is the default.
struct CoreChoice {
    std::string core;
    std::string label;
};

// Short, panel-friendly name for a core when config.ini does not give one:
// "fbalpha2012_neogeo" -> "FBALPHA2012 NEOGEO".
inline std::string coreDisplayName(const std::string& core) {
    std::string s = core;
    size_t lib = s.find("_libretro");
    if (lib != std::string::npos) s = s.substr(0, lib);
    for (char& c : s) c = (c == '_') ? ' ' : (char)std::toupper((unsigned char)c);
    return s;
}

// Split "a|A, b|B" into CoreChoice entries.
inline std::vector<CoreChoice> parseCoreList(const std::string& s) {
    std::vector<CoreChoice> out;
    for (const std::string& tok : splitList(s)) {
        CoreChoice c;
        size_t bar = tok.find('|');
        if (bar != std::string::npos) {
            c.core = trim(tok.substr(0, bar));
            c.label = trim(tok.substr(bar + 1));
        } else {
            c.core = trim(tok);
        }
        if (c.core.empty()) continue;
        if (c.label.empty()) c.label = coreDisplayName(c.core);
        out.push_back(c);
    }
    return out;
}

// Parsed config for a single system
struct SystemConfig {
    std::string name;
    std::vector<std::string> extensions;
    std::string emulator;
    std::string core;           // optional libretro core, passed to configgen as -core
    std::vector<CoreChoice> cores;  // cores the player can pick in the View panel
    std::vector<std::string> coreMatch; // substrings: auto-offer every installed core whose name matches
    std::string command = "";   // optional shell command used instead of configgen
    std::string coverDir = "";  // folder name under roms/<system>/ (empty = use default)
    std::vector<std::string> artOrder;  // preferred art kinds, most wanted first
    int artIndex = -1;          // selected art kind (index into the kinds present, -1 = auto)
    bool gridView = false;       // default view type for this system
    bool horizontalView = true;  // default view type for this system
    bool coverFlowView = false;  // one cover at a time, neighbours fanned to the sides
    std::string background = ""; // theme image name under backgrounds/ (empty = use global default)
    std::string label = "";      // short name for the systems tiles (empty = display name)
    std::string displayName = ""; // full console name, e.g. "Game Boy Advance" (empty = built-in)
};

// Layout rectangle for theme areas
struct LayoutRect {
    float x = 0.0f;      // left offset (pixels)
    float y = 0.0f;      // top offset (pixels)
    float w = 0.0f;      // width (pixels)
    float h = 0.0f;      // height (pixels)
};

// Describe a view area by the margins it leaves to each screen edge:
//   <key>_left, <key>_right, <key>_top, <key>_bottom   (canvas pixels)
// Margins are the natural way to say "how much of the screen this view gets":
// when a panel is wider or taller than the theme canvas the view grows with it
// instead of keeping a fixed rectangle and leaving ever bigger gaps. Edges that
// are not given keep whatever the inherited rectangle has on that side, so a
// per-system section can move just one edge. The older <key>_x/_y/_w/_h keys
// still work - they are applied first and margins are applied on top of them.
inline void applyMargins(LayoutRect& r,
                         const std::unordered_map<std::string, std::string>& cfg,
                         const std::string& key, float canvasW, float canvasH) {
    auto lookup = [&](const char* suffix) -> const std::string* {
        auto it = cfg.find(key + suffix);
        return it == cfg.end() ? nullptr : &it->second;
    };
    const std::string* left = lookup("_left");
    const std::string* right = lookup("_right");
    const std::string* top = lookup("_top");
    const std::string* bottom = lookup("_bottom");
    if (!left && !right && !top && !bottom) return;

    float l = left ? (float)std::atof(left->c_str()) : r.x;
    float t = top ? (float)std::atof(top->c_str()) : r.y;
    float rt = right ? (float)std::atof(right->c_str()) : (canvasW - (r.x + r.w));
    float b = bottom ? (float)std::atof(bottom->c_str()) : (canvasH - (r.y + r.h));

    l = std::max(0.0f, l);
    t = std::max(0.0f, t);
    rt = std::max(0.0f, rt);
    b = std::max(0.0f, b);

    r.x = l;
    r.y = t;
    r.w = std::max(1.0f, canvasW - l - rt);
    r.h = std::max(1.0f, canvasH - t - b);
}

// System title configuration
struct SystemTitleConfig {
    bool visible = true;       // whether to show the system name/logo
    float x = 0.0f;            // left offset (pixels)
    float y = 0.0f;            // top offset (pixels)
    float fontSize = 0.0f;     // font size (0 = auto)
    std::string logo;          // logo image name (empty = use text)
    uint32_t textColor = 0xffffff; // text color (RGB, default white)
};

// Theme layout configuration for a single system
struct SystemThemeConfig {
    LayoutRect listArea;  // area for ROM list text
    LayoutRect coverArea; // area for cover art (list view)
    LayoutRect infoArea;  // area for ROM/info text
    LayoutRect gridArea;  // area for entire grid view (offset + dimensions)
    int gridCols = 0;     // 0 = auto, otherwise manual override (e.g. 4, 3, 2)
    int gridRows = 0;     // 0 = auto, otherwise manual override (e.g. 2, 3, 4)
    LayoutRect horizontalArea;  // area for horizontal view (offset + dimensions)
    int horizontalTiles = 0;    // 0 = auto, otherwise manual (e.g. 4, 5, 6)
    bool horizontalWrap = true; // cyclic horizontal list (last -> first, first -> last)
    int horizontalGap = 25;     // spacing between tiles in the horizontal views
    bool shadowEnabled = false; // draw south-east shadow on cover art
    int shadowOffset = 6;       // shadow offset in pixels (south-east)
    SystemTitleConfig title;    // system title/logo configuration
    uint32_t listTextColor = 0xffffff;  // ROM list text color (default white)
    uint32_t systemTextColor = 0xffffff; // Systems list text color (default white)
    uint32_t romListTextColor = 0xffffff; // Horizontal/grid view ROM name text color (default white)
    uint32_t arrowColor = 0xffffff;     // Navigation arrow color (default white)
};

// Global theme layout (used when no system-specific theme exists)
struct ThemeLayout {
    // The canvas theme.ini coordinates are authored for. Layouts are rescaled
    // to the logical resolution in use, so one theme fits any panel.
    float canvasW = 640.0f;
    float canvasH = 480.0f;
    LayoutRect listArea;  // area for ROM list text
    LayoutRect coverArea; // area for cover art (list view)
    LayoutRect infoArea;  // area for ROM/info text
    LayoutRect gridArea;  // area for entire grid view (offset + dimensions)
    int gridCols = 0;     // 0 = auto-calculate
    int gridRows = 0;     // 0 = auto-calculate
    LayoutRect sysGridArea;  // area for the systems grid view (falls back to gridArea)
    int sysGridCols = 0;     // 0 = auto-calculate
    int sysGridRows = 0;     // 0 = auto-calculate
    LayoutRect horizontalArea;  // area for horizontal view (offset + dimensions)
    int horizontalTiles = 0;    // 0 = auto-calculate
    bool horizontalWrap = true; // cyclic horizontal list (last -> first, first -> last)
    int horizontalGap = 25;     // spacing between tiles in the horizontal views
    bool shadowEnabled = false; // draw south-east shadow on cover art
    int shadowOffset = 6;       // shadow offset in pixels (south-east)
    SystemTitleConfig title;    // system title/logo configuration
    uint32_t listTextColor = 0xffffff;  // ROM list text color (default white)
    uint32_t systemTextColor = 0xffffff; // Systems list text color (default white)
    uint32_t romListTextColor = 0xffffff; // Horizontal/grid view ROM name text color (default white)
    uint32_t arrowColor = 0xffffff;     // Navigation arrow color (default white)
};

// Full parsed config: system name -> config
using SystemMap = std::unordered_map<std::string, SystemConfig>;

inline SystemMap loadSystemConfig(const std::string& path,
                                  const std::string& defaultCoverDir = "media",
                                  const std::vector<std::string>& defaultArtOrder = {}) {
    auto ini = parseIni(path);
    SystemMap sysMap;
    auto it = ini.find("systems");
    if (it == ini.end()) return sysMap;
    auto& systems = it->second;
    if (systems.count("list")) {
        std::string listStr = systems["list"];
        size_t start = 0;
        while (start < listStr.size()) {
            size_t end = listStr.find(',', start);
            std::string name = (end == std::string::npos) ? listStr.substr(start) : listStr.substr(start, end - start);
            // trim
            size_t a = name.find_first_not_of(" \t");
            size_t b = name.find_last_not_of(" \t");
            if (a == std::string::npos) name = ""; else name = name.substr(a, b - a + 1);
            if (!name.empty()) {
                std::string section = "roms." + name;
                auto sectionIt = ini.find(section);
                if (sectionIt != ini.end()) {
                    SystemConfig sc;
                    sc.name = name;
                    if (sectionIt->second.count("extensions")) {
                        std::string extStr = sectionIt->second["extensions"];
                        size_t e2 = 0;
                        while (e2 < extStr.size()) {
                            size_t e3 = extStr.find(',', e2);
                            std::string ext = (e3 == std::string::npos) ? extStr.substr(e2) : extStr.substr(e2, e3 - e2);
                            size_t a2 = ext.find_first_not_of(" \t");
                            size_t b2 = ext.find_last_not_of(" \t");
                            if (a2 != std::string::npos) sc.extensions.push_back(ext.substr(a2, b2 - a2 + 1));
                            if (e3 == std::string::npos) break;
                            e2 = e3 + 1;
                        }
                    }
                    if (sectionIt->second.count("emulator")) sc.emulator = sectionIt->second["emulator"];
                    if (sectionIt->second.count("core")) sc.core = sectionIt->second["core"];
                    // Cores the View panel offers for this system. A bare
                    // `core = x` is still fine: it becomes the only choice.
                    auto coresIt = sectionIt->second.find("cores");
                    if (coresIt == sectionIt->second.end()) coresIt = sectionIt->second.find("coreOptions");
                    if (coresIt != sectionIt->second.end()) sc.cores = parseCoreList(coresIt->second);
                    if (sc.cores.empty() && !sc.core.empty()) {
                        CoreChoice c;
                        c.core = sc.core;
                        c.label = coreDisplayName(sc.core);
                        sc.cores.push_back(c);
                    }
                    // coreMatch = fbalpha, fbneo : with no explicit `cores` list,
                    // every installed core whose name contains one of these words
                    // becomes a choice.
                    auto matchIt = sectionIt->second.find("coreMatch");
                    if (matchIt != sectionIt->second.end()) sc.coreMatch = splitList(matchIt->second);
                    if (sectionIt->second.count("command")) sc.command = sectionIt->second["command"];
                    if (sectionIt->second.count("coverDir")) sc.coverDir = trim(sectionIt->second["coverDir"]);
                    else if (sectionIt->second.count("cover_dir")) sc.coverDir = trim(sectionIt->second["cover_dir"]);
                    else sc.coverDir = defaultCoverDir;
                    // Which art kinds this system prefers, most wanted first:
                    // title (the flat cover in coverDir), snap, box, marquee, logo, cart.
                    auto artIt = sectionIt->second.find("art");
                    if (artIt == sectionIt->second.end()) artIt = sectionIt->second.find("coverStyle");
                    if (artIt != sectionIt->second.end()) sc.artOrder = splitList(artIt->second);
                    else sc.artOrder = defaultArtOrder;
                    if (sectionIt->second.count("view")) {
                        const std::string& v = sectionIt->second["view"];
                        sc.coverFlowView = (v == "coverflow" || v == "flow");
                        sc.gridView = (v == "grid");
                        sc.horizontalView = (v == "horizontal" || v == "hlist");
                    }
                    if (sectionIt->second.count("background")) sc.background = sectionIt->second["background"];
                    if (sectionIt->second.count("label")) sc.label = trim(sectionIt->second["label"]);
                    // The full console name shown in the header and on the systems tiles
                    // ("name = Game Boy Advance"). `title` is accepted as a synonym.
                    auto dispIt = sectionIt->second.find("name");
                    if (dispIt == sectionIt->second.end()) dispIt = sectionIt->second.find("title");
                    if (dispIt != sectionIt->second.end()) sc.displayName = trim(dispIt->second);
                    sysMap[name] = sc;
                }
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    return sysMap;
}

// Rescale a layout authored for the theme canvas (canvasW x canvasH) to the
// logical resolution actually in use, so one theme works on 640x480 panels,
// 960x544 panels, etc.
inline void scaleRect(LayoutRect& r, float sx, float sy) {
    r.x *= sx; r.y *= sy; r.w *= sx; r.h *= sy;
}

inline void scaleThemeLayout(ThemeLayout& tl, float logicalW, float logicalH) {
    float sx = logicalW / tl.canvasW;
    float sy = logicalH / tl.canvasH;
    if (std::fabs(sx - 1.0f) < 0.001f && std::fabs(sy - 1.0f) < 0.001f) return;
    scaleRect(tl.listArea, sx, sy);
    scaleRect(tl.coverArea, sx, sy);
    scaleRect(tl.infoArea, sx, sy);
    scaleRect(tl.gridArea, sx, sy);
    scaleRect(tl.sysGridArea, sx, sy);
    scaleRect(tl.horizontalArea, sx, sy);
    tl.title.x *= sx;
    tl.title.y *= sy;
    tl.title.fontSize *= sy;
    tl.horizontalGap = (int)std::lround(tl.horizontalGap * sx);
    tl.shadowOffset = (int)std::lround(tl.shadowOffset * std::min(sx, sy));
}

inline void scaleSystemLayout(SystemThemeConfig& st, float sx, float sy) {
    if (std::fabs(sx - 1.0f) < 0.001f && std::fabs(sy - 1.0f) < 0.001f) return;
    scaleRect(st.listArea, sx, sy);
    scaleRect(st.coverArea, sx, sy);
    scaleRect(st.infoArea, sx, sy);
    scaleRect(st.gridArea, sx, sy);
    scaleRect(st.horizontalArea, sx, sy);
    st.title.x *= sx;
    st.title.y *= sy;
    st.title.fontSize *= sy;
    st.horizontalGap = (int)std::lround(st.horizontalGap * sx);
    st.shadowOffset = (int)std::lround(st.shadowOffset * std::min(sx, sy));
}

// Parse theme layout from theme.ini
inline ThemeLayout parseThemeLayout(const std::string& path) {
    ThemeLayout tl;
    auto ini = parseIni(path);
    auto it = ini.find("theme");
    if (it == ini.end()) return tl;
    auto& theme = it->second;
    // Canvas the coordinates below are authored for (default 640x480). Everything
    // is rescaled to the logical resolution at runtime.
    if (theme.count("canvas_w")) tl.canvasW = std::max(1.0f, (float)std::atof(theme["canvas_w"].c_str()));
    if (theme.count("canvas_h")) tl.canvasH = std::max(1.0f, (float)std::atof(theme["canvas_h"].c_str()));
    // List area: where the rom list text is drawn.
    if (theme.count("list_x")) tl.listArea.x = (float)std::atof(theme["list_x"].c_str());
    if (theme.count("list_y")) tl.listArea.y = (float)std::atof(theme["list_y"].c_str());
    if (theme.count("list_w")) tl.listArea.w = (float)std::atof(theme["list_w"].c_str());
    if (theme.count("list_h")) tl.listArea.h = (float)std::atof(theme["list_h"].c_str());
    applyMargins(tl.listArea, theme, "list", tl.canvasW, tl.canvasH);   // list_left/right/top/bottom
    // Cover area: [theme] cover_x, cover_y, cover_w, cover_h (or cover_* margins)
    if (theme.count("cover_x")) tl.coverArea.x = (float)std::atof(theme["cover_x"].c_str());
    if (theme.count("cover_y")) tl.coverArea.y = (float)std::atof(theme["cover_y"].c_str());
    if (theme.count("cover_w")) tl.coverArea.w = (float)std::atof(theme["cover_w"].c_str());
    if (theme.count("cover_h")) tl.coverArea.h = (float)std::atof(theme["cover_h"].c_str());
    applyMargins(tl.coverArea, theme, "cover", tl.canvasW, tl.canvasH);
    // Info area: [theme] info_x, info_y, info_w, info_h (or info_* margins)
    if (theme.count("info_x")) tl.infoArea.x = (float)std::atof(theme["info_x"].c_str());
    if (theme.count("info_y")) tl.infoArea.y = (float)std::atof(theme["info_y"].c_str());
    if (theme.count("info_w")) tl.infoArea.w = (float)std::atof(theme["info_w"].c_str());
    if (theme.count("info_h")) tl.infoArea.h = (float)std::atof(theme["info_h"].c_str());
    applyMargins(tl.infoArea, theme, "info", tl.canvasW, tl.canvasH);
    // Grid view area: [theme] grid_x, grid_y, grid_w, grid_h (or grid_* margins)
    if (theme.count("grid_x")) tl.gridArea.x = (float)std::atof(theme["grid_x"].c_str());
    if (theme.count("grid_y")) tl.gridArea.y = (float)std::atof(theme["grid_y"].c_str());
    if (theme.count("grid_w")) tl.gridArea.w = (float)std::atof(theme["grid_w"].c_str());
    if (theme.count("grid_h")) tl.gridArea.h = (float)std::atof(theme["grid_h"].c_str());
    applyMargins(tl.gridArea, theme, "grid", tl.canvasW, tl.canvasH);
    // Grid columns override: [theme] grid_cols (0 = auto)
    if (theme.count("grid_cols")) tl.gridCols = (int)std::atoi(theme["grid_cols"].c_str());
    // Grid rows override: [theme] grid_rows (0 = auto)
    if (theme.count("grid_rows")) tl.gridRows = (int)std::atoi(theme["grid_rows"].c_str());
    // Systems grid view area: [theme] sysgrid_x, sysgrid_y, sysgrid_w, sysgrid_h
    // (or sysgrid_* margins). Defaults to the rom grid_* area when not specified.
    tl.sysGridArea = tl.gridArea;
    if (theme.count("sysgrid_x")) tl.sysGridArea.x = (float)std::atof(theme["sysgrid_x"].c_str());
    if (theme.count("sysgrid_y")) tl.sysGridArea.y = (float)std::atof(theme["sysgrid_y"].c_str());
    if (theme.count("sysgrid_w")) tl.sysGridArea.w = (float)std::atof(theme["sysgrid_w"].c_str());
    if (theme.count("sysgrid_h")) tl.sysGridArea.h = (float)std::atof(theme["sysgrid_h"].c_str());
    applyMargins(tl.sysGridArea, theme, "sysgrid", tl.canvasW, tl.canvasH);
    tl.sysGridCols = tl.gridCols;
    if (theme.count("sysgrid_cols")) tl.sysGridCols = (int)std::atoi(theme["sysgrid_cols"].c_str());
    tl.sysGridRows = tl.gridRows;
    if (theme.count("sysgrid_rows")) tl.sysGridRows = (int)std::atoi(theme["sysgrid_rows"].c_str());
    // Horizontal view area: [theme] hlist_x, hlist_y, hlist_w, hlist_h (or hlist_* margins)
    if (theme.count("hlist_x")) tl.horizontalArea.x = (float)std::atof(theme["hlist_x"].c_str());
    if (theme.count("hlist_y")) tl.horizontalArea.y = (float)std::atof(theme["hlist_y"].c_str());
    if (theme.count("hlist_w")) tl.horizontalArea.w = (float)std::atof(theme["hlist_w"].c_str());
    if (theme.count("hlist_h")) tl.horizontalArea.h = (float)std::atof(theme["hlist_h"].c_str());
    applyMargins(tl.horizontalArea, theme, "hlist", tl.canvasW, tl.canvasH);
    // Horizontal tiles override: [theme] hlist_tiles (0 = auto)
    if (theme.count("hlist_tiles")) tl.horizontalTiles = (int)std::atoi(theme["hlist_tiles"].c_str());
    // Horizontal wrap-around: [theme] hlist_wrap (true/false, default true)
    if (theme.count("hlist_wrap")) tl.horizontalWrap = (theme["hlist_wrap"] == "true");
    // Horizontal tile spacing: [theme] hlist_gap (pixels, default 25)
    if (theme.count("hlist_gap")) tl.horizontalGap = std::max(0, (int)std::atoi(theme["hlist_gap"].c_str()));
    // Shadow: [theme] shadow_enabled (true/false), shadow_offset (pixels, default 6)
    if (theme.count("shadow_enabled")) tl.shadowEnabled = (theme["shadow_enabled"] == "true");
    if (theme.count("shadow_offset")) tl.shadowOffset = (int)std::atoi(theme["shadow_offset"].c_str());
    // Title: [theme] title_visible (true/false), title_x, title_y, title_font_size, title_logo, title_color
    if (theme.count("title_visible")) tl.title.visible = (theme["title_visible"] == "true");
    if (theme.count("title_x")) tl.title.x = (float)std::atof(theme["title_x"].c_str());
    if (theme.count("title_y")) tl.title.y = (float)std::atof(theme["title_y"].c_str());
    if (theme.count("title_font_size")) tl.title.fontSize = (float)std::atof(theme["title_font_size"].c_str());
    if (theme.count("title_logo")) tl.title.logo = trim(theme["title_logo"]);
    if (theme.count("title_color")) tl.title.textColor = (uint32_t)std::strtol(theme["title_color"].c_str(), nullptr, 16);
    // Text colors
    if (theme.count("list_text_color")) tl.listTextColor = (uint32_t)std::strtol(theme["list_text_color"].c_str(), nullptr, 16);
    if (theme.count("system_text_color")) tl.systemTextColor = (uint32_t)std::strtol(theme["system_text_color"].c_str(), nullptr, 16);
    if (theme.count("rom_list_text_color")) tl.romListTextColor = (uint32_t)std::strtol(theme["rom_list_text_color"].c_str(), nullptr, 16);
    if (theme.count("arrow_color")) tl.arrowColor = (uint32_t)std::strtol(theme["arrow_color"].c_str(), nullptr, 16);
    return tl;
}

// Parse system-specific theme layout from theme.ini
inline std::unordered_map<std::string, SystemThemeConfig>
parseSystemThemeLayouts(const std::string& path, const SystemMap& sysMap, const ThemeLayout& globalLayout) {
    std::unordered_map<std::string, SystemThemeConfig> result;
    auto ini = parseIni(path);
    for (auto& sysKv : sysMap) {
        std::string sysName = sysKv.first;
        std::string section = "theme." + sysName;
        auto sectionIt = ini.find(section);
        if (sectionIt == ini.end()) continue;
        auto& theme = sectionIt->second;
        SystemThemeConfig stc;
        stc.listArea = globalLayout.listArea;
        stc.coverArea = globalLayout.coverArea;
        stc.infoArea = globalLayout.infoArea;
        stc.gridArea = globalLayout.gridArea;
        stc.gridCols = globalLayout.gridCols;
        stc.gridRows = globalLayout.gridRows;
        stc.horizontalArea = globalLayout.horizontalArea;
        stc.horizontalTiles = globalLayout.horizontalTiles;
        stc.horizontalWrap = globalLayout.horizontalWrap;
        stc.horizontalGap = globalLayout.horizontalGap;
        stc.shadowEnabled = globalLayout.shadowEnabled;
        stc.shadowOffset = globalLayout.shadowOffset;
        stc.title = globalLayout.title;
        stc.listTextColor = globalLayout.listTextColor;
        stc.systemTextColor = globalLayout.systemTextColor;
        stc.romListTextColor = globalLayout.romListTextColor;
        stc.arrowColor = globalLayout.arrowColor;
        if (theme.count("list_x")) stc.listArea.x = (float)std::atof(theme["list_x"].c_str());
        if (theme.count("list_y")) stc.listArea.y = (float)std::atof(theme["list_y"].c_str());
        if (theme.count("list_w")) stc.listArea.w = (float)std::atof(theme["list_w"].c_str());
        if (theme.count("list_h")) stc.listArea.h = (float)std::atof(theme["list_h"].c_str());
        applyMargins(stc.listArea, theme, "list", globalLayout.canvasW, globalLayout.canvasH);
        if (theme.count("cover_x")) stc.coverArea.x = (float)std::atof(theme["cover_x"].c_str());
        if (theme.count("cover_y")) stc.coverArea.y = (float)std::atof(theme["cover_y"].c_str());
        if (theme.count("cover_w")) stc.coverArea.w = (float)std::atof(theme["cover_w"].c_str());
        if (theme.count("cover_h")) stc.coverArea.h = (float)std::atof(theme["cover_h"].c_str());
        applyMargins(stc.coverArea, theme, "cover", globalLayout.canvasW, globalLayout.canvasH);
        if (theme.count("info_x")) stc.infoArea.x = (float)std::atof(theme["info_x"].c_str());
        if (theme.count("info_y")) stc.infoArea.y = (float)std::atof(theme["info_y"].c_str());
        if (theme.count("info_w")) stc.infoArea.w = (float)std::atof(theme["info_w"].c_str());
        if (theme.count("info_h")) stc.infoArea.h = (float)std::atof(theme["info_h"].c_str());
        applyMargins(stc.infoArea, theme, "info", globalLayout.canvasW, globalLayout.canvasH);
        // Grid view area (grid_* margins override the inherited rectangle edge by edge)
        if (theme.count("grid_x")) stc.gridArea.x = (float)std::atof(theme["grid_x"].c_str());
        if (theme.count("grid_y")) stc.gridArea.y = (float)std::atof(theme["grid_y"].c_str());
        if (theme.count("grid_w")) stc.gridArea.w = (float)std::atof(theme["grid_w"].c_str());
        if (theme.count("grid_h")) stc.gridArea.h = (float)std::atof(theme["grid_h"].c_str());
        applyMargins(stc.gridArea, theme, "grid", globalLayout.canvasW, globalLayout.canvasH);
        if (theme.count("grid_cols")) stc.gridCols = (int)std::atoi(theme["grid_cols"].c_str());
        if (theme.count("grid_rows")) stc.gridRows = (int)std::atoi(theme["grid_rows"].c_str());
        // Horizontal view area
        if (theme.count("hlist_x")) stc.horizontalArea.x = (float)std::atof(theme["hlist_x"].c_str());
        if (theme.count("hlist_y")) stc.horizontalArea.y = (float)std::atof(theme["hlist_y"].c_str());
        if (theme.count("hlist_w")) stc.horizontalArea.w = (float)std::atof(theme["hlist_w"].c_str());
        if (theme.count("hlist_h")) stc.horizontalArea.h = (float)std::atof(theme["hlist_h"].c_str());
        applyMargins(stc.horizontalArea, theme, "hlist", globalLayout.canvasW, globalLayout.canvasH);
        if (theme.count("hlist_tiles")) stc.horizontalTiles = (int)std::atoi(theme["hlist_tiles"].c_str());
        if (theme.count("hlist_wrap")) stc.horizontalWrap = (theme["hlist_wrap"] == "true");
        if (theme.count("hlist_gap")) stc.horizontalGap = std::max(0, (int)std::atoi(theme["hlist_gap"].c_str()));
        // Shadow settings
        if (theme.count("shadow_enabled")) stc.shadowEnabled = (theme["shadow_enabled"] == "true");
        if (theme.count("shadow_offset")) stc.shadowOffset = (int)std::atoi(theme["shadow_offset"].c_str());
        // Title settings
        if (theme.count("title_visible")) stc.title.visible = (theme["title_visible"] == "true");
        if (theme.count("title_x")) stc.title.x = (float)std::atof(theme["title_x"].c_str());
        if (theme.count("title_y")) stc.title.y = (float)std::atof(theme["title_y"].c_str());
        if (theme.count("title_font_size")) stc.title.fontSize = (float)std::atof(theme["title_font_size"].c_str());
        if (theme.count("title_logo")) stc.title.logo = trim(theme["title_logo"]);
        if (theme.count("title_color")) stc.title.textColor = (uint32_t)std::strtol(theme["title_color"].c_str(), nullptr, 16);
        // Text colors
        if (theme.count("list_text_color")) stc.listTextColor = (uint32_t)std::strtol(theme["list_text_color"].c_str(), nullptr, 16);
        if (theme.count("system_text_color")) stc.systemTextColor = (uint32_t)std::strtol(theme["system_text_color"].c_str(), nullptr, 16);
        if (theme.count("rom_list_text_color")) stc.romListTextColor = (uint32_t)std::strtol(theme["rom_list_text_color"].c_str(), nullptr, 16);
        if (theme.count("arrow_color")) stc.arrowColor = (uint32_t)std::strtol(theme["arrow_color"].c_str(), nullptr, 16);
        result[sysName] = stc;
    }
    return result;
}
