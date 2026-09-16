#pragma once
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdint>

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

// Parsed config for a single system
struct SystemConfig {
    std::string name;
    std::vector<std::string> extensions;
    std::string emulator;
    std::string coverDir = "";  // folder name under roms/<system>/ (empty = use default)
    bool gridView = false;       // default view type for this system
    std::string background = ""; // theme image name under backgrounds/ (empty = use global default)
};

// Layout rectangle for theme areas
struct LayoutRect {
    float x = 0.0f;      // left offset (pixels)
    float y = 0.0f;      // top offset (pixels)
    float w = 0.0f;      // width (pixels)
    float h = 0.0f;      // height (pixels)
};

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
    LayoutRect listArea;  // area for ROM list text
    LayoutRect coverArea; // area for cover art (list view)
    LayoutRect infoArea;  // area for ROM/info text
    LayoutRect gridArea;  // area for entire grid view (offset + dimensions)
    int gridCols = 0;     // 0 = auto-calculate
    int gridRows = 0;     // 0 = auto-calculate
    LayoutRect horizontalArea;  // area for horizontal view (offset + dimensions)
    int horizontalTiles = 0;    // 0 = auto-calculate
    bool horizontalWrap = true; // cyclic horizontal list (last -> first, first -> last)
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

inline SystemMap loadSystemConfig(const std::string& path, const std::string& defaultCoverDir = "media") {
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
                    if (sectionIt->second.count("cover_dir")) sc.coverDir = sectionIt->second["cover_dir"];
                    else sc.coverDir = defaultCoverDir;
                    if (sectionIt->second.count("view")) sc.gridView = (sectionIt->second["view"] == "grid");
                    if (sectionIt->second.count("background")) sc.background = sectionIt->second["background"];
                    sysMap[name] = sc;
                }
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    return sysMap;
}

// Parse theme layout from theme.ini
inline ThemeLayout parseThemeLayout(const std::string& path) {
    ThemeLayout tl;
    auto ini = parseIni(path);
    auto it = ini.find("theme");
    if (it == ini.end()) return tl;
    auto& theme = it->second;
    // List area: [theme] list_x, list_y, list_w, list_h
    if (theme.count("list_x")) tl.listArea.x = (float)std::atof(theme["list_x"].c_str());
    if (theme.count("list_y")) tl.listArea.y = (float)std::atof(theme["list_y"].c_str());
    if (theme.count("list_w")) tl.listArea.w = (float)std::atof(theme["list_w"].c_str());
    if (theme.count("list_h")) tl.listArea.h = (float)std::atof(theme["list_h"].c_str());
    // Cover area: [theme] cover_x, cover_y, cover_w, cover_h
    if (theme.count("cover_x")) tl.coverArea.x = (float)std::atof(theme["cover_x"].c_str());
    if (theme.count("cover_y")) tl.coverArea.y = (float)std::atof(theme["cover_y"].c_str());
    if (theme.count("cover_w")) tl.coverArea.w = (float)std::atof(theme["cover_w"].c_str());
    if (theme.count("cover_h")) tl.coverArea.h = (float)std::atof(theme["cover_h"].c_str());
    // Info area: [theme] info_x, info_y, info_w, info_h
    if (theme.count("info_x")) tl.infoArea.x = (float)std::atof(theme["info_x"].c_str());
    if (theme.count("info_y")) tl.infoArea.y = (float)std::atof(theme["info_y"].c_str());
    if (theme.count("info_w")) tl.infoArea.w = (float)std::atof(theme["info_w"].c_str());
    if (theme.count("info_h")) tl.infoArea.h = (float)std::atof(theme["info_h"].c_str());
    // Grid view area: [theme] grid_x, grid_y, grid_w, grid_h
    if (theme.count("grid_x")) tl.gridArea.x = (float)std::atof(theme["grid_x"].c_str());
    if (theme.count("grid_y")) tl.gridArea.y = (float)std::atof(theme["grid_y"].c_str());
    if (theme.count("grid_w")) tl.gridArea.w = (float)std::atof(theme["grid_w"].c_str());
    if (theme.count("grid_h")) tl.gridArea.h = (float)std::atof(theme["grid_h"].c_str());
    // Grid columns override: [theme] grid_cols (0 = auto)
    if (theme.count("grid_cols")) tl.gridCols = (int)std::atoi(theme["grid_cols"].c_str());
    // Grid rows override: [theme] grid_rows (0 = auto)
    if (theme.count("grid_rows")) tl.gridRows = (int)std::atoi(theme["grid_rows"].c_str());
    // Horizontal view area: [theme] hlist_x, hlist_y, hlist_w, hlist_h
    if (theme.count("hlist_x")) tl.horizontalArea.x = (float)std::atof(theme["hlist_x"].c_str());
    if (theme.count("hlist_y")) tl.horizontalArea.y = (float)std::atof(theme["hlist_y"].c_str());
    if (theme.count("hlist_w")) tl.horizontalArea.w = (float)std::atof(theme["hlist_w"].c_str());
    if (theme.count("hlist_h")) tl.horizontalArea.h = (float)std::atof(theme["hlist_h"].c_str());
    // Horizontal tiles override: [theme] hlist_tiles (0 = auto)
    if (theme.count("hlist_tiles")) tl.horizontalTiles = (int)std::atoi(theme["hlist_tiles"].c_str());
    // Horizontal wrap-around: [theme] hlist_wrap (true/false, default true)
    if (theme.count("hlist_wrap")) tl.horizontalWrap = (theme["hlist_wrap"] == "true");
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
        if (theme.count("cover_x")) stc.coverArea.x = (float)std::atof(theme["cover_x"].c_str());
        if (theme.count("cover_y")) stc.coverArea.y = (float)std::atof(theme["cover_y"].c_str());
        if (theme.count("cover_w")) stc.coverArea.w = (float)std::atof(theme["cover_w"].c_str());
        if (theme.count("cover_h")) stc.coverArea.h = (float)std::atof(theme["cover_h"].c_str());
        if (theme.count("info_x")) stc.infoArea.x = (float)std::atof(theme["info_x"].c_str());
        if (theme.count("info_y")) stc.infoArea.y = (float)std::atof(theme["info_y"].c_str());
        if (theme.count("info_w")) stc.infoArea.w = (float)std::atof(theme["info_w"].c_str());
        if (theme.count("info_h")) stc.infoArea.h = (float)std::atof(theme["info_h"].c_str());
        // Grid view area
        if (theme.count("grid_x")) stc.gridArea.x = (float)std::atof(theme["grid_x"].c_str());
        if (theme.count("grid_y")) stc.gridArea.y = (float)std::atof(theme["grid_y"].c_str());
        if (theme.count("grid_w")) stc.gridArea.w = (float)std::atof(theme["grid_w"].c_str());
        if (theme.count("grid_h")) stc.gridArea.h = (float)std::atof(theme["grid_h"].c_str());
        if (theme.count("grid_cols")) stc.gridCols = (int)std::atoi(theme["grid_cols"].c_str());
        if (theme.count("grid_rows")) stc.gridRows = (int)std::atoi(theme["grid_rows"].c_str());
        // Horizontal view area
        if (theme.count("hlist_x")) stc.horizontalArea.x = (float)std::atof(theme["hlist_x"].c_str());
        if (theme.count("hlist_y")) stc.horizontalArea.y = (float)std::atof(theme["hlist_y"].c_str());
        if (theme.count("hlist_w")) stc.horizontalArea.w = (float)std::atof(theme["hlist_w"].c_str());
        if (theme.count("hlist_h")) stc.horizontalArea.h = (float)std::atof(theme["hlist_h"].c_str());
        if (theme.count("hlist_tiles")) stc.horizontalTiles = (int)std::atoi(theme["hlist_tiles"].c_str());
        if (theme.count("hlist_wrap")) stc.horizontalWrap = (theme["hlist_wrap"] == "true");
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
