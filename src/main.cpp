#include <SDL.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>
#if defined(__linux__)
#include <malloc.h>
#endif
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <atomic>
#include <fcntl.h>
#include <unistd.h>

#include "lib.h"
#include "config.h"
#include "alias.h"
#include "metadata.h"
#include "launch.h"
#include "menu.h"
#include "view.h"
#include "music.h"
#include "api.h"
#include "video.h"
#include "display.h"

// ================================================================== config

// Button layout for pads SDL has no game-controller mapping for (knulli's
// onboard pads are plain joysticks as far as SDL is concerned). -1 means
// "not set": config.ini [controller] overrides are merged over the built-in
// layout of the device that is connected.
struct ControllerMap {
    int a = -1, b = -1, x = -1, y = -1;
    int d = -1;                              // the fourth face button (A B C D pads)
    int start = -1, select = -1;
    int l1 = -1, r1 = -1, l2 = -1, r2 = -1;
    int up = -1, down = -1, left = -1, right = -1;   // d-pad exposed as buttons
    int axisX = -1, axisY = -1;                      // stick / d-pad exposed as axes
    // Some arcade pads report the stick with the opposite polarity of SDL's
    // convention (positive = right/down). Flip the axis when needed (-1 unset).
    int invertX = -1, invertY = -1;
};

// What the header shows in the top-right corner: Wi-Fi, battery, clock.
// How the values are gathered is in the status section further down.
struct SystemStatus {
    int battery = -1;         // -1 = the system reports no battery
    bool charging = false;
    bool wifi = false;
    std::string wifiName;     // interface the verdict came from
    int bt = -1;              // -1 = no Bluetooth config (glyph hidden), 0 = off, 1 = on
    std::string clock = "--:--";
};

// Cover flow motion tuning: the optional [coverflow] section of theme.ini.
// Every key is optional and falls back to the built-in default here; a value
// the parser cannot read is rejected (logged under LAUNCHER_DEBUG) and the
// default is used, a number outside the safe range is clamped (logged). The
// shipped theme.ini documents every key with its default commented out.
struct CoverFlowConfig {
    float rotation = 60.0f;       // degrees a side cover is turned (0..85)
    float turnSpan = 0.5f;        // fraction of a slot to finish turning/receding/dimming (0.1..1)
    float centerGap = 0.62f;      // first-neighbour offset, fraction of the cover width (0.2..2)
    float recede = 220.0f;        // depth side covers settle back to (0..2000)
    int perspective = 1000;       // CSS-style perspective distance (300..20000)
    int sideBrightness = 128;     // side covers' brightness at rest (0..255)
    float speed = 7.0f;           // slide spring natural frequency, higher = faster (1..30)
    float reflection = 0.25f;     // reflection height, fraction of the cover height (0..1, 0 = off)
    bool carouselUpRight = true;  // carousel deck orientation (false = up-left)
};

struct AppConfig {
    int logicalW = 640;
    int logicalH = 480;
    int windowScale = 2;  // window is logical * scale
    std::string romsDir = "roms";
    std::string baseDir = ""; // base directory (app directory)
    bool displayFromConfig = false; // [display] width/height given in config.ini
    std::string defaultCoverDir = "media";
    std::vector<std::string> defaultArtOrder;      // [settings] coverStyle: art kinds to prefer, in order
    std::string coresDir = "";                     // [settings] coresDir: folder holding <core>_libretro.so
    std::string themeFile = "theme.ini"; // theme layout config file
    std::string backgroundDir = "backgrounds"; // folder holding theme images (relative to the app dir; default "backgrounds")
    std::string systemArtDir = "";             // folder of per-system console art ("logo.png" per subdir or <system>.png)
    std::string defaultBackground = "";        // global default theme name (empty = procedural gradient)
    std::string systemsBackground = "";        // systems view background (empty = use defaultBackground)
    bool systemsGridStart = false;             // [systems] view = grid: start on the grid, not the strip
    Uint8 backgroundOverlay = 100;             // dim overlay alpha drawn over theme image (0..255)
    SystemMap systems;    // parsed system configs
    ThemeLayout themeLayout; // global theme layout (list, cover, info areas)
    std::unordered_map<std::string, SystemThemeConfig> systemThemeLayouts; // per-system theme layouts
    CoverFlowConfig cflow;   // theme.ini [coverflow]: cover flow motion tuning
    ControllerMap controller;   // raw-joystick button layout (config.ini [controller])
    // Header status indicators (config.ini [status]); -1 means "auto-detect".
    bool statusVisible = true;
    int statusBattery = -1;     // forced battery percentage (boards with no sysfs battery)
    int statusWifi = -1;        // 1 = connected, 0 = disconnected
    int statusBt = -1;          // forced Bluetooth state: 1 = on, 0 = off
    std::string wifiInterface;  // interface to report in the debug trace
    // Control API ([api] section, --api* command line): a small HTTP server
    // the launcher runs so scripts and test harnesses can drive everything
    // the UI exposes. It binds to the loopback by default - only processes
    // on the device itself can reach it; binding elsewhere (--api-bind
    // 0.0.0.0) is a deliberate choice and has no authentication.
    bool apiEnabled = true;
    int apiPort = 8080;
    std::string apiBind = "127.0.0.1";
    // Video previews ([video] section): the focused cover-flow card plays its
    // clip's video instead of the still cover. Silent; the ffmpeg-subprocess
    // backend (src/video.h) degrades to the cover when no clip, no binary or
    // a broken file is all there is.
    bool videoEnabled = true;
    int videoDelayMs = 450;   // how long the selection settles before a clip starts
    int videoFadeMs = 250;    // cross-fade from the still cover to the first clip frames
    int videoThreads = 2;     // ffmpeg decoder threads; the renderer keeps the rest
    bool showHints = true;      // controller hint bar at the bottom of every view
    // config.ini [settings] hintShade / hintShadeAlpha: the hint bar sits on a
    // borderless band whose alpha ramps down to the bottom of the screen, so the
    // backdrop fades into it instead of being covered by a box.
    bool hintShade = true;
    int hintShadeAlpha = 190;   // opacity in the solid part of the band (0 = no band)
    // Gamelist description of the selected rom (config.ini [settings] descriptions).
    // Off = the description block under the selected cover / beside the cover column
    // is not drawn at all.
    bool showDescriptions = true;
    // Horizontal rom strip: "selected" prints only the current title, in a larger
    // font (config.ini [settings] stripLabels = selected); "all" (the knulli default)
    // prints a small label under every tile. Tiles without cover art always keep
    // their name - there the name is the tile.
    bool stripLabelsSelectedOnly = false;
    // How fast the strip caption and the description crossfade when the selection
    // changes (4.0 = about a quarter of a second). --fade-rate slows it down so a
    // transition can be inspected frame by frame.
    float fadeRate = 4.0f;
    // How long the strip waits after a selection change before the description
    // starts fading in, so the caption is readable first (config.ini descDelay).
    float descDelay = 0.5f;
    // A description longer than the viewport scrolls up in a loop
    // (config.ini descScroll = 1): the first lines hold for descScrollHold seconds,
    // the text then slides up at descScrollSpeed px/s until the last line fits,
    // holds for descScrollHold seconds again, and the cycle restarts at the top.
    bool descScroll = true;
    float descScrollSpeed = 12.0f;
    float descScrollHold = 1.0f;
    // Global output level (config.ini [settings] volume, 0..100). /dev/sound has
    // no volume ioctl, so the level is applied by the gain stage the RetroArch
    // OSS driver carries; the launcher mirrors it into volume.ini next to
    // config.ini and the driver re-reads it while a game is running.
    int volume = 100;
    bool volumeMuted = false;
    // LCD backlight level, as a percentage of the panel's PWM range (config.ini
    // [settings] lcdBrightness). The gl5201 node takes 0..max_brightness (160 on
    // this board); the dial floor is 15% because the PWM flickers below ~24 counts.
    int lcdBrightness = 100;
    // Background music: 1 = play the knulli track collection
    // (/usr/share/knulli/music) through SDL2_mixer, 0 = off. config.ini seeds
    // it, the SOUND card's MUSIC row toggles it, volume.ini remembers it.
    int musicEnabled = 1;
    // The volume/brightness change notification, drawn like knulli-overlay's
    // level card: a rounded panel in the top right corner under the status
    // cluster, with an icon, segment bars filling from the bottom and the value
    // as a percentage. levelScale is the overlay's own "scale" knob.
    bool levelPanel = true;
    int levelSegments = 5;
    float levelScale = 1.0f;
    float levelDuration = 1.0f;   // seconds the card lives after the last press;
                                  // the last 0.5 s of that is the fade-out
    LaunchSettings launch;      // how a rom is started (config.ini [launch])
    // RetroArch factory settings from config.ini: [core.<core>] applies to every
    // rom run with that core, [system.<system>] to a rom folder and wins over the
    // core section. They are written into the --appendconfig file just before a
    // game starts (see raOverrideText).
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> raCoreCfg;
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> raSystemCfg;
    // Three independent text scales (config.ini [settings], and the USER INTERFACE
    // menu card). Each board's panel is different, so the type is tuned by role
    // rather than by one global factor:
    //   titleScale  - rom labels, descriptions and the metadata block
    //   chromeScale - the header (system name, clock, battery, Wi-Fi) and the hint bar
    //   menuScale   - the menu and the view card
    float titleScale = 1.0f;
    float chromeScale = 1.0f;
    float menuScale = 1.0f;
    // UI accent/highlight used by the menu and view panels. config.ini accepts a
    // preset name or a 6-digit RGB hex value; the USER INTERFACE card cycles presets.
    uint32_t highlightColor = 0xF7D647;  // yellow
};

// Text size for one of the three roles. Every size is a fraction of the logical
// height (so it follows the panel resolution) multiplied by the scale of the role
// it belongs to: titles, header/hint chrome, or the menu.
static inline int fontPx(const AppConfig& cfg, double frac, float scale) {
    return std::max(1, (int)std::lround(cfg.logicalH * frac * scale));
}

// The header is a single shallow row - the system name on the left, the position
// line and the view name on the right - all at this size, so the cover-flow fan
// can start just below it.
static inline int headerFontPx(const AppConfig& cfg) {
    return clampi(fontPx(cfg, 0.030, cfg.chromeScale), 9, 18);
}

// Device model string, e.g. "TrimUI Brick" from /proc/device-tree/model on the
// handhelds (NUL/newline trimmed). Empty on desktop platforms, which have no
// such node - the [scales] config section then simply never matches.
static std::string deviceModel() {
    std::ifstream f("/proc/device-tree/model");
    if (!f) return "";
    std::string s;
    std::getline(f, s);
    // The node is NUL-terminated; getline stops at the newline, so drop anything
    // after the first NUL and trim whitespace.
    size_t z = s.find('\0');
    if (z != std::string::npos) s = s.substr(0, z);
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return s.substr(a, b - a + 1);
}

// Normalise a device name for matching: lower-case, and spaces/underscores
// count as dashes so "TrimUI Brick", "trimui_brick" and "trimui-brick" are the
// same key. Used for the [scales] section.
static std::string normDeviceKey(std::string s) {
    for (auto& c : s) {
        if (c == ' ' || c == '_' || c == '-') c = '-';
        else c = (char)std::tolower((unsigned char)c);
    }
    return s;
}

// The "app directory" is where config.ini, theme.ini, alias.txt and assets/
// live. During development the binary is built in build/ and the app directory
// is the repository root (exeDir/../). When installed by knulli the binary is
// in /usr/bin and the data in /usr/share/launcher, so the app directory has to
// be looked for rather than assumed.
// Order: --base <dir>, LAUNCHER_BASE_DIR, exeDir/../, exeDir, cwd,
// then the packaged location.
static std::string resolveBaseDir(const std::string& cliBase) {
    auto stripSlash = [](std::string p) {
        while (!p.empty() && p.back() == '/') p.pop_back();
        return p;
    };

    std::vector<std::string> candidates;
    if (!cliBase.empty()) candidates.push_back(cliBase);
    if (const char* env = getenv("LAUNCHER_BASE_DIR")) candidates.push_back(env);

    std::string exeDir;
    if (char* base = SDL_GetBasePath()) {
        exeDir = base;
        SDL_free(base);
        exeDir = stripSlash(exeDir);
    }
    if (!exeDir.empty()) {
        candidates.push_back(exeDir + "/..");   // dev layout: build/launcher
        candidates.push_back(exeDir);          // data shipped next to the binary
    }
    candidates.push_back(".");
    candidates.push_back("/usr/share/launcher");

    for (const auto& c : candidates) {
        if (fileExists(joinPath(c, "config.ini")))
            return stripSlash(c) + "/";
    }
    return stripSlash(exeDir) + "/../";
}

// Rotation and the output path (src/display.h).
static Display gDisplay;

static void parseDisplay(const std::string& baseDir, AppConfig& cfg) {
    auto ini = parseIni(joinPath(baseDir, "config.ini"));
    auto it = ini.find("display");
    if (it == ini.end()) return;
    auto& d = it->second;
    if (d.count("rotate")) {
        int r = ((std::atoi(d["rotate"].c_str()) % 360) + 360) % 360;
        gDisplay.opt.rotate = (r == 90 || r == 180 || r == 270) ? r : 0;
    }
    if (d.count("output")) {
        std::string o = lower(trim(d["output"]));
        gDisplay.opt.output = (o == "sdl" || o == "fbdev") ? o : "auto";
    }
    if (d.count("fbdev")) gDisplay.opt.fbdev = trim(d["fbdev"]);
    if (d.count("fbmem")) gDisplay.opt.fbmem = trim(d["fbmem"]);
    if (d.count("vsync")) gDisplay.opt.vsync = trim(d["vsync"]);
    if (d.count("cores")) gDisplay.opt.cores = lower(trim(d["cores"]));
    // before any thread starts, so every one inherits it
    if (gDisplay.opt.cores == "fastest") Display::useFastestCores();
    if (d.count("width"))  { cfg.logicalW = clampi(std::atoi(d["width"].c_str()), 1, 4096); cfg.displayFromConfig = true; }
    if (d.count("height")) { cfg.logicalH = clampi(std::atoi(d["height"].c_str()), 1, 4096); cfg.displayFromConfig = true; }
    // Window size = logical size * scale. 1 is what a handheld screen wants.
    if (d.count("scale")) cfg.windowScale = clampi(std::atoi(d["scale"].c_str()), 1, 4);
}

// UI highlight colours are written either as a preset name or as a 6-digit RGB
// hex value, with or without the leading 0x/#.
static uint32_t parseHighlightColor(const std::string& raw, uint32_t fallback) {
    std::string s = raw;
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
        s.pop_back();
    if (s.empty()) return fallback;

    static const std::unordered_map<std::string, uint32_t> presets = {
        {"yellow",  0xF7D647},
        {"gold",    0xE9C467},
        {"orange",  0xE68947},
        {"red",     0xD9555C},
        {"green",   0x6BC97A},
        {"cyan",    0x4EC9C9},
        {"blue",    0x5B9DF0},
        {"purple",  0xB073D6},
        {"white",   0xE8E8E8},
    };

    for (auto& ch : s) ch = (char)std::tolower((unsigned char)ch);
    auto preset = presets.find(s);
    if (preset != presets.end()) return preset->second;

    if (!s.empty() && (s.front() == '#' || (s.size() > 1 && s[0] == '0' && s[1] == 'x'))) {
        if (s.front() == '#') s.erase(s.begin());
        else s.erase(s.begin(), s.begin() + 2);
    }
    if (s.size() == 6) {
        bool hex = true;
        for (char ch : s) {
            if (!(std::isdigit((unsigned char)ch) ||
                  (ch >= 'a' && ch <= 'f'))) {
                hex = false;
                break;
            }
        }
        if (hex) return (uint32_t)std::strtol(s.c_str(), nullptr, 16);
    }
    return fallback;
}

// ES-DE's own folders, outside the roms: [settings] mediaDir (downloaded_media:
// <mediaDir>/<system>/miximages/<rom>.png and the other kinds beside it) and
// gamelistDir (<gamelistDir>/<system>/gamelist.xml). Empty: only the roms folder.
static std::string gMediaDir, gGamelistDir;

static void parseSettings(const std::string& baseDir, AppConfig& cfg) {
    cfg.baseDir = baseDir;
    std::string configPath = joinPath(baseDir, "config.ini");
    // Try reading from config.ini instead
    if (fileExists(configPath)) {
        auto ini = parseIni(configPath);
        auto settingsIt = ini.find("settings");
        if (settingsIt != ini.end()) {
            auto settings = settingsIt->second;
            if (settings.count("romsDir")) {
                std::string romsDir = settings["romsDir"];
                // Trim whitespace
                size_t start = romsDir.find_first_not_of(" \t");
                size_t end = romsDir.find_last_not_of(" \t");
                if (start != std::string::npos) {
                    romsDir = romsDir.substr(start, end - start + 1);
                }
                // Unescape \ sequences (e.g., \  -> space)
                for (size_t i = 0; i < romsDir.size(); i++) {
                    if (romsDir[i] == '\\' && i + 1 < romsDir.size()) {
                        romsDir.erase(i, 1);
                    }
                }
                // Make path absolute if it's relative
                if (romsDir.size() > 0 && romsDir[0] != '/') {
                    romsDir = joinPath(baseDir, romsDir);
                }
                cfg.romsDir = romsDir;
            }
            if (settings.count("coverDir")) {
                std::string coverDir = settings["coverDir"];
                size_t start = coverDir.find_first_not_of(" \t");
                size_t end = coverDir.find_last_not_of(" \t");
                if (start != std::string::npos) {
                    cfg.defaultCoverDir = coverDir.substr(start, end - start + 1);
                }
            }
            if (settings.count("mediaDir")) gMediaDir = trim(settings["mediaDir"]);
            if (settings.count("gamelistDir")) gGamelistDir = trim(settings["gamelistDir"]);
            if (!gMediaDir.empty() && gMediaDir[0] != '/') gMediaDir = joinPath(baseDir, gMediaDir);
            if (!gGamelistDir.empty() && gGamelistDir[0] != '/') gGamelistDir = joinPath(baseDir, gGamelistDir);
            if (settings.count("coverStyle") || settings.count("art")) {
                const std::string& style = settings.count("coverStyle") ? settings["coverStyle"] : settings["art"];
                cfg.defaultArtOrder = splitList(style);
            }
            // Folder the libretro cores live in. When it is given, the View
            // panel's CORE row only offers cores whose .so is really on the card.
            if (settings.count("coresDir")) cfg.coresDir = trim(settings["coresDir"]);
            else if (settings.count("coreDir")) cfg.coresDir = trim(settings["coreDir"]);
            if (!cfg.coresDir.empty() && cfg.coresDir[0] != '/')
                cfg.coresDir = joinPath(baseDir, cfg.coresDir);
            if (settings.count("background")) {
                cfg.defaultBackground = trim(settings["background"]);
            }
            if (settings.count("backgroundDir")) {
                cfg.backgroundDir = trim(settings["backgroundDir"]);
                // Relative art folders are relative to the app directory.
                if (!cfg.backgroundDir.empty() && cfg.backgroundDir[0] != '/')
                    cfg.backgroundDir = joinPath(baseDir, cfg.backgroundDir);
            }
            if (settings.count("systemArtDir")) {
                cfg.systemArtDir = trim(settings["systemArtDir"]);
                // Each comma separated root may be relative to the app directory.
                if (!cfg.systemArtDir.empty()) {
                    std::string abs;
                    size_t pos = 0;
                    while (pos < cfg.systemArtDir.size()) {
                        size_t comma = cfg.systemArtDir.find(',', pos);
                        std::string part = trim(cfg.systemArtDir.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos));
                        if (!part.empty()) {
                            if (part[0] != '/') part = joinPath(baseDir, part);
                            abs += (abs.empty() ? "" : ",") + part;
                        }
                        if (comma == std::string::npos) break;
                        pos = comma + 1;
                    }
                    cfg.systemArtDir = abs;
                }
            }
            if (settings.count("backgroundOverlay")) {
                cfg.backgroundOverlay = (Uint8)clampi(std::atoi(settings["backgroundOverlay"].c_str()), 0, 255);
            }
            if (settings.count("systemsBackground")) {
                cfg.systemsBackground = trim(settings["systemsBackground"]);
            }
            // [systems] view = grid starts the front end on the systems grid;
            // "strip" (the default) keeps the horizontal carousel.
            auto systemsIt = ini.find("systems");
            if (systemsIt != ini.end()) {
                auto v = systemsIt->second.find("view");
                if (v != systemsIt->second.end()) {
                    std::string s = lower(trim(v->second));
                    cfg.systemsGridStart = (s == "grid");
                }
            }
            if (settings.count("hints")) {
                std::string v = lower(trim(settings["hints"]));
                cfg.showHints = !(v == "0" || v == "false" || v == "no" || v == "off");
            }
            if (settings.count("hintShade")) {
                std::string v = lower(trim(settings["hintShade"]));
                cfg.hintShade = !(v == "0" || v == "false" || v == "no" || v == "off");
            }
            if (settings.count("hintShadeAlpha")) {
                cfg.hintShadeAlpha = clampi(std::atoi(trim(settings["hintShadeAlpha"]).c_str()), 0, 255);
            }
            if (settings.count("levelPanel")) {
                std::string v = lower(trim(settings["levelPanel"]));
                cfg.levelPanel = !(v == "0" || v == "false" || v == "no" || v == "off");
            }
            if (settings.count("levelSegments"))
                cfg.levelSegments = clampi(std::atoi(trim(settings["levelSegments"]).c_str()), 1, 12);
            if (settings.count("levelScale"))
                cfg.levelScale = (float)clampd(std::atof(trim(settings["levelScale"]).c_str()), 0.5, 2.0);
            if (settings.count("levelDuration"))
                cfg.levelDuration = (float)clampd(std::atof(trim(settings["levelDuration"]).c_str()), 0.3, 6.0);
            if (settings.count("descriptions")) {
                std::string v = lower(trim(settings["descriptions"]));
                cfg.showDescriptions = !(v == "0" || v == "false" || v == "no" || v == "off");
            }
            // How long the caption is shown before the description fades in.
            if (settings.count("descDelay")) {
                double v = std::atof(trim(settings["descDelay"]).c_str());
                if (v >= 0.0) cfg.descDelay = (float)v;
            }
            // Long descriptions scroll up in a loop unless descScroll = 0.
            if (settings.count("descScroll")) {
                std::string v = lower(trim(settings["descScroll"]));
                cfg.descScroll = !(v == "0" || v == "false" || v == "no" || v == "off");
            }
            if (settings.count("descScrollSpeed")) {
                double v = std::atof(trim(settings["descScrollSpeed"]).c_str());
                if (v > 0.0) cfg.descScrollSpeed = (float)v;
            }
            if (settings.count("descScrollHold")) {
                double v = std::atof(trim(settings["descScrollHold"]).c_str());
                if (v >= 0.0) cfg.descScrollHold = (float)v;
            }
            // Global mixer level: volume = 0..100 (percent), mute = 1 silences it.
            if (settings.count("volume")) {
                cfg.volume = clampi(std::atoi(trim(settings["volume"]).c_str()), 0, 100);
            }
            if (settings.count("mute")) {
                std::string v = lower(trim(settings["mute"]));
                cfg.volumeMuted = (v == "1" || v == "true" || v == "yes" || v == "on");
            }
            // LCD backlight: percent of the panel's PWM range (15..100).
            if (settings.count("lcdBrightness")) {
                int b = clampi(std::atoi(trim(settings["lcdBrightness"]).c_str()), 0, 100);
                if (b > 0) cfg.lcdBrightness = b;
            }
            // Background music on/off (default on).
            if (settings.count("music")) {
                std::string v = lower(trim(settings["music"]));
                cfg.musicEnabled = (v == "0" || v == "false" || v == "no" || v == "off") ? 0 : 1;
            }
            // stripLabels = all | selected. Anything else keeps the default.
            if (settings.count("stripLabels")) {
                std::string v = lower(trim(settings["stripLabels"]));
                if (v == "all") cfg.stripLabelsSelectedOnly = false;
                else if (v == "selected" || v == "current" || v == "one")
                    cfg.stripLabelsSelectedOnly = true;
            }
            // Text scales are handled after this block: they also honour the
            // per-device [scales] defaults, which apply with or without
            // [settings] present.
            if (settings.count("highlightColor")) {
                cfg.highlightColor = parseHighlightColor(settings["highlightColor"], cfg.highlightColor);
            } else if (settings.count("highlight")) {
                cfg.highlightColor = parseHighlightColor(settings["highlight"], cfg.highlightColor);
            }
        }
        // Text scales, written as a factor (1.1) or a percentage (110).
        // fontScale is the base for all three; the per-role keys adjust it.
        // When a key is absent the [scales] section can supply a per-device
        // default: it maps a normalised device model (from /proc/device-tree/
        // model, e.g. "TrimUI Brick") to a base scale, so a small handheld
        // panel can ship a bigger default than the desktop 100%. Explicit
        // [settings] keys win over it, and the --font-scale/--title-scale/
        // --chrome-scale/--menu-scale command line options win over everything
        // (they replace the result after config load).
        float devBase = 1.0f;
        auto scalesIt = ini.find("scales");
        if (scalesIt != ini.end()) {
            std::string want = normDeviceKey(deviceModel());
            if (!want.empty()) {
                for (const auto& kv : scalesIt->second) {
                    if (normDeviceKey(trim(kv.first)) == want) {
                        double v = std::atof(kv.second.c_str());
                        if (v > 3.0) v /= 100.0;  // "150" means 150%
                        devBase = (float)clampd(v, 0.6, 2.0);
                        break;
                    }
                }
            }
        }
        static const std::unordered_map<std::string, std::string> kNoSettings;
        const auto& sset = (settingsIt != ini.end()) ? settingsIt->second : kNoSettings;
        auto num = [&](const char* key, double def) {
            auto k = sset.find(key);
            if (k == sset.end()) return def;
            double v = std::atof(k->second.c_str());
            if (v > 3.0) v /= 100.0;  // "110" means 110%
            return v;
        };
        double base = num("fontScale", devBase);
        cfg.titleScale = (float)clampd(base * num("titleScale", 1.0), 0.6, 2.0);
        cfg.chromeScale = (float)clampd(base * num("chromeScale", 1.0), 0.6, 2.0);
        cfg.menuScale = (float)clampd(base * num("menuScale", 1.0), 0.6, 2.0);
        if (getenv("LAUNCHER_DEBUG")) {
            std::fprintf(stderr, "scales: device \"%s\" base=%.2f title=%.2f chrome=%.2f menu=%.2f\n",
                         deviceModel().c_str(), base, (double)cfg.titleScale,
                         (double)cfg.chromeScale, (double)cfg.menuScale);
        }
        // [controller]: raw button indices for pads SDL does not map. Only the
        // keys that are present are changed, the rest keep the defaults.
        auto controllerIt = ini.find("controller");
        if (controllerIt != ini.end()) {
            const auto& c = controllerIt->second;
            auto take = [&](const char* key, int& out) {
                auto k = c.find(key);
                if (k != c.end()) out = clampi(std::atoi(k->second.c_str()), -1, 31);
            };
            take("a", cfg.controller.a);
            take("b", cfg.controller.b);
            take("x", cfg.controller.x);
            take("y", cfg.controller.y);
            take("d", cfg.controller.d);
            take("start", cfg.controller.start);
            take("select", cfg.controller.select);
            take("l1", cfg.controller.l1);
            take("r1", cfg.controller.r1);
            take("l2", cfg.controller.l2);
            take("r2", cfg.controller.r2);
            take("up", cfg.controller.up);
            take("down", cfg.controller.down);
            take("left", cfg.controller.left);
            take("right", cfg.controller.right);
            take("axis_x", cfg.controller.axisX);
            take("axis_y", cfg.controller.axisY);
            take("axis_x_invert", cfg.controller.invertX);
            take("axis_y_invert", cfg.controller.invertY);
        }
        // [status]: force the header read-outs (handy on boards without a
        // battery or Wi-Fi interface, and for testing the widgets).
        auto statusIt = ini.find("status");
        if (statusIt != ini.end()) {
            const auto& s = statusIt->second;
            auto found = s.find("show");
            if (found != s.end()) cfg.statusVisible = std::atoi(found->second.c_str()) != 0;
            found = s.find("battery");
            if (found != s.end()) cfg.statusBattery = clampi(std::atoi(found->second.c_str()), -1, 100);
            found = s.find("wifi");
            if (found != s.end()) cfg.statusWifi = clampi(std::atoi(found->second.c_str()), -1, 1);
            found = s.find("bt");
            if (found != s.end()) cfg.statusBt = clampi(std::atoi(found->second.c_str()), -1, 1);
            found = s.find("wifi_interface");
            if (found != s.end()) cfg.wifiInterface = trim(found->second);
        }
        // [api]: the built-in control API (see src/api.h). Loopback by
        // default; the command line --api* options win over everything here.
        auto apiIt = ini.find("api");
        if (apiIt != ini.end()) {
            const auto& a = apiIt->second;
            auto found = a.find("enabled");
            if (found != a.end()) {
                std::string v = lower(trim(found->second));
                cfg.apiEnabled = !(v == "0" || v == "false" || v == "no" || v == "off");
            }
            found = a.find("port");
            if (found != a.end()) cfg.apiPort = clampi(std::atoi(found->second.c_str()), 0, 65535);
            found = a.find("bind");
            if (found != a.end()) {
                std::string v = trim(found->second);
                if (!v.empty()) cfg.apiBind = v;
            }
        }
        // [video]: preview playback of the focused card's clip.
        auto vidIt = ini.find("video");
        if (vidIt != ini.end()) {
            const auto& v = vidIt->second;
            auto found = v.find("enabled");
            if (found != v.end()) {
                std::string s = lower(trim(found->second));
                cfg.videoEnabled = !(s == "0" || s == "false" || s == "no" || s == "off");
            }
            found = v.find("delay");
            if (found != v.end())
                cfg.videoDelayMs = clampi(std::atoi(found->second.c_str()), 0, 5000);
            found = v.find("fade");
            if (found != v.end())
                cfg.videoFadeMs = clampi(std::atoi(found->second.c_str()), 0, 2000);
            found = v.find("threads");
            if (found != v.end())
                cfg.videoThreads = clampi(std::atoi(found->second.c_str()), 1, 4);
        }
        // [launch]: how a game is started. emulatorlauncher is the knulli
        // configgen front end (the same one ES uses); the daemon it hands the
        // session to is kept warm and can be reached directly.
        auto launchIt = ini.find("launch");
        if (launchIt != ini.end()) {
            const auto& l = launchIt->second;
            auto found = l.find("launcher");
            if (found != l.end()) cfg.launch.launcher = trim(found->second);
            found = l.find("socket");
            if (found != l.end()) cfg.launch.socket = trim(found->second);
            found = l.find("gameinfo");
            if (found != l.end()) cfg.launch.gameinfo = trim(found->second);
            found = l.find("daemon");
            if (found != l.end()) {
                std::string v = lower(trim(found->second));
                cfg.launch.useDaemon = !(v == "0" || v == "false" || v == "no" || v == "off");
            }
            found = l.find("command");
            if (found != l.end()) cfg.launch.command = trim(found->second);
            found = l.find("exec");
            if (found != l.end()) {
                std::string v = lower(trim(found->second));
                cfg.launch.execInPlace = (v == "1" || v == "true" || v == "yes" || v == "on");
            }
            // override = the file RetroArch is started with --appendconfig. Set
            // only where the emulator is RetroArch; without it the [core.*] and
            // [system.*] sections below are ignored.
            found = l.find("override");
            if (found != l.end()) cfg.launch.overrideFile = trim(found->second);
        }

        // [core.<core>] and [system.<system>]: RetroArch factory defaults. Keys
        // are RetroArch setting names, exactly as in retroarch.cfg.
        for (const auto& kv : ini) {
            if (kv.first.size() > 5 && kv.first.compare(0, 5, "core.") == 0)
                cfg.raCoreCfg[kv.first.substr(5)] = kv.second;
            else if (kv.first.size() > 7 && kv.first.compare(0, 7, "system.") == 0)
                cfg.raSystemCfg[kv.first.substr(7)] = kv.second;
        }
    }
    // Resolve relative background dir to an absolute path (mirrors romsDir handling).
    if (!cfg.backgroundDir.empty() && cfg.backgroundDir[0] != '/') {
        cfg.backgroundDir = joinPath(baseDir, cfg.backgroundDir);
    }
}

// Parse the optional [coverflow] section of theme.ini (cover flow motion
// tuning). Never fails: a missing file or section leaves every default. A
// value that is not a number is rejected (logged under LAUNCHER_DEBUG) and
// the default is used; a number outside the safe range is clamped (logged).
static CoverFlowConfig parseCoverflow(const std::string& themePath) {
    CoverFlowConfig c;
    const bool dbg = getenv("LAUNCHER_DEBUG") != nullptr;
    auto ini = parseIni(themePath);
    // A missing section leaves every key at its default; copy the section out
    // so the reads below and the effective-value log run unconditionally.
    std::unordered_map<std::string, std::string> kv;
    auto sec = ini.find("coverflow");
    if (sec != ini.end()) kv = sec->second;

    auto trim = [](std::string s) {
        size_t b = s.find_first_not_of(" \t"), e = s.find_last_not_of(" \t");
        return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
    };
    // Strict float read: the whole value must be a finite number; trailing
    // junk ("60deg") is rejected, not truncated.
    auto readF = [&](const char* key, float def, float lo, float hi, float& out) {
        auto it = kv.find(key);
        if (it == kv.end()) { out = def; return; }
        std::string t = trim(it->second);
        char* end = nullptr;
        float v = (float)std::strtod(t.c_str(), &end);
        if (t.empty() || end == t.c_str() || *end != '\0' || !std::isfinite(v)) {
            if (dbg) std::fprintf(stderr, "coverflow cfg: %s=\"%s\" rejected, using default %g\n",
                                  key, t.c_str(), (double)def);
            out = def;
            return;
        }
        if (v < lo || v > hi) {
            if (dbg) std::fprintf(stderr, "coverflow cfg: %s=%g out of range [%g, %g], clamped\n",
                                  key, (double)v, (double)lo, (double)hi);
            v = std::clamp(v, lo, hi);
        }
        out = v;
    };
    auto readI = [&](const char* key, int def, int lo, int hi, int& out) {
        float v = (float)def;
        readF(key, (float)def, (float)lo, (float)hi, v);
        out = (int)std::lround(v);
    };

    readF("rotation", c.rotation, 0.0f, 85.0f, c.rotation);
    readF("turnSpan", c.turnSpan, 0.1f, 1.0f, c.turnSpan);
    readF("centerGap", c.centerGap, 0.2f, 2.0f, c.centerGap);
    readF("recede", c.recede, 0.0f, 2000.0f, c.recede);
    readI("perspective", c.perspective, 300, 20000, c.perspective);
    readI("sideBrightness", c.sideBrightness, 0, 255, c.sideBrightness);
    readF("speed", c.speed, 1.0f, 30.0f, c.speed);
    readF("reflection", c.reflection, 0.0f, 1.0f, c.reflection);
    auto it = kv.find("carouselDirection");
    if (it != kv.end()) {
        std::string s = trim(it->second);
        for (auto& ch : s) ch = (char)std::tolower((unsigned char)ch);
        if (s == "up-right")      c.carouselUpRight = true;
        else if (s == "up-left")  c.carouselUpRight = false;
        else if (dbg) std::fprintf(stderr, "coverflow cfg: carouselDirection=\"%s\" rejected, "
                                 "using default up-right\n", s.c_str());
    }
    if (dbg) {
        std::fprintf(stderr, "coverflow cfg: rotation=%.0f turnSpan=%.2f centerGap=%.2f recede=%.0f "
                     "persp=%d sideBright=%d speed=%.1f refl=%.2f dir=%s\n",
                     c.rotation, c.turnSpan, c.centerGap, c.recede, c.perspective,
                     c.sideBrightness, c.speed, c.reflection,
                     c.carouselUpRight ? "up-right" : "up-left");
    }
    return c;
}

static void parseTheme(const std::string& baseDir, AppConfig& cfg) {
    std::string themePath = joinPath(baseDir, cfg.themeFile);
    if (fileExists(themePath)) {
        cfg.themeLayout = parseThemeLayout(themePath);
        cfg.systemThemeLayouts = parseSystemThemeLayouts(themePath, cfg.systems, cfg.themeLayout);
        cfg.cflow = parseCoverflow(themePath);
    }
}


struct InputFrame {
    float dx = 0, dy = 0;  // direction, -1..1
    bool select = false;   // "A" / confirm (edge-triggered)
    bool back = false;     // "B" / up-level (edge-triggered)
    bool home = false;     // go to first (edge-triggered)
    bool end_ = false;     // go to last (edge-triggered)
    bool gridToggle = false; // quick view cycle with X (edge-triggered)
    bool viewMenu = false;   // open/close the right-hand View panel (Select)
    bool menu = false;     // open/close the menu (edge-triggered)
    bool pageLeft = false; // L1 / previous page
    bool pageRight = false; // R1 / next page
    bool volUp = false;    // select + d-pad up: mixer level up (edge-triggered)
    bool volDown = false;  // select + d-pad down: mixer level down
    bool briUp = false;    // select + d-pad right: backlight up
    bool briDown = false;  // select + d-pad left: backlight down
    bool fav = false;      // select + D: mark the title under the cursor as a favourite

    bool any() const {
        return dx != 0 || dy != 0 || select || back || home || end_ || gridToggle ||
               viewMenu || menu || pageLeft || pageRight || volUp || volDown ||
               briUp || briDown || fav;
    }
};

static float deadzone(float v, float dz) { return std::fabs(v) < dz ? 0.0f : v; }

// One trigger on first press, then a repeat every repeatDelay while held.
// Shared by keyboard and gamepad so taps never fire per-frame.
static bool edgeOrRepeat(bool held, bool& wasPressed, double& holdTime, double dt, double repeatDelay) {
    if (held && !wasPressed) {
        wasPressed = true;
        holdTime = 0;
        return true;
    }
    if (held) {
        holdTime += dt;
        if (holdTime > repeatDelay) {
            holdTime = 0;
            return true;
        }
        return false;
    }
    wasPressed = false;
    holdTime = 0;
    return false;
}

// Track which keyboard axes were just pressed (edge-triggered), not held (frame-rate dependent)
enum class KeyAxis { Up, Down, Left, Right, Count };
static bool axisPressed[(int)KeyAxis::Count] = {false, false, false, false};
static double axisHoldTime[(int)KeyAxis::Count] = {0, 0, 0, 0};

// Track hold time for repeat-triggered buttons (select, back, home, end_)
enum class RepeatBtn { Select, Back, Home, End, Count };
static bool btnHeld[(int)RepeatBtn::Count] = {false, false, false, false};
static double btnHoldTime[(int)RepeatBtn::Count] = {0, 0, 0, 0};

// Track grid toggle key (G key) and the view panel key (V key)
static bool gridGPressed = false;
static double gridGHoldTime = 0;
static bool viewVPressed = false;
static double viewVHoldTime = 0;
static bool favPressed = false;
static double favHoldTime = 0;

static InputFrame readKeyboard(double dt) {
    InputFrame in;
    const Uint8* state = SDL_GetKeyboardState(NULL);
    auto pressed = [&](SDL_Keycode primary, SDL_Keycode alternate = SDL_SCANCODE_UNKNOWN) {
        SDL_Scancode sa = SDL_GetScancodeFromKey(primary);
        SDL_Scancode sb = (alternate != SDL_SCANCODE_UNKNOWN) ? SDL_GetScancodeFromKey(alternate) : SDL_SCANCODE_UNKNOWN;
        bool currently = (sa != SDL_SCANCODE_UNKNOWN && state[sa]) ||
                         (sb != SDL_SCANCODE_UNKNOWN && state[sb]);
        return currently;
    };

    // Axis inputs: edge-triggered on first press, then repeat with delay
    bool curUp = pressed(SDLK_UP, SDLK_w);
    bool curDown = pressed(SDLK_DOWN, SDLK_s);
    bool curLeft = pressed(SDLK_LEFT, SDLK_a);
    bool curRight = pressed(SDLK_RIGHT, SDLK_d);

    if (curUp && !axisPressed[(int)KeyAxis::Up]) {
        in.dy -= 1.0f;
        axisPressed[(int)KeyAxis::Up] = true;
        axisHoldTime[(int)KeyAxis::Up] = 0;
    } else if (curUp && axisPressed[(int)KeyAxis::Up]) {
        axisHoldTime[(int)KeyAxis::Up] += dt;
        if (axisHoldTime[(int)KeyAxis::Up] > 0.18) {
            in.dy -= 1.0f;
            axisHoldTime[(int)KeyAxis::Up] = 0;
        }
    }

    if (curDown && !axisPressed[(int)KeyAxis::Down]) {
        in.dy += 1.0f;
        axisPressed[(int)KeyAxis::Down] = true;
        axisHoldTime[(int)KeyAxis::Down] = 0;
    } else if (curDown && axisPressed[(int)KeyAxis::Down]) {
        axisHoldTime[(int)KeyAxis::Down] += dt;
        if (axisHoldTime[(int)KeyAxis::Down] > 0.18) {
            in.dy += 1.0f;
            axisHoldTime[(int)KeyAxis::Down] = 0;
        }
    }

    if (curLeft && !axisPressed[(int)KeyAxis::Left]) {
        in.dx -= 1.0f;
        axisPressed[(int)KeyAxis::Left] = true;
        axisHoldTime[(int)KeyAxis::Left] = 0;
    } else if (curLeft && axisPressed[(int)KeyAxis::Left]) {
        axisHoldTime[(int)KeyAxis::Left] += dt;
        if (axisHoldTime[(int)KeyAxis::Left] > 0.18) {
            in.dx -= 1.0f;
            axisHoldTime[(int)KeyAxis::Left] = 0;
        }
    }

    if (curRight && !axisPressed[(int)KeyAxis::Right]) {
        in.dx += 1.0f;
        axisPressed[(int)KeyAxis::Right] = true;
        axisHoldTime[(int)KeyAxis::Right] = 0;
    } else if (curRight && axisPressed[(int)KeyAxis::Right]) {
        axisHoldTime[(int)KeyAxis::Right] += dt;
        if (axisHoldTime[(int)KeyAxis::Right] > 0.18) {
            in.dx += 1.0f;
            axisHoldTime[(int)KeyAxis::Right] = 0;
        }
    }

    // Reset axis flags when axes are released (allow re-trigger)
    if (!curUp) axisPressed[(int)KeyAxis::Up] = false;
    if (!curDown) axisPressed[(int)KeyAxis::Down] = false;
    if (!curLeft) axisPressed[(int)KeyAxis::Left] = false;
    if (!curRight) axisPressed[(int)KeyAxis::Right] = false;

    return in;
}

static void processKeydown(SDL_Keycode sym, InputFrame& in, double dt) {
    switch (sym) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
    case SDLK_SPACE:
    case SDLK_z: {
        int idx = (int)RepeatBtn::Select;
        if (!btnHeld[idx]) {
            in.select = true;
            btnHeld[idx] = true;
            btnHoldTime[idx] = 0;
        } else {
            btnHoldTime[idx] += dt;
            if (btnHoldTime[idx] > 0.18) {
                in.select = true;
                btnHoldTime[idx] = 0;
            }
        }
        break;
    }
    case SDLK_ESCAPE:
    case SDLK_BACKSPACE:
    case SDLK_x: {
        int idx = (int)RepeatBtn::Back;
        if (!btnHeld[idx]) {
            in.back = true;
            btnHeld[idx] = true;
            btnHoldTime[idx] = 0;
        } else {
            btnHoldTime[idx] += dt;
            if (btnHoldTime[idx] > 0.18) {
                in.back = true;
                btnHoldTime[idx] = 0;
            }
        }
        break;
    }
    case SDLK_HOME: {
        int idx = (int)RepeatBtn::Home;
        if (!btnHeld[idx]) {
            in.home = true;
            btnHeld[idx] = true;
            btnHoldTime[idx] = 0;
        } else {
            btnHoldTime[idx] += dt;
            if (btnHoldTime[idx] > 0.18) {
                in.home = true;
                btnHoldTime[idx] = 0;
            }
        }
        break;
    }
    case SDLK_END: {
        int idx = (int)RepeatBtn::End;
        if (!btnHeld[idx]) {
            in.end_ = true;
            btnHeld[idx] = true;
            btnHoldTime[idx] = 0;
        } else {
            btnHoldTime[idx] += dt;
            if (btnHoldTime[idx] > 0.18) {
                in.end_ = true;
                btnHoldTime[idx] = 0;
            }
        }
        break;
    }
    case SDLK_g: {
        if (!gridGPressed) {
            in.gridToggle = true;
            gridGPressed = true;
            gridGHoldTime = 0;
        } else {
            gridGHoldTime += dt;
            if (gridGHoldTime > 0.18) {
                in.gridToggle = true;
                gridGHoldTime = 0;
            }
        }
        break;
    }
    case SDLK_v: {
        if (!viewVPressed) {
            in.viewMenu = true;
            viewVPressed = true;
            viewVHoldTime = 0;
        } else {
            viewVHoldTime += dt;
            if (viewVHoldTime > 0.18) {
                in.viewMenu = true;
                viewVHoldTime = 0;
            }
        }
        break;
    }
    case SDLK_f: {
        // Keyboard stand-in for SELECT + D, so the favourites filter can be
        // exercised without a hand on the pad.
        if (!favPressed) {
            in.fav = true;
            favPressed = true;
            favHoldTime = 0;
        } else {
            favHoldTime += dt;
            if (favHoldTime > 0.18) {
                in.fav = true;
                favHoldTime = 0;
            }
        }
        break;
    }
    }
}

// ------------------------------------------------------------- controller mapping
// knulli's emulatorlauncher / configgen already publishes the layout of every
// pad attached to the device: generic SDL ports get SDL_GAMECONTROLLERCONFIG in
// their environment and a /tmp/gamecontrollerdb.txt database. Take that mapping
// before SDL opens the pads so the launcher sees the same buttons the rest of
// the system does.
static void applyKnulliControllerConfig() {
    const char* cfg = getenv("SDL_GAMECONTROLLERCONFIG");
    if (cfg && *cfg) SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG, cfg);
    const char* file = getenv("SDL_GAMECONTROLLERCONFIG_FILE");
    if (file && *file) {
        SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG_FILE, file);
    } else if (fileExists("/tmp/gamecontrollerdb.txt")) {
        SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG_FILE, "/tmp/gamecontrollerdb.txt");
    }
}

// ---------------------------------------------------------------------------
// knulli / EmulationStation controller database (es_input.cfg).
//
// /userdata/system/configs/emulationstation/es_input.cfg holds the user's
// remaps, /usr/share/emulationstation/es_input.cfg the database shipped with
// the image: hundreds of <inputConfig type="joystick" deviceName="...">
// blocks giving the SDL button/axis indices EmulationStation uses for that
// pad. When the connected pad's name matches an entry, those indices win
// over the built-in per-device defaults - new handhelds are then supported
// without a launcher change. config.ini [controller] still overrides
// everything. Matching is by device name (exact first, else the longest
// substring in either direction); GUIDs are not unique enough to key on (the
// TrimUI Brick and Brick Pro share one and differ by one index).
// ---------------------------------------------------------------------------
static std::string xmlAttr(const std::string& line, const std::string& attr) {
    size_t p = line.find(attr + "=\"");
    if (p == std::string::npos) return "";
    p += attr.size() + 2;
    size_t q = line.find('"', p);
    if (q == std::string::npos) return "";
    return line.substr(p, q - p);
}

// Parse one es_input.cfg file; fill m from the block matching `name`.
// Returns true when a block matched (fields it does not define keep their
// previous value).
static bool esInputParseFile(const std::string& path, const std::string& name,
                             ControllerMap& m) {
    if (name.empty()) return false;
    std::ifstream f(path);
    if (!f) return false;
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(f, line)) lines.push_back(line);

    // Best-matching <inputConfig type="joystick"> block: exact name beats a
    // substring match; among equal scores the longest deviceName wins.
    int bestScore = 0, bestLen = -1, bestStart = -1, bestEnd = -1;
    for (size_t i = 0; i < lines.size(); i++) {
        if (lines[i].find("<inputConfig") == std::string::npos) continue;
        if (lines[i].find("type=\"joystick\"") == std::string::npos) continue;
        std::string dev = xmlAttr(lines[i], "deviceName");
        if (dev.empty()) continue;
        int score = 0;
        if (dev == name) score = 2;
        else if (dev.find(name) != std::string::npos ||
                 name.find(dev) != std::string::npos) score = 1;
        if (score == 0) continue;
        if (score > bestScore || (score == bestScore && (int)dev.size() > bestLen)) {
            size_t j = i;
            for (; j < lines.size(); j++)
                if (lines[j].find("</inputConfig>") != std::string::npos) break;
            bestScore = score;
            bestLen = (int)dev.size();
            bestStart = (int)i;
            bestEnd = (j < lines.size()) ? (int)j : (int)lines.size();
        }
    }
    if (bestStart < 0) return false;

    int pageup = -1, pagedown = -1;
    for (size_t i = bestStart + 1; i < (size_t)bestEnd; i++) {
        if (lines[i].find("<input ") == std::string::npos) continue;
        std::string in = xmlAttr(lines[i], "name");
        std::string type = xmlAttr(lines[i], "type");
        int id = atoi(xmlAttr(lines[i], "id").c_str());
        if (id < 0 || type.empty()) continue;
        if (type == "button") {
            if (in == "a") m.a = id;
            else if (in == "b") m.b = id;
            else if (in == "x") m.x = id;
            else if (in == "y") m.y = id;
            else if (in == "d") m.d = id;
            else if (in == "start") m.start = id;
            else if (in == "select") m.select = id;
            else if (in == "l1") m.l1 = id;
            else if (in == "r1") m.r1 = id;
            else if (in == "l2") m.l2 = id;
            else if (in == "r2") m.r2 = id;
            else if (in == "up") m.up = id;
            else if (in == "down") m.down = id;
            else if (in == "left") m.left = id;
            else if (in == "right") m.right = id;
            else if (in == "pageup") pageup = id;
            else if (in == "pagedown") pagedown = id;
            // hotkey/l3/r3: nothing in the launcher maps them.
        } else if (type == "axis") {
            if (in == "joystick1left") m.axisX = id;
            else if (in == "joystick1up") m.axisY = id;
        }
    }
    // Some handhelds (the TrimUI family) name the shoulder buttons
    // pageup/pagedown; they are the L/R buttons as far as the launcher
    // cares. An explicit l1/r1 in the same block wins.
    if (m.l1 < 0 && pageup >= 0) m.l1 = pageup;
    if (m.r1 < 0 && pagedown >= 0) m.r1 = pagedown;
    return true;
}

static void applyEsInputMap(ControllerMap& m, const std::string& name) {
    const char* paths[] = {
        "/userdata/system/configs/emulationstation/es_input.cfg",
        "/usr/share/emulationstation/es_input.cfg",
    };
    for (const char* p : paths) {
        if (esInputParseFile(p, name, m)) {
            if (getenv("LAUNCHER_DEBUG"))
                std::fprintf(stderr, "es_input: %s matched \"%s\"\n", p,
                             name.c_str());
            return;
        }
    }
}

// Built-in layouts for pads es_input.cfg does not cover (or is not present).
// config.ini [controller] wins over everything, the ES database over these.
static ControllerMap resolveControllerMap(const std::string& name, const ControllerMap& over,
                                         const std::string& guid = "") {
    ControllerMap m;
    if (name.find("ps5000") != std::string::npos) {
        m.a = 3;  m.b = 8;  m.x = 1;  m.y = 6;
        m.start = 2; m.select = 9;
        m.l1 = 4;  m.r1 = 0;
        m.l2 = 5;  m.r2 = 7;
        m.up = 10; m.down = 13; m.left = 11; m.right = 12;
        m.axisX = 0; m.axisY = 1;
    } else if (name.find("GPIO Controller 2") != std::string::npos) {
        m.a = 0; m.b = 1; m.x = 2; m.y = 3;
        m.start = 7; m.select = 6;
        m.l1 = 4; m.r1 = 5;
        m.axisX = 0; m.axisY = 1;
    } else if (name.find("GPIO Controller") != std::string::npos) {
        m.a = 1; m.b = 0; m.x = 2; m.y = 3;
        m.start = 7; m.select = 6;
        m.l1 = 4; m.r1 = 5;
        m.axisX = 0; m.axisY = 1;
    } else if (name.find("TRIMUI Brick Pro Controller") != std::string::npos) {
        // TrimUI Brick Pro onboard pad (trimui_inputd virtual gamepad): the
        // face buttons are not in SDL's order (physical A is evdev BTN_B) and
        // select/start sit behind the shoulders. Same GUID as the plain Brick
        // but every index is shifted by one (the Pro has an analog stick), so
        // match on the name. These are knulli's es_input.cfg indices; the dpad
        // is hat 0.
        m.a = 6;  m.b = 5;  m.x = 7;  m.y = 8;
        m.select = 13; m.start = 14;
        m.l1 = 9;  m.r1 = 10;
        m.l2 = 11; m.r2 = 12;
        m.axisX = 0; m.axisY = 1;
    } else if (name.find("TRIMUI Brick Controller") != std::string::npos) {
        // TrimUI Brick onboard pad: same layout as the Pro one index lower
        // (knulli's es_input.cfg indices; dpad is hat 0).
        m.a = 5;  m.b = 4;  m.x = 6;  m.y = 7;
        m.select = 12; m.start = 13;
        m.l1 = 8;  m.r1 = 9;
        m.l2 = 10; m.r2 = 11;
        m.axisX = 0; m.axisY = 1;
    } else if (name.find("Anbernic") != std::string::npos ||
               guid == "19000000010000000100000000010000") {
        // Anbernic onboard pads (RG35XX / RG40XX family): the d-pad is hat 0 and
        // the face buttons are not in SDL's order. These are the indices knulli's
        // es_input.cfg uses for them.
        m.a = 3;  m.b = 2;  m.x = 4;  m.y = 5;
        m.select = 10; m.start = 11;
        m.l1 = 6;  m.r1 = 7;
        m.l2 = 8;  m.r2 = 9;
        m.axisX = 0; m.axisY = 1;
    } else if (name.find("atc260x") != std::string::npos ||
               name.find("adckeypad") != std::string::npos ||
               guid == "1900d355617463323630782d61646300") {
        // NGM / ATM7013 arcade pad: six buttons, no hat. SDL numbers them
        // C A D B SELECT START; axis 0 is vertical with up positive and axis 1
        // horizontal with left positive, the opposite of SDL's convention.
        m.a = 1; m.b = 3; m.x = 0; m.y = 2;
        m.d = 2;   // the D button is the one SELECT + D marks a favourite with
        m.select = 4; m.start = 5;
        m.axisX = 1; m.axisY = 0;
        m.invertX = 1; m.invertY = 1;
    } else {
        m.a = 0; m.b = 1; m.x = 2; m.y = 3;
        m.start = 9; m.select = 8;
        m.l1 = 4; m.r1 = 5; m.l2 = 6; m.r2 = 7;
        m.axisX = 0; m.axisY = 1;
    }
    // The ES/knulli controller database wins over the built-in defaults
    // above; config.ini [controller] (below) wins over that.
    applyEsInputMap(m, name);
    auto pick = [&](int v, int& out) { if (v >= 0) out = v; };
    pick(over.a, m.a);
    pick(over.b, m.b);
    pick(over.x, m.x);
    pick(over.y, m.y);
    pick(over.d, m.d);
    pick(over.start, m.start);
    pick(over.select, m.select);
    pick(over.l1, m.l1);
    pick(over.r1, m.r1);
    pick(over.l2, m.l2);
    pick(over.r2, m.r2);
    pick(over.up, m.up);
    pick(over.down, m.down);
    pick(over.left, m.left);
    pick(over.right, m.right);
    pick(over.axisX, m.axisX);
    pick(over.axisY, m.axisY);
    pick(over.invertX, m.invertX);
    pick(over.invertY, m.invertY);
    return m;
}

struct GamepadState {
    SDL_GameController* pad = nullptr;
    SDL_Joystick* js = nullptr;
    ControllerMap map;
    std::string name;
    int index = -1;             // SDL joystick index, what configgen calls player 1
    std::string guid;           // SDL device GUID, the key of es_input.cfg
    std::string devicePath;     // /dev/input/eventN of the pad
    int buttons = 0, hats = 0, axes = 0;
    bool raw = false;   // SDL has no mapping for this device

    void close() {
        if (pad) { SDL_GameControllerClose(pad); pad = nullptr; }
        if (js) { SDL_JoystickClose(js); js = nullptr; }
        raw = false;
        map = ControllerMap();
        index = -1;
        guid.clear();
        devicePath.clear();
        buttons = hats = axes = 0;
    }
};

// Everything configgen needs to know about the pad the launcher is holding.
static PadInfo padInfo(const GamepadState& gp) {
    PadInfo p;
    p.index = gp.index;
    p.guid = gp.guid;
    p.name = gp.name;
    p.devicePath = gp.devicePath;
    p.buttons = gp.buttons;
    p.hats = gp.hats;
    p.axes = gp.axes;
    return p;
}

static void adoptGamepad(GamepadState& gp, int index, const AppConfig& cfg) {
    SDL_Joystick* js = SDL_JoystickOpen(index);
    if (!js) return;
    gp.js = js;
    gp.index = index;
    gp.name = SDL_JoystickName(js) ? SDL_JoystickName(js) : "";
    char guid[33] = {0};
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(js), guid, sizeof guid);
    gp.guid = guid;
    gp.buttons = SDL_JoystickNumButtons(js);
    gp.hats = SDL_JoystickNumHats(js);
    gp.axes = SDL_JoystickNumAxes(js);
    gp.devicePath = findInputDevicePath(gp.name);
    if (SDL_IsGameController(index)) {
        gp.pad = SDL_GameControllerOpen(index);   // shares the joystick handle above
        gp.raw = false;
    } else {
        gp.raw = true;
        gp.map = resolveControllerMap(gp.name, cfg.controller, gp.guid);
    }
    std::printf("gamepad: %s (%s) buttons=%d hats=%d axes=%d guid=%s%s\n",
                gp.name.c_str(), gp.raw ? "raw" : "mapped", gp.buttons, gp.hats, gp.axes,
                gp.guid.c_str(), gp.devicePath.empty() ? "" : (" at " + gp.devicePath).c_str());
    if (gp.raw && getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "  raw layout: a=%d b=%d x=%d y=%d select=%d start=%d "
                             "l1=%d r1=%d l2=%d r2=%d hat=%d axes %d/%d\n",
                     gp.map.a, gp.map.b, gp.map.x, gp.map.y, gp.map.select, gp.map.start,
                     gp.map.l1, gp.map.r1, gp.map.l2, gp.map.r2, gp.hats, gp.map.axisX, gp.map.axisY);
}

static void adoptFirstGamepad(GamepadState& gp, const AppConfig& cfg) {
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        adoptGamepad(gp, i, cfg);
        if (gp.js) break;
    }
}

// LAUNCHER_DEBUG=1: dump what SDL sees so controller mappings can be checked
// against the device's actual button/axis layout.
static void debugInputDevices() {
    if (!getenv("LAUNCHER_DEBUG")) return;
    int n = SDL_NumJoysticks();
    std::fprintf(stderr, "joysticks: %d\n", n);
    for (int i = 0; i < n; ++i) {
        SDL_Joystick* js = SDL_JoystickOpen(i);
        if (!js) {
            std::fprintf(stderr, "  [%d] %s (could not open)\n", i,
                         SDL_JoystickNameForIndex(i) ? SDL_JoystickNameForIndex(i) : "?");
            continue;
        }
        std::fprintf(stderr, "  [%d] %s controller=%d axes=%d buttons=%d hats=%d\n", i,
                     SDL_JoystickName(js), SDL_IsGameController(i),
                     SDL_JoystickNumAxes(js), SDL_JoystickNumButtons(js), SDL_JoystickNumHats(js));
        SDL_JoystickClose(js);
    }
}

// =================================================================== sound mixer
//
// The board has no ALSA and /dev/sound answers every SNDCTL_* ioctl with EINVAL,
// so the output level cannot be set by the kernel: it is applied by the gain
// stage in the RetroArch OSS driver (src/RetroArch-1.22.2/audio/drivers/oss.c).
// The launcher owns the mixer state and mirrors it three ways:
//   - cfg.volume / cfg.volumeMuted, which the Settings -> Sound card edits
//   - volume.ini in the app directory, re-read by the driver while a game runs
//   - NGM_VOLUME / NGM_VOLUME_FILE in the environment, so a session starts at
//     the right level before the file is even polled
// That is what makes select + d-pad up/down work during a game: the pad listener
// started around launchGame() writes volume.ini and the driver notices it within
// a frame or two.

static std::atomic<int> gVolume{100};
static std::atomic<bool> gVolumeMuted{false};
// Last non-zero level the launcher ever applied or adopted - the boot-time
// safety net. A wedged sink reads 0% and sync adopts it honestly into
// "volume" (the menu must show what the hardware shows), but that 0 must
// never become the next boot's level: it boots into silence, and the
// music-start snap that follows a 0 level turned it into a full-volume
// blast instead (boots G and I, 2026-12-11). Only a move to a non-zero
// level updates it, so a wedged boot cannot clobber it; volume.ini carries
// it across reboots as "lastvol".
static std::atomic<int> gLastVol{0};
// Background-music toggle, mirrored into volume.ini next to the level (the
// music section further down owns the player itself).
static std::atomic<int> gMusicOn{1};

static std::string volumePath(const AppConfig& cfg) {
    return joinPath(cfg.baseDir, "volume.ini");
}

// .new + rename like resume.ini: exFAT has no atomic replace, and a half-written
// file would read as "no volume line" and leave the driver at unity.
static void writeVolumeFile(const AppConfig& cfg) {
    std::string path = volumePath(cfg);
    std::string tmp = path + ".new";
    std::ofstream f(tmp);
    if (!f) return;
    f << "# Global output level and music toggle, written by the launcher:\n"
      << "# Settings -> Sound, or select + d-pad up/down / the MUSIC row. The\n"
      << "# RetroArch OSS driver re-reads volume while a game is running.\n";
    f << "[settings]\n";
    f << "volume = " << gVolume.load() << "\n";
    f << "mute = " << (gVolumeMuted.load() ? 1 : 0) << "\n";
    f << "music = " << gMusicOn.load() << "\n";
    f << "lastvol = " << gLastVol.load() << "\n";
    f.flush();
    f.close();
    if (rename(tmp.c_str(), path.c_str()) != 0) remove(tmp.c_str());
}

// Audio diagnostics trace: LAUNCHER_AUDIO_TRACE turns on exactly the
// music/volume/gate debug lines without the full LAUNCHER_DEBUG firehose
// (the per-frame coverflow dump), so a boot can be traced for the volume
// settle race without flooding the log.
static bool audioTrace() {
    return getenv("LAUNCHER_DEBUG") != nullptr || getenv("LAUNCHER_AUDIO_TRACE") != nullptr;
}

// knulli's audio tool; LAUNCHER_VOL_TOOL overrides the path (testing on
// machines without the knulli stack). LAUNCHER_VOL_SETTINGS_GET overrides
// where the saved level is read from (the music gate uses it).
static std::string volumeTool() {
    const char* e = getenv("LAUNCHER_VOL_TOOL");
    return (e && *e) ? std::string(e) : std::string("/usr/bin/knulli-audio");
}
static bool volumeToolAvailable() {
    return access(volumeTool().c_str(), X_OK) == 0;
}
static std::string volumeSettingsGet() {
    const char* e = getenv("LAUNCHER_VOL_SETTINGS_GET");
    return (e && *e) ? std::string(e) : std::string("/usr/bin/knulli-settings-get-master");
}

// One tracked job at a time, same model as the brightness job: applying the
// volume is a couple of pactl calls and dragging the dial fires several per
// second; an intent that lands while the slot is busy waits in gVolPending
// and goes out when the job is reaped - the latest intent wins. The child's
// output goes nowhere: a failed pactl must not take the launcher down.
struct VolumeJob {
    pid_t pid = -1;
    std::string cmds;
};
static VolumeJob gVolJob;
static std::string gVolPending;

static void volumeFork(const std::string& cmds) {
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        int null = open("/dev/null", O_WRONLY);
        if (null >= 0) { dup2(null, 1); dup2(null, 2); }
        execl("/bin/sh", "sh", "-c", cmds.c_str(), (char*)nullptr);
        _exit(127);
    }
    gVolJob.pid = pid;
    gVolJob.cmds = cmds;
}

static void setVolume(AppConfig& cfg, int volume, bool mute) {
    volume = clampi(volume, 0, 100);
    gVolume = volume;
    gVolumeMuted = mute;
    cfg.volume = volume;
    cfg.volumeMuted = mute;
    if (volume > 0) gLastVol = volume;   // safety net: only non-zero levels count
    writeVolumeFile(cfg);
    char env[16];
    std::snprintf(env, sizeof(env), "%d", mute ? 0 : volume);
    setenv("NGM_VOLUME", env, 1);
    setenv("NGM_VOLUME_FILE", volumePath(cfg).c_str(), 1);
    // On knulli boards the sink IS the volume: push the level (and the mute
    // state) through knulli-audio - the same entry point S27/S31 use - and
    // remember the level in knulli.conf's audio.volume so the boot service
    // and ES see the same number the launcher showed. The unmute after a
    // level change is a no-op when the sink is already unmuted, and the d-pad
    // un-mutes in the UI, so a level change always un-mutes too. Without the
    // tool (dev machines, boards outside knulli) NGM_VOLUME above is the
    // whole story - nothing else to apply.
    if (volumeToolAvailable()) {
        std::string tool = "'" + volumeTool() + "'";
        std::string cmds = mute
            ? tool + " setSystemVolume mute"
            : tool + " setSystemVolume " + std::to_string(volume) +
              "; " + tool + " setSystemVolume unmute"
              "; '/usr/bin/knulli-settings-set' audio.volume " + std::to_string(volume);
        if (gVolJob.pid > 0) gVolPending = cmds;   // latest intent wins
        else volumeFork(cmds);
    }
    if (audioTrace())
        std::fprintf(stderr, "volume: %d%%%s%s\n", volume, mute ? " muted" : "",
                     volumeToolAvailable() ? " via knulli-audio" : "");
}

// config.ini seeds the level, volume.ini from an earlier session wins.
// A 0 in volume.ini is never trusted at boot: a wedged sink reads 0% and the
// sync adopts it into the file (boots F and H, 2026-12-11), and booting from
// 0 means silence - or, with the music-start snap, a blast. The fallback
// chain is lastvol (the last non-zero level, see gLastVol) and then knulli.conf
// (which the launcher itself wrote at its last boot via setVolume - sync
// adoption never touches it, so it survives a wedged session that zeroed
// volume.ini; S27's shutdown write-back never runs, rc0.d/rc6.d are empty).
static int readSavedVolume() {
    std::string get = "'" + volumeSettingsGet() + "' audio.volume 2>/dev/null";
    FILE* p = popen(get.c_str(), "r");
    if (!p) return 0;
    int v = 0;
    if (std::fscanf(p, "%d", &v) != 1) v = 0;
    pclose(p);
    return (v >= 0 && v <= 100) ? v : 0;
}

static void initVolume(AppConfig& cfg) {
    auto ini = parseIni(volumePath(cfg));
    auto it = ini.find("settings");
    if (it != ini.end()) {
        if (it->second.count("volume"))
            cfg.volume = clampi(std::atoi(trim(it->second.at("volume")).c_str()), 0, 100);
        if (it->second.count("mute")) {
            std::string v = lower(trim(it->second.at("mute")));
            cfg.volumeMuted = (v == "1" || v == "true" || v == "yes" || v == "on");
        }
        if (it->second.count("lastvol"))
            gLastVol = clampi(std::atoi(trim(it->second.at("lastvol")).c_str()), 0, 100);
        if (cfg.volume == 0) {
            if (gLastVol > 0) cfg.volume = gLastVol;
            else cfg.volume = readSavedVolume();
        }
    }
    setVolume(cfg, cfg.volume, cfg.volumeMuted);
}

// =================================================================== music
// Background music: the knulli track collection (/usr/share/knulli/music)
// played through SDL2_mixer. The player lives here, next to the volume and
// brightness levels: the SOUND card holds the MUSIC toggle, the main loop
// keeps cfg in step with it, and volume.ini remembers the choice across
// sessions the same way it does volume/mute. While a game runs the launcher
// blocks in launchGame(), so the music is halted around it - the emulator
// owns the audio then.
static MusicPlayer gMusic;
static VideoPreview gVideo;

static void setMusicEnabled(AppConfig& cfg, bool on) {
    gMusicOn = on ? 1 : 0;
    cfg.musicEnabled = on ? 1 : 0;
    writeVolumeFile(cfg);
    gMusic.setEnabled(on);
    if (audioTrace())
        std::fprintf(stderr, "music: %s\n", on ? "on" : "off");
}

// The boot music gate. Knulli's wireplumber config resets the sink volume
// late in boot - that is why S31emulationstation re-applies the saved volume
// after ES is ready - so with ES off the sink can still sit at its default
// (top) when the launcher starts: music at full blast, then a drop when the
// real value lands. The gate holds the first track until the sink reads the
// saved audio.volume AND keeps reading it for a moment (3 reads = 1.5 s),
// i.e. until the level is known to stay; on success it re-applies the saved
// level once more so the track starts on a freshly-set sink. It runs as one
// background job (pactl calls must not stall the frame loop) writing its
// verdict to a per-run file the frame loop polls; on timeout the launcher
// simply stays silent - never a failed start.
struct MusicGate {
    int state = 0;          // 0 = off, 1 = waiting, 2 = done
    pid_t pid = -1;
    std::string file;
    double acc = 0.0;       // throttle for the result poll
};
static MusicGate gGate;
static bool gMusicGateWanted = false;

static void startMusicGate() {
    std::string file = "/tmp/launcher_music_gate_" + std::to_string((long)getpid()) + ".txt";
    unlink(file.c_str());
    std::string tool = "'" + volumeTool() + "'";
    std::string settingsGet = "'" + volumeSettingsGet() + "'";
    std::string cmd =
        "i=0; stable=0; "
        "while [ $i -lt 60 ]; do "
        "saved=$(" + settingsGet + " audio.volume 2>/dev/null); "
        "case \"$saved\" in ''|*[!0-9]*) saved=80 ;; esac; "
        // A reading taken while pipewire's auto_null fallback is the default
        // sink says nothing about the speaker - but only block when a real
        // sink exists beside it (the boot transition, where the fallback is
        // still default before the speaker node takes over). A machine whose
        // ONLY sink is auto_null (headless dev box) accepts its readings, and
        // without pactl at all only the volume comparison runs.
        "ready=1; "
        "if command -v pactl >/dev/null 2>&1; then "
        "ds=$(pactl info 2>/dev/null | sed -n 's/^Default Sink: //p'); "
        "case \"$ds\" in auto_null*) "
        "real=$(pactl list short sinks 2>/dev/null | grep -v auto_null | head -1); "
        "[ -n \"$real\" ] && ready=0 ;; esac; "
        "fi; "
        "cur=$(" + tool + " getSystemVolume 2>/dev/null); "
        "if [ \"$ready\" = 1 ] && [ \"$cur\" = \"$saved\" ]; then stable=$((stable+1)); "
        "if [ $stable -ge 3 ]; then " + tool + " setSystemVolume \"$saved\" >/dev/null 2>&1; "
        "echo start > '" + file + "'; exit 0; fi; "
        "else stable=0; fi; "
        "i=$((i+1)); sleep 0.5; "
        "done; echo timeout > '" + file + "'";
    pid_t pid = fork();
    if (pid < 0) {                       // fork failed: behave as before
        gMusic.setEnabled(true);
        return;
    }
    if (pid == 0) {
        int null = open("/dev/null", O_WRONLY);
        if (null >= 0) { dup2(null, 1); dup2(null, 2); }
        execl("/bin/sh", "sh", "-c", cmd.c_str(), (char*)nullptr);
        _exit(127);
    }
    gGate.state = 1;
    gGate.pid = pid;
    gGate.file = file;
    if (audioTrace())
        std::fprintf(stderr, "music: held until the sink volume settles\n");
}

// Blast guard. The music-start snap (boots G and I, 2026-12-11: the sink
// jumped 0% -> 100% the moment the first track opened over a 0-level sink)
// is not fully understood yet, so after the gate settles and playback
// starts, the sink is watched for 8 s: a jump of more than 10% away from the
// level the launcher intends gets that level re-applied once. One-shot by
// design - a held VOL+ key also moves more than 10% between polls, and the
// guard fires once and gets out of the way rather than fight the user.
static pid_t gGuardPid = -1;
static void startBlastGuard() {
    if (!volumeToolAvailable()) return;
    int target = gVolume.load();
    std::string tool = "'" + volumeTool() + "'";
    std::string t = std::to_string(target);
    std::string cmd =
        "i=0; "
        "while [ $i -lt 16 ]; do "
        "cur=$(" + tool + " getSystemVolume 2>/dev/null); "
        "case \"$cur\" in ''|*[!0-9]*) ;; *) "
        "d=$(( cur > " + t + " ? cur - " + t + " : " + t + " - cur )); "
        "if [ $d -gt 10 ]; then "
        "echo \"music: blast guard: sink at $cur%, re-applying " + t + "%\" >&2; "
        + tool + " setSystemVolume " + t + " >/dev/null 2>&1; exit 0; fi ;; esac; "
        "i=$((i+1)); sleep 0.5; "
        "done";
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        execl("/bin/sh", "sh", "-c", cmd.c_str(), (char*)nullptr);
        _exit(127);
    }
    gGuardPid = pid;
    if (audioTrace())
        std::fprintf(stderr, "music: blast guard armed for %d%% (8 s)\n", target);
}

// Called every frame while the gate waits: reads the job's verdict file every
// ~0.25 s. "start" begins the first track (unless the user switched MUSIC off
// in the meantime), "timeout" keeps the silence; a job that vanishes without
// a verdict ends the wait too.
static void pollMusicGate(double dt) {
    if (gGate.state != 1) return;
    gGate.acc += dt;
    if (gGate.acc < 0.25) return;
    gGate.acc = 0.0;
    std::ifstream f(gGate.file);
    std::string s;
    f >> s;
    if (s == "start") {
        gGate.state = 2;
        if (gMusicOn.load()) {
            gMusic.setEnabled(true);
            startBlastGuard();   // watch the sink for the music-start snap
        }
        if (audioTrace())
            std::fprintf(stderr, "music: volume settled (%s), %s\n", s.c_str(),
                         gMusicOn.load() ? "starting playback" : "music was switched off");
        return;
    }
    if (s == "timeout") {
        gGate.state = 2;
        // Safety net. The sink never settled - on a wedged boot it reads a
        // frozen 0% and ignores every set, so the saved level never shows up.
        // The sink only wakes when a STREAM opens it, and no stream was ever
        // opened while the gate held the music - a deadlock. Start the music
        // anyway: its stream wakes the sink and the pending level (kept sane
        // by the lastvol memory) lands when it wakes; the blast guard catches
        // any snap. Staying silent here is a dead menu on every wedged boot.
        if (gMusicOn.load()) {
            gMusic.setEnabled(true);
            startBlastGuard();
        }
        if (audioTrace())
            std::fprintf(stderr, "music: sink never settled, starting anyway (the stream wakes it)\n");
        return;
    }
    int st = 0;
    bool gone = (gGate.pid > 0 && waitpid(gGate.pid, &st, WNOHANG) == gGate.pid);
    if (gone) gGate.pid = -1;
    if (gone && s.empty()) {
        gGate.state = 2;
        if (audioTrace())
            std::fprintf(stderr, "music: volume gate ended without a result\n");
    }
}

// config.ini seeds the toggle, volume.ini from an earlier session wins. The
// player opens its audio device lazily: no device or no tracks simply means
// no music, never a failed start. On knulli boards the first track is held
// back by the gate (above) so it never starts over a settling volume; the
// gate is started once the volume init has run, see the main sequence.
static void initMusic(AppConfig& cfg) {
    auto ini = parseIni(volumePath(cfg));
    auto it = ini.find("settings");
    if (it != ini.end() && it->second.count("music")) {
        std::string v = lower(trim(it->second.at("music")));
        cfg.musicEnabled = (v == "0" || v == "false" || v == "no" || v == "off") ? 0 : 1;
    }
    gMusicOn = cfg.musicEnabled;
    if (cfg.musicEnabled && volumeToolAvailable()) {
        gMusicGateWanted = true;
    } else {
        gMusic.setEnabled(cfg.musicEnabled != 0);
    }
}

// =================================================================== display
//
// The panel's backlight is a PWM the kernel exposes through sysfs
// (/sys/class/backlight/<dev>/brightness; gl5201_pwm_backlight, 0..160 counts,
// on the Brick). sysfs always comes back at the stock level after a reboot, so
// the launcher keeps its own level in brightness.ini next to volume.ini and
// re-applies it every time it starts. The dial is a percentage of the PWM range
// and stops at 15% (24 counts), below which the backlight flickers.
//
// The hardware write itself goes through /usr/bin/knulli-brightness when the
// tool is there - the same flock-serialised entry point the rest of the system
// (ES hotkeys, knulli-overlay, the power scripts) uses, with board-generic
// backlight discovery, the 1%-floor handling and the adaptive RGB-led update.
// Without the tool (dev machines, boards outside knulli) the launcher falls
// back to writing the gl5201 node directly.
static const int kBacklightFloorRaw = 24;      // counts the panel will tolerate

// knulli's brightness tool; LAUNCHER_BRI_TOOL overrides the path (testing on
// machines without the knulli stack).
static std::string brightnessTool() {
    const char* e = getenv("LAUNCHER_BRI_TOOL");
    return (e && *e) ? std::string(e) : std::string("/usr/bin/knulli-brightness");
}

static bool brightnessToolAvailable() {
    return access(brightnessTool().c_str(), X_OK) == 0;
}

// One tracked job at a time: a set, then the get that follows it to sync the
// displayed level with what the panel actually took. A press that lands while
// the slot is busy waits in gBriPending and goes out when the job is reaped -
// the latest intent wins.
struct BrightnessJob {
    pid_t pid = -1;
    std::string file;
    int kind = 0;          // 1 = set <percent>, 2 = get
};
static BrightnessJob gBriJob;
static int gBriPending = -1;

static void brightnessFork(const char* arg, int kind) {
    std::string file = std::string("/tmp/launcher_brightness_") +
                       (kind == 1 ? "set" : "get") + ".txt";
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        int fd = open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) dup2(fd, 1);
        int null = open("/dev/null", O_WRONLY);
        if (null >= 0) dup2(null, 2);
        const std::string tool = brightnessTool();
        if (arg) execl(tool.c_str(), "knulli-brightness", arg, (char*)nullptr);
        else     execl(tool.c_str(), "knulli-brightness", (char*)nullptr);
        _exit(127);
    }
    gBriJob.pid = pid;
    gBriJob.file = file;
    gBriJob.kind = kind;
}

static std::string backlightPath() {
    return "/sys/class/backlight/gl5201_pwm_backlight/brightness";
}

static int backlightMax() {
    static int max = 0;
    if (max == 0) {
        int v = 0;
        std::ifstream f("/sys/class/backlight/gl5201_pwm_backlight/max_brightness");
        if (f >> v && v > 0) max = v;
        else max = 160;
    }
    return max;
}

// percent -> PWM counts, clamped to the range the panel is happy with. Only
// the direct-sysfs fallback uses this; knulli-brightness does its own
// percentage conversion.
static int backlightRaw(int percent) {
    int max = backlightMax();
    percent = clampi(percent, kBrightnessFloor, 100);
    return clampi(percent * max / 100, kBacklightFloorRaw, max);
}

static std::string brightnessPath(const AppConfig& cfg) {
    return joinPath(cfg.baseDir, "brightness.ini");
}

// .new + rename again: exFAT has no atomic replace.
static void writeBrightnessFile(const AppConfig& cfg) {
    std::string path = brightnessPath(cfg);
    std::string tmp = path + ".new";
    std::ofstream f(tmp);
    if (!f) return;
    f << "# LCD backlight level, written by the launcher: Settings -> Brightness,\n"
      << "# or select + d-pad left/right. Percent of the panel's PWM range.\n";
    f << "[settings]\n";
    f << "lcdBrightness = " << cfg.lcdBrightness << "\n";
    f.flush();
    f.close();
    if (rename(tmp.c_str(), path.c_str()) != 0) remove(tmp.c_str());
}

// Writes the level to the panel and remembers it. With knulli-brightness the
// tool does the write (async job; a get follows to sync the level back), the
// direct sysfs write is the fallback when the tool is missing. Returns false
// when neither path could touch the hardware (a board with no PWM backlight).
static bool setBrightness(AppConfig& cfg, int percent) {
    percent = clampi(percent, kBrightnessFloor, 100);
    cfg.lcdBrightness = percent;
    writeBrightnessFile(cfg);
    if (brightnessToolAvailable()) {
        if (gBriJob.pid > 0) gBriPending = percent;   // latest intent wins
        else brightnessFork(std::to_string(percent).c_str(), 1);
        if (getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "brightness: %d%% via knulli-brightness\n", percent);
        return true;
    }
    int raw = backlightRaw(percent);
    std::ofstream f(backlightPath());
    if (!f) {
        if (getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "brightness: %s not writable\n", backlightPath().c_str());
        return false;
    }
    f << raw << "\n";
    f.flush();
    if (!f.good()) return false;
    if (getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "brightness: %d%% (raw %d/%d, direct sysfs)\n",
                     percent, raw, backlightMax());
    return true;
}

// Reaps the brightness job. Called every frame: the set is a quick write the
// tool serialises with the rest of the system, the get that follows it lets
// cfg and the card show what the panel actually took (the script rounds to its
// own PWM grid, which can differ by a percent from what was asked).
static void refreshBrightnessJob(AppConfig& cfg, Menu& menu) {
    if (gBriJob.pid > 0) {
        int st = 0;
        if (waitpid(gBriJob.pid, &st, WNOHANG) != gBriJob.pid) return;
        int kind = gBriJob.kind;
        gBriJob.pid = -1;

        if (kind == 1) {
            brightnessFork(nullptr, 2);              // ask what stuck
        } else {
            std::ifstream f(gBriJob.file);
            std::string s;
            f >> s;
            s = trim(s);
            bool numeric = !s.empty();
            for (char c : s)
                if (c < '0' || c > '9') numeric = false;
            if (numeric) {
                int pct = atoi(s.c_str());
                if (pct >= 0 && pct <= 100 && pct != cfg.lcdBrightness) {
                    cfg.lcdBrightness = pct;
                    writeBrightnessFile(cfg);
                    menu.setBrightness(pct);
                    if (getenv("LAUNCHER_DEBUG"))
                        std::fprintf(stderr, "brightness: panel reports %d%%\n", pct);
                }
            }
        }
    }
    if (gBriPending >= 0) {
        int p = gBriPending;
        gBriPending = -1;
        if (brightnessToolAvailable()) brightnessFork(std::to_string(p).c_str(), 1);
    }
}

// Reaps the volume job (same one-at-a-time model as brightness); the intent
// that landed while the slot was busy goes out next. Called every frame.
static void refreshVolumeJob() {
    if (gVolJob.pid <= 0) return;
    int st = 0;
    if (waitpid(gVolJob.pid, &st, WNOHANG) != gVolJob.pid) return;
    gVolJob.pid = -1;
    if (!gVolPending.empty()) {
        std::string c = gVolPending;
        gVolPending.clear();
        volumeFork(c);
    }
}

// config.ini seeds the level, brightness.ini from an earlier session wins.
static void initBrightness(AppConfig& cfg) {
    auto ini = parseIni(brightnessPath(cfg));
    auto it = ini.find("settings");
    if (it != ini.end() && it->second.count("lcdBrightness"))
        cfg.lcdBrightness = clampi(std::atoi(trim(it->second.at("lcdBrightness")).c_str()),
                                   kBrightnessFloor, 100);
    setBrightness(cfg, cfg.lcdBrightness);
}

// D-pad and Select as plain held booleans, without the repeat bookkeeping
// readGamepad adds. Shared by the front-end input handler and the listener that
// runs while an emulator owns the screen.
static void padHeld(const GamepadState& gp, bool& up, bool& down, bool& left,
                    bool& right, bool& select) {
    const float dz = 0.25f;
    up = down = left = right = select = false;
    if (!gp.pad && !gp.js) return;
    auto mapped = [&](SDL_GameControllerButton b) {
        return gp.pad && SDL_GameControllerGetButton(gp.pad, b) != 0;
    };
    auto raw = [&](int idx) {
        return gp.js && idx >= 0 && SDL_JoystickGetButton(gp.js, idx) != 0;
    };
    if (gp.pad) {
        float ax = deadzone(SDL_GameControllerGetAxis(gp.pad, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f, dz);
        float ay = deadzone(SDL_GameControllerGetAxis(gp.pad, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f, dz);
        up    = mapped(SDL_CONTROLLER_BUTTON_DPAD_UP)    || ay < -dz;
        down  = mapped(SDL_CONTROLLER_BUTTON_DPAD_DOWN)  || ay > dz;
        left  = mapped(SDL_CONTROLLER_BUTTON_DPAD_LEFT)  || ax < -dz;
        right = mapped(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || ax > dz;
        // SDL's "Back" button is the console's Select.
        select = mapped(SDL_CONTROLLER_BUTTON_BACK);
    } else {
        // Plain joystick: the d-pad may be a hat, four buttons, or the first two
        // axes (knulli's onboard pads report it as axes).
        int hat = gp.js ? SDL_JoystickGetHat(gp.js, 0) : 0;
        float ax = gp.map.axisX >= 0 ? deadzone(SDL_JoystickGetAxis(gp.js, gp.map.axisX) / 32767.0f, dz) : 0.0f;
        float ay = gp.map.axisY >= 0 ? deadzone(SDL_JoystickGetAxis(gp.js, gp.map.axisY) / 32767.0f, dz) : 0.0f;
        if (gp.map.invertX > 0) ax = -ax;
        if (gp.map.invertY > 0) ay = -ay;
        up    = (hat & SDL_HAT_UP)    || raw(gp.map.up)   || ay < -dz;
        down  = (hat & SDL_HAT_DOWN)  || raw(gp.map.down) || ay > dz;
        left  = (hat & SDL_HAT_LEFT)  || raw(gp.map.left) || ax < -dz;
        right = (hat & SDL_HAT_RIGHT) || raw(gp.map.right) || ax > dz;
        select = raw(gp.map.select);
    }
}

struct RepeatState { bool pressed = false; double hold = 0.0; };
// LAUNCHER_DEBUG=1 also traces the raw buttons of an unmapped pad, so an
// unknown controller can be described in config.ini [controller].
static void traceRawButtons(SDL_Joystick* js) {
    static bool last[32] = {false};
    static int lastHat = 0;
    int n = std::min(SDL_JoystickNumButtons(js), 32);
    for (int i = 0; i < n; ++i) {
        bool now = SDL_JoystickGetButton(js, i) != 0;
        if (now != last[i]) {
            std::fprintf(stderr, "raw button %d %s\n", i, now ? "down" : "up");
            last[i] = now;
        }
    }
    int hats = SDL_JoystickNumHats(js);
    for (int i = 0; i < hats; ++i) {
        int h = SDL_JoystickGetHat(js, i);
        if (h != lastHat) {
            std::fprintf(stderr, "raw hat %d = %d\n", i, h);
            lastHat = h;
        }
    }
}

// Repeat delay for held buttons (dpad, A, B, ...). The menu gets a huge delay so
// holding Start toggles it once instead of flickering.
static constexpr double kRepeatDelay = 0.18;
static constexpr double kMenuDelay = 1e9;

// Keys held by the --script injector, so pad timing (a Select tap vs a Select
// hold) can be exercised headlessly. Fed into readGamepad as if the pad were
// pressed.
struct SyntheticPad {
    bool up = false, down = false, left = false, right = false, select = false, d = false;
};

// Select has two jobs: a quick tap opens/closes the View panel, a long hold is the
// modifier for the volume (up/down) and backlight (left/right) shortcuts. The tap
// is decided when the button is *released* - and only if it was held for less than
// kSelectTapMax seconds and was not used as a modifier meanwhile - so keeping Select
// pressed to use a hotkey never flickers the View panel.
struct SelectTap {
    bool down = false;
    double hold = 0.0;
    bool usedAsHotkey = false;
};
static const double kSelectTapMax = 0.5;
static SelectTap gSelectTap;

static InputFrame readGamepad(const GamepadState& gp, double dt,
                              const SyntheticPad& synth = SyntheticPad()) {
    InputFrame in;
    if (!gp.pad && !gp.js &&
        !synth.up && !synth.down && !synth.left && !synth.right && !synth.select && !synth.d)
        return in;
    static bool debugTrace = getenv("LAUNCHER_DEBUG") != nullptr;

    static RepeatState rUp, rDown, rLeft, rRight, rSelect, rBack, rCycle, rLast,
                       rMenu, rFirst, rPageL, rPageR, rVolUp, rVolDown,
                       rBriLeft, rBriRight, rFav;

    auto trigger = [&](bool held, RepeatState& st, double delay) {
        return edgeOrRepeat(held, st.pressed, st.hold, dt, delay);
    };
    auto mapped = [&](SDL_GameControllerButton b) {
        return gp.pad && SDL_GameControllerGetButton(gp.pad, b) != 0;
    };
    auto raw = [&](int idx) {
        return gp.js && idx >= 0 && SDL_JoystickGetButton(gp.js, idx) != 0;
    };

    bool up = false, down = false, left = false, right = false, selectHeld = false;
    bool dHeld = gp.pad ? mapped(SDL_CONTROLLER_BUTTON_Y) : raw(gp.map.d >= 0 ? gp.map.d : gp.map.y);
    padHeld(gp, up, down, left, right, selectHeld);
    up = up || synth.up;
    down = down || synth.down;
    left = left || synth.left;
    right = right || synth.right;
    selectHeld = selectHeld || synth.select;
    dHeld = dHeld || synth.d;
    if (debugTrace && (synth.select || synth.up || synth.down || synth.left || synth.right || synth.d))
        std::fprintf(stderr, "synth pad at frame %d: sel=%d d=%d up=%d down=%d left=%d right=%d\n",
                     (int)SDL_GetTicks(), synth.select, synth.d, synth.up, synth.down, synth.left, synth.right);

    // While Select is held it is the modifier for the level shortcuts, so the
    // d-pad belongs to them: up/down/left/right must not also move the selection
    // or scroll an open panel on the same frames. The View-panel tap-vs-hold
    // decision below is made on release.
    if (!selectHeld) {
        if (trigger(up, rUp, kRepeatDelay)) in.dy -= 1;
        if (trigger(down, rDown, kRepeatDelay)) in.dy += 1;
        if (trigger(left, rLeft, kRepeatDelay)) in.dx -= 1;
        if (trigger(right, rRight, kRepeatDelay)) in.dx += 1;
    }

    // select + d-pad up/down is the global volume shortcut, and select + d-pad
    // left/right the backlight shortcut. When either fires, Select must not also
    // toggle the View panel: the level change consumes the frame.
    // The shortcut states are always evaluated, never only while the pair is
    // down. Releasing either key has to clear the edge tracker, otherwise a
    // second SELECT + key press in the same session would look like a held key
    // and only repeat after the delay instead of firing on the tap.
    bool favHeld = selectHeld && dHeld;
    in.volUp   = trigger(selectHeld && up,    rVolUp,   kRepeatDelay);
    in.volDown = trigger(selectHeld && down,  rVolDown, kRepeatDelay);
    in.briDown = trigger(selectHeld && left,  rBriLeft, kRepeatDelay);
    in.briUp   = trigger(selectHeld && right, rBriRight, kRepeatDelay);
    // select + D marks the title under the cursor as a favourite. D on its own is
    // still the jump-to-last button, so the combination has to consume both. The
    // toggle is edge-only: holding the pair down must not flicker the mark.
    in.fav = trigger(favHeld, rFav, kMenuDelay);

    // Select: a short tap opens/closes the View panel; a long hold is the modifier
    // for the volume and backlight shortcuts, so it must not touch the panel. The
    // decision is made on release.
    if (selectHeld) {
        if (!gSelectTap.down) {
            gSelectTap.down = true;
            gSelectTap.hold = 0.0;
            gSelectTap.usedAsHotkey = false;
        } else {
            gSelectTap.hold += dt;
        }
        if (in.volUp || in.volDown || in.briUp || in.briDown || in.fav) gSelectTap.usedAsHotkey = true;
    } else if (gSelectTap.down) {
        if (gSelectTap.hold < kSelectTapMax && !gSelectTap.usedAsHotkey) in.viewMenu = true;
        if (getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "select released after %.2f s %s\n", gSelectTap.hold,
                         (gSelectTap.hold < kSelectTapMax && !gSelectTap.usedAsHotkey)
                             ? "=> view" : "=> nothing");
        gSelectTap.down = false;
        gSelectTap.hold = 0.0;
        gSelectTap.usedAsHotkey = false;
    }

    // Typical layout: A selects, B goes back, X quickly cycles through the views,
    // Y jumps to the last item, Start opens the menu, L1/R1 page, L2/R2 jump to the
    // first / last item. The menu gets a huge repeat delay so holding Start does not
    // flicker it.
    if (gp.pad) {
        in.select     = trigger(mapped(SDL_CONTROLLER_BUTTON_A), rSelect, kRepeatDelay);
        in.back       = trigger(mapped(SDL_CONTROLLER_BUTTON_B), rBack, kRepeatDelay);
        in.gridToggle = trigger(mapped(SDL_CONTROLLER_BUTTON_X), rCycle, kRepeatDelay);
        in.menu       = trigger(mapped(SDL_CONTROLLER_BUTTON_START), rMenu, kMenuDelay);
        // SDL2 has no L2/R2 buttons: the triggers are axes.
        bool l2 = SDL_GameControllerGetAxis(gp.pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 8000;
        bool r2 = SDL_GameControllerGetAxis(gp.pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 8000;
        in.home       = trigger(l2, rFirst, kRepeatDelay);
        in.end_       = trigger(mapped(SDL_CONTROLLER_BUTTON_Y) || r2, rLast, kRepeatDelay);
        in.pageLeft   = trigger(mapped(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), rPageL, kRepeatDelay);
        in.pageRight  = trigger(mapped(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER), rPageR, kRepeatDelay);
    } else {
        in.select     = trigger(raw(gp.map.a), rSelect, kRepeatDelay);
        in.back       = trigger(raw(gp.map.b), rBack, kRepeatDelay);
        in.gridToggle = trigger(raw(gp.map.x), rCycle, kRepeatDelay);
        in.end_       = trigger(raw(gp.map.y) || raw(gp.map.r2), rLast, kRepeatDelay);
        in.menu       = trigger(raw(gp.map.start), rMenu, kMenuDelay);
        in.home       = trigger(raw(gp.map.l2), rFirst, kRepeatDelay);
        in.pageLeft   = trigger(raw(gp.map.l1), rPageL, kRepeatDelay);
        in.pageRight  = trigger(raw(gp.map.r1), rPageR, kRepeatDelay);
    }

    if (in.volUp || in.volDown) {
        in.viewMenu = false;
        in.dy = 0;
    }
    if (in.briUp || in.briDown) {
        in.viewMenu = false;
        in.dx = 0;
    }
    if (in.fav) {
        in.viewMenu = false;
        in.end_ = false;      // D is held too; the favourite toggle wins over jump-to-last
    }

    if (debugTrace && gp.raw) traceRawButtons(gp.js);
    return in;
}

static InputFrame combine(const InputFrame& kb, const InputFrame& gp) {
    InputFrame in = kb;
    if (std::fabs(gp.dx) > std::fabs(in.dx)) in.dx = gp.dx;
    if (std::fabs(gp.dy) > std::fabs(in.dy)) in.dy = gp.dy;
    in.select = in.select || gp.select;
    in.back = in.back || gp.back;
    in.home = in.home || gp.home;
    in.end_ = in.end_ || gp.end_;
    in.gridToggle = in.gridToggle || gp.gridToggle;
    in.viewMenu = in.viewMenu || gp.viewMenu;
    in.menu = in.menu || gp.menu;
    in.pageLeft = in.pageLeft || gp.pageLeft;
    in.pageRight = in.pageRight || gp.pageRight;
    in.volUp = in.volUp || gp.volUp;
    in.volDown = in.volDown || gp.volDown;
    in.briUp = in.briUp || gp.briUp;
    in.briDown = in.briDown || gp.briDown;
    in.fav = in.fav || gp.fav;
    return in;
}

// =================================================================== UI

// Helper to load fonts and text drawing
#include "ui.h"

// Shadow masks are built at a small fixed size (long side = kShadowMaskSize) and
// padded by kShadowMargin transparent pixels on every side so the blur can spread
// past the cover's outline. Linear filtering does the rest when it's scaled up.
static constexpr int kShadowMaskSize = 96;
static constexpr int kShadowBlurPasses = 4;          // 3x3 box passes, 1px of spread each
static constexpr int kShadowMargin = kShadowBlurPasses + 1;
static constexpr float kShadowOpacity = 0.55f;

// Build a soft black silhouette of `surf` (any pixel format). Returns nullptr on failure.
// outW/outH receive the full texture size, margin included.
static SDL_Texture* buildCoverShadow(SDL_Renderer* ren, SDL_Surface* surf, int& outW, int& outH) {
    // RGBA32 is byte order R,G,B,A on every platform, so alpha is always byte 3.
    // (The packed RGBA8888/ABGR8888 names describe bit order, which flips on little-endian.)
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_RGBA32, 0);
    if (!conv) {
        std::fprintf(stderr, "shadow: SDL_ConvertSurfaceFormat failed: %s\n", SDL_GetError());
        return nullptr;
    }
    int pw = conv->w, ph = conv->h;
    float s = (float)kShadowMaskSize / std::max(pw, ph);
    int innerW = std::max(1, (int)std::lround(pw * s));
    int innerH = std::max(1, (int)std::lround(ph * s));
    int w = innerW + 2 * kShadowMargin;
    int h = innerH + 2 * kShadowMargin;

    // Area-average the source alpha down into the mask, leaving the margin empty
    std::vector<uint8_t> mask(w * h, 0);
    const uint8_t* src = (const uint8_t*)conv->pixels;
    for (int my = 0; my < innerH; my++) {
        int y0 = my * ph / innerH, y1 = std::max(y0 + 1, (my + 1) * ph / innerH);
        for (int mx = 0; mx < innerW; mx++) {
            int x0 = mx * pw / innerW, x1 = std::max(x0 + 1, (mx + 1) * pw / innerW);
            uint32_t sum = 0;
            for (int sy = y0; sy < y1; sy++) {
                const uint8_t* row = src + sy * conv->pitch;
                for (int sx = x0; sx < x1; sx++) sum += row[sx * 4 + 3];
            }
            mask[(my + kShadowMargin) * w + (mx + kShadowMargin)] =
                (uint8_t)(sum / ((y1 - y0) * (x1 - x0)));
        }
    }
    SDL_FreeSurface(conv);

    std::vector<uint8_t> tmp(w * h);
    for (int pass = 0; pass < kShadowBlurPasses; pass++) {
        for (int row = 0; row < h; row++) {
            for (int col = 0; col < w; col++) {
                uint32_t sum = 0;
                int n = 0;
                for (int by = -1; by <= 1; by++) {
                    for (int bx = -1; bx <= 1; bx++) {
                        int rr = row + by, cc = col + bx;
                        if (rr < 0 || rr >= h || cc < 0 || cc >= w) continue;
                        sum += mask[rr * w + cc];
                        n++;
                    }
                }
                tmp[row * w + col] = (uint8_t)(sum / n);
            }
        }
        mask.swap(tmp);
    }

    // Black RGB, blurred alpha
    std::vector<uint8_t> pixels(w * h * 4, 0);
    for (int i = 0; i < w * h; i++) pixels[i * 4 + 3] = (uint8_t)(mask[i] * kShadowOpacity);

    SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
    SDL_UpdateTexture(tex, nullptr, pixels.data(), w * 4);
    outW = w;
    outH = h;
    return tex;
}

// Cover flow reflection: the artwork mirrored vertically, squashed to
// kReflectionRatio of its height and faded row by row, so the cover looks like it
// is standing on a glossy floor. One blur pass softens it, and the alpha dies out
// quadratically so there is no hard cut-off at the bottom. Cached per cover like
// the shadow.
static constexpr float  kReflectionRatio   = 0.20f;   // reflection height / cover height
static constexpr float  kReflectionOpacity = 0.50f;   // alpha at the contact line
static constexpr int    kReflectionBlur    = 1;

static SDL_Texture* buildCoverReflection(SDL_Renderer* ren, SDL_Surface* surf, int& outW, int& outH) {
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_RGBA32, 0);
    if (!conv) {
        if (getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "reflection: SDL_ConvertSurfaceFormat failed: %s\n", SDL_GetError());
        return nullptr;
    }
    int w = conv->w;
    int h = std::max(4, (int)std::lround(conv->h * kReflectionRatio));
    const uint8_t* src = (const uint8_t*)conv->pixels;
    std::vector<uint8_t> px((size_t)w * h * 4, 0);

    for (int y = 0; y < h; y++) {
        // Row y of the reflection mirrors source row (h-1-y) stretched over the
        // full cover height, and fades as it gets further from the cover.
        float t = (float)y / (float)(h - 1);
        float fade = (1.0f - t) * (1.0f - t) * kReflectionOpacity;
        int sy = conv->h - 1 - (int)std::lround(t * (float)(conv->h - 1));
        if (sy < 0) sy = 0;
        if (sy > conv->h - 1) sy = conv->h - 1;
        const uint8_t* srow = src + sy * conv->pitch;
        uint8_t* drow = px.data() + (size_t)y * w * 4;
        for (int x = 0; x < w; x++) {
            drow[x * 4 + 0] = srow[x * 4 + 0];
            drow[x * 4 + 1] = srow[x * 4 + 1];
            drow[x * 4 + 2] = srow[x * 4 + 2];
            drow[x * 4 + 3] = (uint8_t)std::lround((float)srow[x * 4 + 3] * fade);
        }
    }
    SDL_FreeSurface(conv);

    // A single 3x3 box pass: enough to take the pixel edge off a mirrored bitmap
    // without costing anything worth measuring.
    std::vector<uint8_t> tmp(px.size(), 0);
    for (int pass = 0; pass < kReflectionBlur; pass++) {
        for (int row = 0; row < h; row++) {
            for (int col = 0; col < w; col++) {
                int sumR = 0, sumG = 0, sumB = 0, sumA = 0, n = 0;
                for (int by = -1; by <= 1; by++) {
                    for (int bx = -1; bx <= 1; bx++) {
                        int rr = row + by, cc = col + bx;
                        if (rr < 0 || rr >= h || cc < 0 || cc >= w) continue;
                        const uint8_t* p = px.data() + (size_t)(rr * w + cc) * 4;
                        sumR += p[0]; sumG += p[1]; sumB += p[2]; sumA += p[3];
                        ++n;
                    }
                }
                uint8_t* d = tmp.data() + (size_t)(row * w + col) * 4;
                d[0] = (uint8_t)(sumR / n);
                d[1] = (uint8_t)(sumG / n);
                d[2] = (uint8_t)(sumB / n);
                d[3] = (uint8_t)(sumA / n);
            }
        }
        px.swap(tmp);
    }

    SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
    SDL_UpdateTexture(tex, nullptr, px.data(), w * 4);
    outW = w;
    outH = h;
    return tex;
}

// Draw a pre-built shadow texture offset south-east of a cover drawn at (x, y, drawW, drawH).
// The margin is scaled by the same factor as the cover, so the silhouette lines up exactly.
static void drawCachedShadow(SDL_Renderer* ren, int x, int y, int drawW, int drawH,
                             SDL_Texture* shadowTex, int shadowW, int shadowH, int shadowOffset) {
    if (!shadowTex || shadowW <= 2 * kShadowMargin || shadowH <= 2 * kShadowMargin) return;
    float sx = (float)drawW / (shadowW - 2 * kShadowMargin);
    float sy = (float)drawH / (shadowH - 2 * kShadowMargin);
    int padX = (int)std::lround(kShadowMargin * sx);
    int padY = (int)std::lround(kShadowMargin * sy);
    SDL_Rect rc{x + shadowOffset - padX, y + shadowOffset - padY, drawW + 2 * padX, drawH + 2 * padY};
    SDL_RenderCopy(ren, shadowTex, nullptr, &rc);
}

// Per-tile zoom easing for the systems strip and the horizontal rom view.
// Each visible tile eases toward its own target (zoomed when selected, 1.0
// otherwise), so changing selection crossfades the zoom between the outgoing
// and incoming tile instead of the old instant shrink-and-regrow pop. The map
// only holds tiles that are not fully settled, so it stays tiny. One exp()
// per tile per frame is cheap even on GLES2 handheld CPUs.
static float easeTileZoom(std::unordered_map<int, float>& zooms, int key, float target, float dt) {
    auto it = zooms.find(key);
    float cur = (it != zooms.end()) ? it->second : 1.0f;
    if (cur == target) return cur;
    cur += (target - cur) * (1.0f - std::exp(-14.0f * dt));
    if (std::fabs(target - cur) < 0.002f) cur = target;
    zooms[key] = cur;
    return cur;
}

// Clamp artwork once at load time. Handheld GLES2 targets have very little
// texture memory, and resampling huge source images every frame is expensive
// on weak GPUs. Downscaling to the largest size any view draws keeps texture
// uploads small and makes per-frame RenderCopy scaling effectively 1:1.
static SDL_Surface* clampSurface(SDL_Surface* surf, int maxDim) {
    if (!surf || maxDim <= 0) return surf;
    if (surf->w <= maxDim && surf->h <= maxDim) return surf;
    double scale = std::min((double)maxDim / surf->w, (double)maxDim / surf->h);
    SDL_Surface* out = SDL_CreateRGBSurfaceWithFormat(0, std::max(1, (int)std::lround(surf->w * scale)),
                                                     std::max(1, (int)std::lround(surf->h * scale)),
                                                     32, SDL_PIXELFORMAT_RGBA32);
    if (!out) return surf;
    if (SDL_BlitScaled(surf, nullptr, out, nullptr) != 0) {
        SDL_FreeSurface(out);
        return surf;
    }
    SDL_FreeSurface(surf);
    return out;
}

// Helper to get system and rom lists
#include "lib.h"

// ================================================================= metadata

// gamelist.xml metadata for one system. Parsed the first time the system is
// opened and kept in a cache, so walking in and out of a system does not re-read
// a few hundred kilobytes every time.
static const std::unordered_map<std::string, RomMeta>& gameListFor(const std::string& romsDir,
                                                                   const std::string& system) {
    static std::unordered_map<std::string, std::unordered_map<std::string, RomMeta>> cache;
    auto it = cache.find(system);
    if (it != cache.end()) return it->second;
    std::string path = joinPath(joinPath(romsDir, system), "gamelist.xml");
    if (!gGamelistDir.empty()) {   // ES-DE keeps its gamelists apart from the roms
        std::string es = joinPath(joinPath(gGamelistDir, system), "gamelist.xml");
        if (fileExists(es)) path = es;
    }
    auto games = loadGameList(path);
    if (getenv("LAUNCHER_DEBUG"))
        std::printf("gamelist %s: %zu entries\n", path.c_str(), games.size());
    return cache[system] = std::move(games);
}

// The absolute path of the cover the gamelist points at, "" when there is none.
// Gamelist image paths are relative to the system directory ("./media/images/x.png").
static std::string metaImagePath(const std::string& romsDir, const std::string& system,
                                 const RomMeta& m) {
    if (m.image.empty()) return "";
    std::string p = m.image;
    if (p.compare(0, 2, "./") == 0) p = p.substr(2);
    if (p.empty() || p[0] == '/') return p;
    return joinPath(joinPath(romsDir, system), p);
}

// ================================================================= covers

// Load cover art from roms/<system>/<coverDir>/<stem>.{png,jpg,jpeg}
// Caches loaded textures per (system, stem) hash for reuse.
// Also builds and caches a pre-blurred shadow texture at load time.
struct CoverLoader {
    SDL_Renderer* ren = nullptr;
    std::string romsDir;
    std::string backgroundsDir;
    // Console art roots, tried in order (see loadCover below).
    std::vector<std::string> systemArtDirs;
    // gamelist metadata of the open system (nullptr when there is none). The
    // <image> entry is the most reliable pointer to a rom's cover art.
    const std::unordered_map<std::string, RomMeta>* meta = nullptr;
    mutable std::unordered_map<uint32_t, SDL_Texture*> texCache;
    mutable std::unordered_map<uint32_t, int> texW;
    mutable std::unordered_map<uint32_t, int> texH;
    mutable std::unordered_map<uint32_t, SDL_Texture*> shadowTexCache;
    mutable std::unordered_map<uint32_t, int> shadowTexW;
    mutable std::unordered_map<uint32_t, int> shadowTexH;
    // Mirrored, faded copies of the same artwork for the cover flow view.
    mutable std::unordered_map<uint32_t, SDL_Texture*> reflTexCache;
    mutable std::unordered_map<uint32_t, int> reflTexW;
    mutable std::unordered_map<uint32_t, int> reflTexH;
    // Baked stand-in covers for titles with no artwork. The cover flow fan
    // draws these through the same perspective strips as real art, so systems
    // without scraped images still show a proper fanned cover row instead of
    // flat featureless boxes. Kept separate from texCache so the other views
    // keep their existing no-art presentation.
    mutable std::unordered_map<uint32_t, SDL_Texture*> phTexCache;
    mutable std::unordered_map<uint32_t, int> phTexW;
    mutable std::unordered_map<uint32_t, int> phTexH;

    void setRenderer(SDL_Renderer* r) { ren = r; }

    bool getTextureSize(SDL_Texture* tex, int& w, int& h) const {
        for (auto& kv : texCache) {
            if (kv.second == tex) {
                auto itw = texW.find(kv.first);
                auto ith = texH.find(kv.first);
                if (itw != texW.end() && ith != texH.end()) {
                    w = itw->second;
                    h = ith->second;
                    return true;
                }
            }
        }
        return false;
    }

    // The mirrored artwork for a cover that has already been loaded, with its
    // size. Covers with no art return nullptr.
    SDL_Texture* reflection(uint32_t hash, int& w, int& h) const {
        auto it = reflTexCache.find(hash);
        if (it == reflTexCache.end()) return nullptr;
        auto iw = reflTexW.find(hash), ih = reflTexH.find(hash);
        w = iw != reflTexW.end() ? iw->second : 0;
        h = ih != reflTexH.end() ? ih->second : 0;
        return it->second;
    }

    // A baked placeholder cover for a title without artwork: card-shaped
    // surface, face colour, two-pixel frame, the title word-wrapped and
    // centred, and a short accent bar underneath. The result is cached and
    // gets the same mirrored reflection as real art, so the cover flow fan
    // treats it exactly like a cover. The font is opened at a fixed pixel
    // size relative to the texture (not the screen scale), so a card looks
    // the same on every output resolution.
    SDL_Texture* placeholderCover(uint32_t h, const std::string& title,
                                  const std::string& fontPath, Col face,
                                  Col border, Col accent, Col text) const {
        auto it = phTexCache.find(h);
        if (it != phTexCache.end()) return it->second;

        // Matches the cover flow card box aspect (maxW = 1.35 * maxH).
        const int W = 270, H = 200;
        SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(
            0, W, H, 32, SDL_PIXELFORMAT_ARGB8888);
        if (!surf) return nullptr;
        SDL_FillRect(surf, nullptr,
                     SDL_MapRGBA(surf->format, face.r, face.g, face.b, 255));
        Uint32 borderPx =
            SDL_MapRGBA(surf->format, border.r, border.g, border.b, 255);
        for (int i = 0; i < 2; ++i) {
            int x = 2 + i, y = 2 + i, w = W - 2 * (2 + i), ht = H - 2 * (2 + i);
            SDL_Rect r{x, y, w, 1};
            SDL_FillRect(surf, &r, borderPx);
            r.y = y + ht - 1;
            SDL_FillRect(surf, &r, borderPx);
            r.x = x; r.y = y; r.w = 1; r.h = ht;
            SDL_FillRect(surf, &r, borderPx);
            r.x = x + w - 1; r.y = y;
            SDL_FillRect(surf, &r, borderPx);
        }

        // Title block: word-wrapped, centred, at most four lines.
        std::vector<std::string> lines;
        int blockH = 0;
        if (!fontPath.empty()) {
            if (TTF_Font* f = TTF_OpenFont(fontPath.c_str(), 18)) {
                SDL_Color tc{text.r, text.g, text.b, 255};
                const int maxTextW = W - 32, lineH = 22;
                std::string line;
                size_t pos = 0;
                while (pos <= title.size()) {
                    size_t sp = title.find(' ', pos);
                    std::string word = title.substr(
                        pos, sp == std::string::npos ? std::string::npos
                                                     : sp - pos);
                    std::string cand = line.empty() ? word
                                                    : line + " " + word;
                    int tw = 0, th = 0;
                    if (!line.empty() && TTF_SizeUTF8(f, cand.c_str(), &tw, &th) == 0 &&
                        tw > maxTextW) {
                        lines.push_back(line);
                        line = word;
                    } else {
                        line = cand;
                    }
                    if (sp == std::string::npos) break;
                    pos = sp + 1;
                }
                if (!line.empty()) lines.push_back(line);
                if (lines.size() > 4) {
                    lines.resize(4);
                    lines[3] += "...";
                }
                blockH = (int)lines.size() * lineH;
                int y = (H - blockH) / 2 - 4;
                for (const auto& ln : lines) {
                    if (SDL_Surface* ts = TTF_RenderText_Blended(f, ln.c_str(), tc)) {
                        SDL_Rect dst{(W - ts->w) / 2, y, ts->w, ts->h};
                        SDL_BlitSurface(ts, nullptr, surf, &dst);
                        SDL_FreeSurface(ts);
                    }
                    y += lineH;
                }
                TTF_CloseFont(f);
            }
        }
        // Accent bar: under the title block, or just below the middle when
        // there is no text to anchor it to.
        int barY = blockH > 0 ? (H - blockH) / 2 - 4 + blockH + 2 : H / 2 + 2;
        int barW = W / 3;
        SDL_Rect bar{(W - barW) / 2, barY, barW, 3};
        SDL_FillRect(surf, &bar,
                     SDL_MapRGBA(surf->format, accent.r, accent.g, accent.b, 255));

        SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
        if (tex) SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
        if (tex) {
            int rfW = 0, rfH = 0;
            if (SDL_Texture* reflTex = buildCoverReflection(ren, surf, rfW, rfH)) {
                reflTexCache[h] = reflTex;
                reflTexW[h] = rfW;
                reflTexH[h] = rfH;
            }
            phTexCache[h] = tex;
            phTexW[h] = W;
            phTexH[h] = H;
        }
        SDL_FreeSurface(surf);
        return tex;
    }

    // One kind of art a system offers: its name (shown in the View panel) and the
    // folders it lives in, in the order they should be tried.
    struct ArtSource {
        std::string name;
        std::vector<std::string> dirs;
    };

    // Art folders a system actually has. Scanned once per system and cached so the
    // View panel can list only the kinds that exist on the card.
    static std::vector<ArtSource> scanArtSources(const std::string& romsDir,
                                                 const SystemConfig& sys) {
        std::vector<ArtSource> out;
        const std::string sysDir = joinPath(romsDir, sys.name);
        const std::string coverDir = sys.coverDir.empty() ? "media" : sys.coverDir;

        // "title" is the flat cover in the cover dir; the other kinds are folders
        // inside it (media/marquee) or directly under the system (images/).
        std::vector<std::pair<std::string, std::vector<std::string>>> order;
        if (!sys.artOrder.empty()) {
            for (const auto& t : sys.artOrder) order.push_back({t, {}});
        } else {
            order = artKinds();
        }

        for (const auto& entry : order) {
            std::string name = entry.first;
            std::vector<std::string> subs;
            const auto& kind = std::find_if(artKinds().begin(), artKinds().end(),
                                           [&](const std::pair<std::string, std::vector<std::string>>& k) {
                                               return k.first == name;
                                           });
            if (kind != artKinds().end()) {
                subs = kind->second;
            } else {
                // Not a known kind name: treat it as a literal folder path,
                // e.g. coverStyle = media/marquee, roms
                subs = {name};
                if (name.empty()) subs.clear();
            }

            ArtSource src;
            src.name = name;
            auto addDir = [&](const std::string& d) {
                if (isDirectory(d) && dirHasImage(d)) src.dirs.push_back(d);
            };
            // ES-DE's downloaded_media for this system, when [settings] mediaDir is set
            const std::string esDir = gMediaDir.empty() ? "" : joinPath(gMediaDir, sys.name);
            if (subs.empty()) {
                if (!esDir.empty()) {   // "title": ES-DE's miximages, then its covers
                    addDir(joinPath(esDir, "miximages"));
                    addDir(joinPath(esDir, "covers"));
                }
                addDir(joinPath(sysDir, coverDir));
                addDir(sysDir);
            } else {
                if (!esDir.empty())
                    for (const auto& sub : subs) addDir(joinPath(esDir, sub));
                for (const auto& sub : subs) {
                    std::string a = joinPath(sysDir, joinPath(coverDir, sub));
                    std::string b = joinPath(sysDir, sub);
                    addDir(a);
                    if (b != a) addDir(b);
                }
            }
            if (!src.dirs.empty()) out.push_back(src);
        }
        return out;
    }

    static const std::vector<ArtSource>& artSourcesFor(const std::string& romsDir,
                                                       const SystemConfig& sys) {
        static std::unordered_map<std::string, std::vector<ArtSource>> cache;
        auto it = cache.find(sys.name);
        if (it != cache.end()) return it->second;
        cache[sys.name] = scanArtSources(romsDir, sys);
        return cache[sys.name];
    }

    static std::string findCoverPath(const std::string& romsDir, const SystemConfig& sys,
                                      const std::string& romName) {
        std::string romStem = pathStem(romName);

        // Selected art kind first, then every other kind the system has.
        const auto& sources = artSourcesFor(romsDir, sys);
        std::vector<const ArtSource*> order;
        if (sys.artIndex >= 0 && sys.artIndex < (int)sources.size())
            order.push_back(&sources[sys.artIndex]);
        for (size_t i = 0; i < sources.size(); i++)
            if ((int)i != sys.artIndex) order.push_back(&sources[i]);

        for (const auto& src : order) {
            for (const auto& dir : src->dirs) {
                if (!isDirectory(dir)) continue;
                // Exact names first: ES stores covers as <rom>-image.png / -thumb.png.
                static const char* exts[] = {".png", ".jpg", ".jpeg", ".webp"};
                static const char* suffixes[] = {"", "-image", "-thumb", "-cover"};
                for (auto e : exts)
                    for (auto s : suffixes) {
                        std::string p = joinPath(dir, romStem + s + e);
                        if (fileExists(p)) return p;
                    }
                // Tiered fallback matching (see matchCoverFile in lib.h): normalized
                // equality, containment, then fuzzy bigram similarity.
                std::string m = matchCoverFile(dir, romStem);
                if (!m.empty()) return m;
            }
        }
        return "";
    }

    SDL_Texture* loadCover(const SystemConfig& sys, const std::string& romName) const {
        // For system-level tiles try the console art folders first:
        //   <backgroundsDir>/consoles/<system>.png   (bundled with the app)
        //   <systemArtDir>/<system>/logo.png         (e.g. the EmulationStation
        //                                            theme logos on knulli)
        // Nothing found -> the caller draws the system name as the tile art.
        // Looked up once per title: hits and misses are both cached, and the
        // search below (a fuzzy match against every file in the art folders,
        // thousands with ES-DE's downloaded_media) must not run every frame.
        uint32_t h = fnv1a(sys.name) * 131u + fnv1a(romName);
        {
            auto it = texCache.find(h);
            if (it != texCache.end()) return it->second;  // nullptr results are cached too
        }
        std::string path;
        if (romName == sys.name) {
            const char* exts[] = {".png", ".jpg", ".jpeg", ".webp", ".bmp"};
            if (!backgroundsDir.empty()) {
                for (auto e : exts) {
                    std::string p = joinPath(joinPath(backgroundsDir, "consoles"), sys.name + e);
                    if (fileExists(p)) { path = p; break; }
                }
            }
            if (path.empty()) {
                for (const auto& artRoot : systemArtDirs) {
                    if (artRoot.empty() || !isDirectory(artRoot)) continue;
                    // ES keeps one directory per system: <root>/<system>/logo.png
                    std::string artDir = joinPath(artRoot, sys.name);
                    for (auto e : exts) {
                        std::string p = joinPath(artDir, std::string("logo") + e);
                        if (fileExists(p)) { path = p; break; }
                    }
                    if (path.empty()) {
                        for (auto e : exts) {
                            std::string p = joinPath(artRoot, sys.name + e);
                            if (fileExists(p)) { path = p; break; }
                        }
                    }
                    if (!path.empty()) break;
                }
            }
        }
        // The gamelist names the cover explicitly; trust it before guessing from
        // the file names in the usual art folders.
        if (path.empty() && meta && romName != sys.name) {
            auto mit = meta->find(lower(pathStem(romName)));
            if (mit != meta->end()) path = metaImagePath(romsDir, sys.name, mit->second);
            if (!path.empty() && !fileExists(path)) path.clear();
        }
        if (path.empty()) path = findCoverPath(romsDir, sys, romName);
        if (path.empty()) {
            if (getenv("LAUNCHER_DEBUG")) std::fprintf(stderr, "cover not found for %s\n", romName.c_str());
            texCache[h] = nullptr;  // remember the miss: no re-scan every frame
            return nullptr;
        }
        SDL_Surface* surf = IMG_Load(path.c_str());
        if (!surf) {
            if (getenv("LAUNCHER_DEBUG")) std::fprintf(stderr, "IMG_Load failed: %s (%s)\n", path.c_str(), SDL_GetError());
            texCache[h] = nullptr;  // avoid re-scanning/re-loading a broken cover every frame
            return nullptr;
        }
        surf = clampSurface(surf, 256);  // covers never draw bigger than this (zoomed tiles ~212px)
        SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
        // Upscale/downscale smoothly; the global render hint is nearest ("0"),
        // so set linear filtering per texture to avoid jagged icon edges.
        SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
        int sw = surf->w, sh = surf->h;
        int shW = 0, shH = 0;
        if (SDL_Texture* shadowTex = buildCoverShadow(ren, surf, shW, shH)) {
            shadowTexCache[h] = shadowTex;
            shadowTexW[h] = shW;
            shadowTexH[h] = shH;
        }
        int rfW = 0, rfH = 0;
        if (SDL_Texture* reflTex = buildCoverReflection(ren, surf, rfW, rfH)) {
            reflTexCache[h] = reflTex;
            reflTexW[h] = rfW;
            reflTexH[h] = rfH;
        }
        SDL_FreeSurface(surf);
        if (tex) {
            texCache[h] = tex;
            texW[h] = sw;
            texH[h] = sh;
        }
        return tex;
    }

    void dispose() {
        for (auto& kv : texCache) {
            if (kv.second) SDL_DestroyTexture(kv.second);
        }
        texCache.clear();
        texW.clear();
        texH.clear();
        for (auto& kv : shadowTexCache) {
            if (kv.second) SDL_DestroyTexture(kv.second);
        }
        shadowTexCache.clear();
        shadowTexW.clear();
        shadowTexH.clear();
        for (auto& kv : reflTexCache) {
            if (kv.second) SDL_DestroyTexture(kv.second);
        }
        reflTexCache.clear();
        reflTexW.clear();
        reflTexH.clear();
        for (auto& kv : phTexCache) {
            if (kv.second) SDL_DestroyTexture(kv.second);
        }
        phTexCache.clear();
        phTexW.clear();
        phTexH.clear();
    }
};

// Load background theme images from <backgroundDir>/<name> (extension auto-detected).
// Caches loaded textures by name for reuse across frames/systems.
struct BackgroundLoader {
    SDL_Renderer* ren = nullptr;
    std::string dir;                       // absolute path to the backgrounds folder
    mutable std::unordered_map<std::string, SDL_Texture*> cache;

    void setRenderer(SDL_Renderer* r) { ren = r; }

    static std::string resolveBg(const std::string& dir, const std::string& name) {
        if (name.empty()) return "";
        std::string direct = joinPath(dir, name);
        if (isFile(direct)) return direct;   // name already includes an extension
        const char* exts[] = {".png", ".jpg", ".jpeg", ".webp", ".bmp"};
        for (auto e : exts) {
            std::string p = joinPath(dir, name + e);
            if (isFile(p)) return p;
        }
        return "";
    }

    SDL_Texture* load(const std::string& name) const {
        if (ren == nullptr || name.empty()) return nullptr;
        auto it = cache.find(name);
        if (it != cache.end()) return it->second;
        std::string path = resolveBg(dir, name);
        if (path.empty()) return nullptr;
        SDL_Surface* surf = IMG_Load(path.c_str());
        if (!surf) return nullptr;
        surf = clampSurface(surf, 1024);  // backgrounds are drawn fullscreen once
        SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
        SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
        SDL_FreeSurface(surf);
        if (tex) cache[name] = tex;
        return tex;
    }

    void dispose() {
        for (auto& kv : cache) if (kv.second) SDL_DestroyTexture(kv.second);
        cache.clear();
    }
};

// =================================================================== ui state

// Where the player left a system's rom list: the title that was selected plus the
// scroll position that put it on screen. Kept for the session and written to
// resume.ini under the app directory so a launcher restart comes back to the same
// place instead of the top of the list.
struct Selection {
    int idx = 0;
    int scrollX = 0;
    int scrollY = 0;
    int hSelected = 0;
    int gridCol = 0;
    int gridRow = 0;
    int view = -1;      // 0 = strip, 1 = grid, 2 = list, 3 = cover flow (-1 = never opened)
    int fav = 0;        // 0 = show every title, 1 = only the marked favourites
    int sides = 0;      // cover flow: covers fanned out on each side (0 = the default)
    int flowStyle = 0;  // cover flow: 0 = classic fan, 1 = diagonal carousel
    int wrap = -1;      // -1 = the theme's wrap setting, 0 = off, 1 = on
};
struct AppState {
    enum class Mode { Systems, RomList } mode = Mode::Systems;
    std::vector<std::string> systems;      // directory names in romsDir
    std::vector<std::string> roms;         // rom files on screen (see allRoms)
    std::vector<std::string> allRoms;      // every rom of the open system, unfiltered
    std::unordered_set<std::string> favs;  // "system|rom" for each marked title
    int idx = 0;                           // current selection index
    int sysIdx = 0;                        // index into systems vector (restored on back)

    // Grid view state
    bool gridView = false;
    int gridCols = 3;
    int visibleRows = 2;
    int scrollY = 0;          // row offset for scrolling
    int gridCol = 0;          // current column in grid (0..gridCols-1)
    int gridRow = 0;          // current row in grid (0..visibleRows-1)

    // Systems grid view state (systems screen only, toggled with G)
    bool systemsGrid = false;
    int sysGridScroll = 0;    // first visible row of the systems grid
    int sysGridCol = 0;       // selected column within the visible block
    int sysGridRow = 0;       // selected row within the visible block

    // Horizontal cover art view state
    bool horizontalView = false;
    // Cover flow view: one title at a time, neighbours fanned out to the sides.
    // It rides on the strip's scroll state (scrollX is the first visible slot of
    // the window, scrollAnimX the eased position, the selection the centre slot).
    bool coverFlowView = false;
    int scrollX = 0;          // first visible slot (logical, updated on input; cyclic lists may leave [0, N) until the animation settles)
    int hSelected = 0;        // index within visible range (0..tiles-1, see horizontalLayout)
    // Smooth animation state for horizontal scrolling
    float scrollAnimX = 0.0f; // on-screen scroll position, eases toward scrollX (visual only)
    bool scrollAnimating = false;
    float cfVel = 0.0f;       // cover flow scroll velocity (critically damped spring glide)
    // Tile zoom animation state: eased per-tile zoom factors (see easeTileZoom).
    std::unordered_map<int, float> tileZoom;
    // Subtitle transition for the horizontal view. The selected description is
    // kept in a fixed viewport and crossfades when the selected rom changes.
    float descFade = 1.0f;       // 0..1 transition progress for the new rom
    float descOutFade = 1.0f;    // 0..1 progress of the previous description fading out
    float descDelayLeft = 0.0f;  // seconds still to wait before the new text fades in
    float descScroll = 0.0f;     // px the description window has scrolled up
    float descOldScroll = 0.0f;  // scroll position of the text that is fading out
    float descScrollTimer = 0.0f;
    int descScrollPhase = 0;     // 0 = hold at the top, 1 = scrolling, 2 = hold at the bottom
    std::string descKey;         // key of the description currently fading in
    std::string descText;        // current selected description
    std::string descOldText;     // previous description, fading out
    // Title transition: with stripLabels = selected the rom name is printed in a
    // fixed band at the centre of the strip and crossfades the same way, so it does
    // not slide along with the tiles.
    float titleFade = 1.0f;      // 0..1 transition progress for the new title
    std::string titleKey;        // key of the title currently fading in
    std::string titleText;       // current selected title
    std::string titleOldText;    // previous title, fading out
    // A on a rom asks the main loop to start the game: the launcher keeps the
    // last frame on screen while the emulator runs and comes back to the view
    // when it finishes.
    bool playRequested = false;
    int lastLaunchCode = 0;
    // Short-lived message after a launch that did not run, so a failure is
    // visible on the screen and not only on stdout.
    std::string notice;
    float noticeTime = 0.0f;
    int noticeColor = 0xE0705E;   // red for failures, the highlight colour for the mixer
    // Level notification (knulli-overlay style card). kind: 0 = nothing showing,
    // 1 = volume, 2 = brightness. levelTime counts down the card's remaining life
    // and is refreshed by every press, so a run of steps keeps one card lit;
    // levelAge is how long that same card has been continuously on screen, which
    // is what the fade-in uses (re-pressing must not restart it).
    int levelKind = 0;
    int levelValue = 0;
    bool levelMuted = false;
    float levelTime = 0.0f;
    float levelAge = 0.0f;

    std::string curSystem;                 // selected system name
    std::string baseDir;                   // path to roms dir
    SystemConfig* curSysConfig = nullptr;
    // gamelist.xml metadata for the open system, keyed by lowercased rom stem.
    std::unordered_map<std::string, RomMeta> meta;
    CoverLoader covers;
    BackgroundLoader backgrounds;

    // Marquee scrolling state for truncated ROM names
    struct Marquee {
        int offset = 0;
        float timer = 0;
        int lastIdx = -1;
        enum class State { Waiting, Scrolling, Paused, Resetting } state = State::Waiting;
    } marquee;

    Menu menu;
    // Right-hand View panel (Select) and the layout numbers it edits, keyed by
    // system name; the empty key is the systems screen itself. Missing entries
    // mean "use the theme defaults".
    ViewMenu view;
    std::unordered_map<std::string, ViewSettings> viewCfg;
    // Where the player left each system's rom list, so re-entering a system opens
    // on the title they were on (see Selection and resume.ini below).
    std::unordered_map<std::string, Selection> selBySystem;
    bool resumeDirty = false;
    // Where the previous session left off, read from resume.ini at start-up.
    std::string resumeSystem;
    bool resumeInRoms = false;
    int resumeSysIdx = 0;
    bool resumeSysGrid = false;
    // Pad input is ignored for a moment after an emulator ends: a button held
    // when RetroArch quits would otherwise be read as a launcher press.
    double resumeGrace = 0.0;
    SystemStatus status;      // Wi-Fi / battery / clock shown in the header
};

struct GridGeom {
    LayoutRect area;
    int cols = 3;
    int rows = 2;
};

// gamelist metadata for one rom of the open system, nullptr when the gamelist
// has no entry for it.
static const RomMeta* romMeta(const AppState& st, const std::string& rom) {
    auto it = st.meta.find(lower(pathStem(rom)));
    return it == st.meta.end() ? nullptr : &it->second;
}

// A rom whose name is another rom's name plus a trailing 'h' is a modified cart
// of that game: Neo Geo sets write the hack of 2020bb.zip as 2020bbh.zip. The
// romset alias table labels those "(set 2)" / "(not encrypted)", which
// cleanTitle() drops, so a hack would otherwise read exactly like the cart it is
// based on. The base cart has to be known for the suffix to mean anything: either
// it is on the key, or alias.txt knows its title (kof2003h next to no kof2003.zip).
static bool isHackOf(const std::string& stem, const AppState& st, const AppConfig& cfg) {
    if (stem.size() < 2 || std::tolower((unsigned char)stem.back()) != 'h') return false;
    std::string base = lower(stem.substr(0, stem.size() - 1));
    if (base.empty()) return false;
    for (const auto& r : st.allRoms.empty() ? st.roms : st.allRoms) {
        if (lower(pathStem(r)) == base) return true;
    }
    return resolveRomName(base, cfg.baseDir) != base;
}

// Label for a rom: the name the gamelist carries wins over alias.txt, which
// wins over the file stem (with the romset tags stripped off it). A cart that is
// a hack of another one is named after the game it is based on, with "(hack)" on
// the end: 2020bbh.zip -> "2020 Super Baseball (hack)".
static std::string romLabel(const AppState& st, const std::string& rom, const AppConfig& cfg) {
    std::string stem = pathStem(rom);
    const RomMeta* m = romMeta(st, rom);
    std::string title;
    bool hack = isHackOf(stem, st, cfg);
    if (m && !m->name.empty()) {
        title = m->name;
    } else {
        // A hack is named after the cart it comes from, not its own romset entry,
        // which only tells you which set of the same game it is.
        std::string name = hack ? resolveRomName(stem.substr(0, stem.size() - 1), cfg.baseDir)
                                : resolveRomName(rom, cfg.baseDir);
        if (name == stem) name = prettify(stem);
        title = titleCase(cleanTitle(prettify(name)));
    }
    if (hack && lower(title).find("hack") == std::string::npos) title += " (hack)";
    return title;
}

// Greedy word wrap of `text` to a pixel width, returning at most `maxLines`
// lines and marking a cut with "…". Cached per key so the word widths are
// measured once per selection instead of every frame.
static const std::vector<std::string>& wrappedText(UI& ui, const std::string& key,
                                                   const std::string& text, int maxW,
                                                   int font, int maxLines) {
    static std::unordered_map<uint32_t, std::vector<std::string>> cache;
    // The font size in the key already carries the scale, so a wrap computed at
    // one scale is never reused at another. The text is part of the key too: the
    // crossfade wraps the previous and the new description under the same rom key.
    uint32_t k = fnv1a(key + "\1" + text) * 131u + (uint32_t)maxW * 17u +
                 (uint32_t)font * 7u + (uint32_t)maxLines;
    auto it = cache.find(k);
    if (it != cache.end()) return it->second;

    std::vector<std::string> lines;
    std::string line;
    size_t p = 0;
    while (p < text.size()) {
        size_t q = text.find(' ', p);
        if (q == std::string::npos) q = text.size();
        std::string word = text.substr(p, q - p);
        if (!line.empty() && ui.textW(line + " " + word, font, Face::BODY) > maxW) {
            lines.push_back(line);
            line = word;
        } else {
            line = line.empty() ? word : line + " " + word;
        }
        p = q + 1;
        if ((int)lines.size() >= maxLines) break;
    }
    if (!line.empty()) {
        if ((int)lines.size() < maxLines) lines.push_back(line);
        else lines.back() += "\xe2\x80\xa6";   // "…": the rest is cut off
    }
    return cache[k] = std::move(lines);
}

// The metadata block drawn under the cover in the list view: the
// year/genre/players/rating line, the developer/publisher line, and the
// description wrapped to the width of the cover column. The description lines
// are skipped when the UI switch DESCRIPTIONS is off.
struct MetaBlock {
    std::vector<std::string> lines;
    std::vector<Col> cols;
};

// Wrapping needs the measured width of every word, so the result is cached per
// (system, rom, column width, font size, description on/off) instead of being
// recomputed each frame.
static const MetaBlock& metaBlock(UI& ui, const AppState& st, const std::string& rom,
                                  int metaW, int metaFont, int maxLines, bool descriptions) {
    static std::unordered_map<uint32_t, MetaBlock> cache;
    uint32_t key = ((fnv1a(st.curSystem) * 131u + fnv1a(rom)) * 31u +
                   (uint32_t)metaW * 17u + (uint32_t)metaFont) * 19u +
                   (uint32_t)std::max(0, maxLines);
    if (!descriptions) key = key * 31u + 7u;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;

    MetaBlock b;
    const RomMeta* m = romMeta(st, rom);
    auto push = [&](const std::string& s, Col c) {
        if (!s.empty() && (int)b.lines.size() < maxLines) {
            b.lines.push_back(s);
            b.cols.push_back(c);
        }
    };
    if (m && m->hasInfo()) {
        push(metaSummary(*m), hex(0xE9C467, 210));
        push(metaCredits(*m), hex(0x93a3b4, 170));
        int room = maxLines - (int)b.lines.size();
        if (room > 0 && descriptions) {
            std::string key = st.curSystem + "|" + rom;
            for (const auto& d : wrappedText(ui, key, m->desc, metaW, metaFont, room))
                push(d, hex(0xb9c6d4, 200));
        }
    }
    return cache[key] = std::move(b);
}

// The numbers the View panel edits, for the screen currently on display. The
// empty key is the systems screen; every rom list keeps its own entry.
static ViewSettings& viewSettings(AppState& st) {
    return st.viewCfg[st.mode == AppState::Mode::Systems ? std::string() : st.curSystem];
}

static GridGeom gridGeom(const AppConfig& cfg, const SystemConfig* sys, const ViewSettings& v) {
    GridGeom g;
    g.area = cfg.themeLayout.gridArea;
    g.cols = cfg.themeLayout.gridCols;
    g.rows = cfg.themeLayout.gridRows;
    if (sys) {
        auto it = cfg.systemThemeLayouts.find(sys->name);
        if (it != cfg.systemThemeLayouts.end()) {
            g.area = it->second.gridArea;
            g.cols = it->second.gridCols;
            g.rows = it->second.gridRows;
        }
    }
    // The View panel wins over the theme once the player has set a number.
    if (v.cols > 0) g.cols = v.cols;
    if (v.rows > 0) g.rows = v.rows;
    if (g.cols <= 0) {
        // Cell size follows the panel: a tile wants to be roughly a quarter of
        // the screen tall, and the columns that fit follow from the area width.
        const int gap = 10;
        const int cellW = std::max(60, (int)std::lround(cfg.logicalH * 0.22f));
        g.cols = ((int)g.area.w + gap) / (cellW + gap);
        if (g.cols < 1) g.cols = 1;
        if (g.cols > 6) g.cols = 6;
    }
    if (g.rows <= 0) {
        const int gap = 10;
        const int cellH = std::max(40, (int)std::lround(cfg.logicalH * 0.22f));
        g.rows = ((int)g.area.h + gap) / (cellH + gap);
        if (g.rows < 1) g.rows = 1;
        if (g.rows > 4) g.rows = 4;
    }
    return g;
}

// Grid geometry for the systems view (falls back to the rom grid area when
// sysgrid_* is not configured).
static GridGeom systemsGridGeom(const AppConfig& cfg, const ViewSettings& v) {
    GridGeom g;
    g.area = cfg.themeLayout.sysGridArea;
    g.cols = cfg.themeLayout.sysGridCols;
    g.rows = cfg.themeLayout.sysGridRows;
    if (v.cols > 0) g.cols = v.cols;
    if (v.rows > 0) g.rows = v.rows;
    if (g.cols <= 0) {
        // System cards are a little wider than rom covers.
        const int gap = 12;
        const int cellW = std::max(80, (int)std::lround(cfg.logicalH * 0.26f));
        g.cols = ((int)g.area.w + gap) / (cellW + gap);
        if (g.cols < 2) g.cols = 2;
        if (g.cols > 6) g.cols = 6;
    }
    if (g.rows <= 0) {
        const int gap = 12;
        // System cards are slightly shorter than they are wide.
        const int cellH = std::max(60, (int)std::lround(cfg.logicalH * 0.245f));
        g.rows = ((int)g.area.h + gap) / (cellH + gap);
        if (g.rows < 2) g.rows = 2;
        if (g.rows > 5) g.rows = 5;
    }
    return g;
}

// Tiles that fit in `areaW` when every card keeps its natural width (about 0.42
// of the logical height, the size that makes a card look square). A wider panel
// therefore shows more tiles rather than bigger ones.
static int autoTileCount(int areaW, int gap, int logicalH) {
    int naturalW = std::max(60, (int)std::lround(logicalH * 0.42f));
    int n = (int)std::lround((double)(areaW + gap) / (double)(naturalW + gap));
    return std::clamp(n, 2, 6);
}

// Tiles in the systems strip and its wrap flag, with the View panel override
// taking precedence over the theme.
static int systemsStripTiles(const AppConfig& cfg, AppState& st) {
    const ViewSettings& v = viewSettings(st);
    if (v.tiles > 0) return std::clamp(v.tiles, 1, 8);
    int padX = (int)(cfg.logicalW * 0.02f);
    int n = cfg.themeLayout.horizontalTiles;
    if (n <= 0) {
        const LayoutRect& probe = cfg.themeLayout.horizontalArea;
        int probeW = probe.w > 0 ? (int)probe.w : cfg.logicalW - padX * 2;
        n = autoTileCount(probeW, cfg.themeLayout.horizontalGap, cfg.logicalH);
    }
    return std::clamp(n, 1, 8);
}

static bool systemsStripWrap(const AppConfig& cfg, AppState& st) {
    const ViewSettings& v = viewSettings(st);
    if (v.wrap >= 0) return v.wrap != 0;
    return cfg.themeLayout.horizontalWrap;
}

// Place the horizontal systems strip so `idx` sits in the center slot.
static void centerSystemsStrip(AppState& st, const AppConfig& cfg, int idx) {
    int numTiles = systemsStripTiles(cfg, st);
    bool cyclic = systemsStripWrap(cfg, st);
    int totalItems = (int)st.systems.size();
    if (totalItems <= 0) return;
    int centerSlot = std::min((numTiles - 1) / 2, totalItems - 1);
    if (cyclic && totalItems > numTiles) {
        st.scrollX = idx - centerSlot;
        st.hSelected = centerSlot;
    } else {
        int maxScroll = std::max(0, totalItems - numTiles);
        st.scrollX = std::clamp(idx - centerSlot, 0, maxScroll);
        st.hSelected = idx - st.scrollX;
    }
    st.scrollAnimX = (float)st.scrollX;
    st.scrollAnimating = false;
    st.tileZoom.clear();
}

// Position the systems grid so `idx` is visible, roughly centered vertically.
static void setSystemsGridPos(AppState& st, const AppConfig& cfg, int idx) {
    GridGeom g = systemsGridGeom(cfg, viewSettings(st));
    int totalItems = (int)st.systems.size();
    if (totalItems <= 0) return;
    idx = std::clamp(idx, 0, totalItems - 1);
    int totalRows = (totalItems + g.cols - 1) / g.cols;
    int visibleRows = std::clamp(g.rows, 1, totalRows);
    int rowAbs = idx / g.cols;
    int maxScroll = std::max(0, totalRows - visibleRows);
    st.sysGridScroll = std::clamp(rowAbs - (visibleRows - 1) / 2, 0, maxScroll);
    st.sysGridRow = rowAbs - st.sysGridScroll;
    st.sysGridCol = idx % g.cols;
    st.idx = idx;
}

// Folders that hold art rather than games, so a one-folder-per-game set is not
// mistaken for a rom.
static bool isArtDir(const std::string& name) {
    static const char* artDirs[] = {"media", "image", "images", "snap", "snaps", "screenshots",
                                    "box", "boxes", "boxart", "boxarts", "marquee", "marquees",
                                    "cart", "carts", "cartridges", "wheel", "logo", "logos",
                                    "video", "videos", "titles"};
    std::string n = lower(name);
    for (auto d : artDirs) if (n == d) return true;
    return false;
}

// The clip a rom's video preview plays, "" when it has none. KNULLI/ES keep
// them as <system>/videos/<stem>-video.mp4; ES-DE-style collections put them
// in media/videos (a sibling of the cover dir - KNULLI ships cover_dir =
// media/images, so that path is not derivable from coverDir alone); a plain
// <stem>.mp4 in the video or cover directory is accepted too, so
// hand-assembled collections work. Exact stem matches only - the scraped
// names come from the rom names.
static std::string findVideoClip(const std::string& romsDir, const SystemConfig& sys,
                                 const std::string& romName) {
    const std::string stem = pathStem(romName);
    if (stem.empty()) return "";
    const std::string sysDir = joinPath(romsDir, sys.name);
    const std::string coverDir = sys.coverDir.empty() ? "media" : sys.coverDir;
    const std::string dirs[] = {
        joinPath(sysDir, "videos"),
        joinPath(joinPath(sysDir, coverDir), "videos"),
        joinPath(sysDir, "media/videos"),
        joinPath(sysDir, coverDir),
        sysDir};
    for (const std::string& d : dirs) {
        std::string p = joinPath(d, stem + "-video.mp4");
        if (isFile(p)) return p;
        p = joinPath(d, stem + ".mp4");
        if (isFile(p)) return p;
    }
    return "";
}

static bool extMatches(const std::string& ext, const std::vector<std::string>& valid) {
    for (auto& v : valid) if (ciEq(ext, v)) return true;
    return false;
}

static std::vector<std::string> getRoms(const std::string& path, const SystemConfig& cfg) {
    auto entries = listDir(path);
    std::vector<std::string> res;
    for (auto &e: entries) {
        if (isHidden(e)) continue;
        std::string ext = pathExt(e);
        if (isFile(joinPath(path, e))) {
            if (extMatches(ext, cfg.extensions)) res.push_back(e);
        }
    }
    // Some sets keep one folder per game (PSX dumps with .img/.ccd/.sub, for
    // instance). When nothing matched at the top level, look one level down and
    // take the first rom in each game folder, in the order the extensions are
    // configured so a .img wins over the .cue that points at it.
    if (res.empty()) {
        for (auto& e : entries) {
            if (isHidden(e) || isArtDir(e)) continue;
            std::string sub = joinPath(path, e);
            if (!isDirectory(sub)) continue;
            for (auto& validExt : cfg.extensions) {
                bool found = false;
                for (auto& f : listDir(sub)) {
                    if (isHidden(f) || !isFile(joinPath(sub, f))) continue;
                    if (ciEq(pathExt(f), validExt)) {
                        res.push_back(e + "/" + f);
                        found = true;
                        break;
                    }
                }
                if (found) break;
            }
        }
    }
    std::sort(res.begin(), res.end(), [&cfg](const std::string& a, const std::string& b) {
        return ciCompare(pathStem(a), pathStem(b)) < 0;
    });
    return res;
}

static std::vector<std::string> getSystems(const std::string& romsDir, const SystemMap& sysMap) {
    std::vector<std::string> res;
    for (auto& [name, cfg] : sysMap) {
        std::string sysPath = joinPath(romsDir, name);
        if (isDirectory(sysPath)) {
            std::vector<std::string> roms = getRoms(sysPath, cfg);
            if (!roms.empty()) {
                res.push_back(name);
            }
        }
    }
    std::sort(res.begin(), res.end());
    return res;
}

// =================================================================== scene

struct Scene {
    float time = 0;
    float tx = 320, ty = 240;  // target position
    float x = 320, y = 240;    // smoothed position
    float pulse = 0;           // select feedback
    float hue = 210;
};

static void updateScene(Scene& s, const InputFrame& in, double dt) {
    s.time += (float)dt;
    if (in.any()) {
        s.tx += in.dx * 240.0f * (float)dt;
        s.ty += in.dy * 240.0f * (float)dt;
    } else {
        s.tx += std::sin(s.time * 0.6f) * 14.0f * (float)dt;
        s.ty += std::cos(s.time * 0.43f) * 14.0f * (float)dt;
    }
    s.tx = (float)clampd(s.tx, 24, 616);
    s.ty = (float)clampd(s.ty, 24, 456);
    s.x = (float)damp(s.x, s.tx, 8.0, dt);
    s.y = (float)damp(s.y, s.ty, 8.0, dt);
    s.pulse = (float)damp(s.pulse, in.select ? 1.0 : 0.0, 12.0, dt);
    s.hue = std::fmod(s.hue + 14.0 * dt, 360.0);
}

// Procedural fallback background: a smooth vertical gradient.
static void drawGradient(SDL_Renderer* ren, int W, int H, Col top, Col bot) {
    if (!ren) return;
    // Opaque rows: a plain fill. Left in blend mode, the software renderer
    // blends every pixel of the screen for nothing (half a frame's time on a
    // handheld with no GPU).
    SDL_BlendMode was = SDL_BLENDMODE_BLEND;
    SDL_GetRenderDrawBlendMode(ren, &was);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    SDL_Rect rc{0, 0, W, 1};
    for (int y = 0; y < H; y++) {
        double t = H > 1 ? (double)y / (double)(H - 1) : 0.0;
        Col c = lerpCol(top, bot, t);
        rc.y = y;
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, 255);
        SDL_RenderFillRect(ren, &rc);
    }
    SDL_SetRenderDrawBlendMode(ren, was);
}

static void drawScene(SDL_Renderer* ren, const AppConfig& cfg, const Scene& s, const InputFrame& in) {
    const int W = cfg.logicalW, H = cfg.logicalH;

    // Only dots and orb (background gradient is handled in drawUI)
    SDL_SetRenderDrawColor(ren, 140, 160, 190, 18);
    for (int gx = 16; gx < W; gx += 32)
        for (int gy = 16; gy < H; gy += 32)
            SDL_RenderDrawPoint(ren, gx, gy);

    float rad = 14.0f + 12.0f * s.pulse;
    for (int i = 4; i >= 1; i--) {
        float rr = rad + i * 7.0f;
        Col c = hsl(s.hue, 0.5, 0.6);
        c.a = (Uint8)(34 - i * 6);
        SDL_Rect rc{(int)(s.x - rr), (int)(s.y - rr), (int)(rr * 2 + 1), (int)(rr * 2 + 1)};
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
        SDL_RenderDrawRect(ren, &rc);
    }

    Col oc = hsl(s.hue, 0.55, 0.5 + 0.2 * s.pulse);
    SDL_Rect orb{(int)(s.x - rad), (int)(s.y - rad), (int)(rad * 2 + 1), (int)(rad * 2 + 1)};
    SDL_SetRenderDrawColor(ren, oc.r, oc.g, oc.b, 255);
    SDL_RenderFillRect(ren, &orb);

    if (in.back) {
        SDL_Rect full{0, 0, W, H};
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 70);
        SDL_RenderFillRect(ren, &full);
    }
}

// =================================================================== draw ui

// Horizontal view layout (per-system theme first): the strip area, how many covers
// are visible (hlist_tiles, or auto-fit to the area width when 0) and whether the
// list wraps around. Shared by drawUI and updateUI so both agree on scroll limits.
struct HorizontalLayout {
    LayoutRect area;
    int tiles = 0;
    bool wrap = true;
    int gap = 25;
};

static HorizontalLayout horizontalLayout(const AppConfig& cfg, const SystemConfig* sys,
                                         const ViewSettings& v) {
    HorizontalLayout hl{cfg.themeLayout.horizontalArea, cfg.themeLayout.horizontalTiles,
                        cfg.themeLayout.horizontalWrap, cfg.themeLayout.horizontalGap};
    if (sys) {
        auto sysIt = cfg.systemThemeLayouts.find(sys->name);
        if (sysIt != cfg.systemThemeLayouts.end()) {
            hl.area = sysIt->second.horizontalArea;
            hl.tiles = sysIt->second.horizontalTiles;
            hl.wrap = sysIt->second.horizontalWrap;
            hl.gap = sysIt->second.horizontalGap;
        }
    }
    // The View panel wins over the theme once the player has set a number.
    if (v.tiles > 0) hl.tiles = v.tiles;
    if (v.wrap >= 0) hl.wrap = v.wrap != 0;
    if (hl.tiles <= 0) hl.tiles = autoTileCount((int)hl.area.w, hl.gap, cfg.logicalH);
    hl.tiles = std::clamp(hl.tiles, 1, 8);
    hl.gap = std::max(0, hl.gap);
    return hl;
}

// The strip only scrolls cyclically when wrapping is on and there are more roms than
// tiles; a list that fits on screen can't scroll, so its highlight moves instead.
static bool horizontalCyclic(const HorizontalLayout& hl, int totalItems) {
    return hl.wrap && totalItems > hl.tiles;
}

// Cover flow layout. Same strip area as the horizontal view, so the numbers come
// from the area rather than from a tile count. `sides` is how many covers are
// fanned out on either side of the selected one.
//
// The fan is a perspective one, like the reference coverflow: the selected card
// faces the viewer, and the neighbours are turned away around their vertical axis
// and pushed back in depth. Each card uses the same textured box, so there is no
// 2D scaling - the perspective alone makes the side cards read as smaller and
// further back. The fan runs on the strip's scroll state (scrollX is the first
// slot, scrollAnimX the eased position) and the selection is always the middle
// slot.
// The cover flow motion eases its turn/depth/dim with a smoothstep ramp so a
// cover glides through its whole approach instead of snapping into place: 0 at
// `a`, 1 at `b`, S-curved (soft start, soft finish) between.
static float flowRamp(float x, float a, float b) {
    float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct CoverFlowGeom {
    LayoutRect area;
    int sides = 2;         // covers on each side of the centre
    bool wrap = true;
    int maxW = 0;          // box the covers are scaled into (aspect applied after)
    int maxH = 0;          // box height the covers stand in
    int hintReserve = 0;   // vertical space left for the hint bar at the bottom
    int bandTop = 0;       // y the fan starts at - just under the header
    int captionY = 0;      // y of the title line under the fan
    int reflH = 0;         // height of the mirrored reflection under the fan
    float centerGap = 0.0f;   // horizontal offset of the first neighbour
    float stackSpacing = 0.0f; // extra horizontal offset of every card beyond it
    float rotation = 0.0f;     // degrees a side card is turned around its vertical axis
    int persp = 1000;          // CSS-style perspective distance
    float recede = 220.0f;     // depth a cover settles back to once it is off-centre
    float turnSpan = 0.5f;     // fraction of a slot over which the turn/recede/dim finish
    int sideBright = 128;      // brightness of the side covers at rest (0..255)
    float speed = 7.0f;        // spring natural frequency of the slide (critically damped)
};

static CoverFlowGeom coverFlowGeom(const AppConfig& cfg, const SystemConfig* sys,
                                   const ViewSettings& v) {
    CoverFlowGeom g;
    g.area = cfg.themeLayout.horizontalArea;
    g.wrap = cfg.themeLayout.horizontalWrap;
    if (sys) {
        auto it = cfg.systemThemeLayouts.find(sys->name);
        if (it != cfg.systemThemeLayouts.end()) {
            g.area = it->second.horizontalArea;
            g.wrap = it->second.horizontalWrap;
        }
    }
    if (v.sides > 0) g.sides = std::clamp(v.sides, 1, 4);
    if (v.wrap >= 0) g.wrap = v.wrap != 0;

    // The strip's bottom margin is where the description would sit; the caption
    // takes that band instead, so the fan only has to clear the hint bar at the
    // very bottom of the screen. (Text height is approximated from the font size
    // here so the layout helpers do not need the UI object.)
    int hintFont = clampi(fontPx(cfg, 0.024, cfg.chromeScale), 10, 20);
    g.hintReserve = hintFont + clampi((int)(cfg.logicalH * 0.03f), 6, 20);

    // The header is one shallow row - the system name on the left, the position line
    // and the view name on the right - and the fan starts a few pixels under it.
    // ui.text draws a line box a little taller than the font size, hence 1.25.
    int headerFont = headerFontPx(cfg);
    int headerBottom = (int)(cfg.logicalH * 0.02f)
                       + (int)std::lround(headerFont * 1.25f) + 3;   // a few px of margin
    g.bandTop = std::min((int)g.area.y, headerBottom);

    // The caption line at the bottom of the screen, below the reflection. The fan
    // gets everything between the header and the caption (plus a little breathing
    // room); the covers are capped so the center card never fills the whole panel.
    int titleFont = clampi(fontPx(cfg, 0.052, cfg.titleScale), 12, 26);
    int titleBand = titleFont + 6;
    int available = (int)cfg.logicalH - g.hintReserve - g.bandTop;
    g.maxH = std::min(std::max(40, available - titleBand - 8), 300);
    // Shrink the covers until the reflection and the caption fit above the hint
    // bar. The reflection height is the [coverflow] reflection fraction of the
    // cover height (0 = no reflection).
    const float reflFrac = cfg.cflow.reflection;
    for (int i = 0; i < 12; ++i) {
        int reflH = (int)std::lround(g.maxH * reflFrac);
        if (g.bandTop + g.maxH + reflH + 6 + titleFont <= (int)cfg.logicalH - g.hintReserve) break;
        g.maxH -= 8;
    }
    g.maxW = std::max(40, (int)std::lround(g.maxH * 1.35f));
    g.reflH = (int)std::lround(g.maxH * reflFrac);
    g.captionY = g.bandTop + g.maxH + g.reflH + 6;
    if (g.captionY + titleFont > (int)cfg.logicalH - g.hintReserve)
        g.captionY = (int)cfg.logicalH - g.hintReserve - titleFont;
    if (g.captionY < g.bandTop + g.maxH + g.reflH + 2)
        g.captionY = g.bandTop + g.maxH + g.reflH + 2;

    // The reference three-piece fan: the neighbour is offset centerGap out, each
    // cover beyond it stacks stackSpacing further, and it turns rotation degrees
    // around its vertical axis with perspective pushed in depth. All four plus
    // the turn span, the side brightness and the slide speed come from the
    // [coverflow] section of theme.ini (defaults when unset).
    g.centerGap = (float)g.maxW * cfg.cflow.centerGap;
    g.rotation = cfg.cflow.rotation;
    g.persp = cfg.cflow.perspective;
    g.recede = cfg.cflow.recede;
    g.turnSpan = cfg.cflow.turnSpan;
    g.sideBright = cfg.cflow.sideBrightness;
    g.speed = cfg.cflow.speed;

    // Fit the stack to the area. centerGap stays fixed; stackSpacing is solved so
    // the outer edge of the `sides`-th side cover lands at the area's edge minus a
    // small margin, using the same projection the draw uses. At rest a side cover
    // is fully turned (yaw = rotation) and fully receded (depth = -recede), so the
    // solve uses that rest pose. This makes SIDES actually control how many covers
    // fit: more sides pack the stack tighter, fewer spread it, and the outermost
    // visible cover always stops just inside the clip instead of running off-screen.
    if (g.sides >= 2) {
        const float halfW = (float)g.maxW / 2.0f;
        const float cosY = std::cos(g.rotation * (float)M_PI / 180.0f);
        const float sinY = std::sin(g.rotation * (float)M_PI / 180.0f);
        // Rest pose of a side cover: outer edge is its lx = +halfW corner.
        const float zpOuter = -halfW * sinY - g.recede;
        const float scaleOuter = (float)g.persp / ((float)g.persp - zpOuter);
        const float cx = (float)g.area.x + (float)g.area.w / 2.0f;
        const float margin = 8.0f;
        const float targetPx = (float)g.area.x + (float)g.area.w - margin;
        // cx + (halfW*cosY + xOff)*scaleOuter == targetPx  ->  solve for xOff.
        const float xOffOuter = (targetPx - cx) / scaleOuter - halfW * cosY;
        // The sides-th cover sits at xOff = centerGap + (sides-1)*stackSpacing.
        float spacing = (xOffOuter - g.centerGap) / (float)(g.sides - 1);
        // Never push a cover outward past the solved fit (that would clip it); a
        // very narrow area simply packs the stack tighter.
        g.stackSpacing = std::max(spacing, 0.0f);
    } else {
        g.stackSpacing = g.centerGap;   // sides == 1: only the first neighbour shows
    }
    return g;
}

// ================================================================== status
// Header read-outs: Wi-Fi, Bluetooth, battery and the clock. Wi-Fi and battery
// come from sysfs, Bluetooth from the KNULLI system config, so nothing extra is
// needed on the device; config.ini's [status] section (or --battery/--wifi/--bt
// on the command line) can force the values, which is how the widgets are tested
// on boards that have no battery or wireless hardware.

static std::string readTokenFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) return "";
    std::string s;
    f >> s;  // sysfs entries are a single token
    return trim(s);
}

static int readNumberFile(const std::string& path) {
    std::string s = readTokenFile(path);
    if (s.empty()) return -1;
    return std::atoi(s.c_str());
}

// knulli boards expose the cell under /sys/class/power_supply/<name> with type
// "Battery". Newer kernels have capacity (already a percentage), older ones
// only charge_now/charge_full.
static bool readBattery(int& percent, bool& charging) {
    for (const auto& name : listDir("/sys/class/power_supply")) {
        std::string dir = joinPath("/sys/class/power_supply", name);
        if (lower(readTokenFile(joinPath(dir, "type"))).find("battery") == std::string::npos)
            continue;
        int cap = readNumberFile(joinPath(dir, "capacity"));
        if (cap < 0) {
            int now = readNumberFile(joinPath(dir, "charge_now"));
            int full = readNumberFile(joinPath(dir, "charge_full"));
            if (now >= 0 && full > 0) cap = (int)((double)now * 100.0 / (double)full + 0.5);
        }
        if (cap < 0) continue;
        percent = clampi(cap, 0, 100);
        charging = lower(readTokenFile(joinPath(dir, "status"))).find("charg") != std::string::npos;
        return true;
    }
    return false;
}

// A wireless interface is "connected" when it reports operstate up or a carrier.
// Boards without Wi-Fi have no wlan interface at all, so this stays false.
static bool readWifi(std::string& iface) {
    for (const auto& name : listDir("/sys/class/net")) {
        std::string l = lower(name);
        if (l.find("wlan") == std::string::npos && l.find("wifi") == std::string::npos)
            continue;
        std::string dir = joinPath("/sys/class/net", name);
        std::string state = lower(readTokenFile(joinPath(dir, "operstate")));
        int carrier = readNumberFile(joinPath(dir, "carrier"));
        if (state == "up" || carrier == 1) {
            iface = name;
            return true;
        }
        if (iface.empty()) iface = name;
    }
    return false;
}

// Bluetooth is not sysfs-visible on every board (the a133 images have no
// /sys/class/bluetooth at all), so the state comes from the same key KNULLI's
// own tooling toggles: controllers.bluetooth.enabled in the system config.
// The file (or the key) is missing off-KNULLI -> -1 -> the header hides the
// glyph, same policy as the Wi-Fi/battery widgets.
static int readBluetooth() {
    auto ini = parseIni("/userdata/system/knulli.conf");
    auto sec = ini.find("");
    if (sec == ini.end()) return -1;
    auto found = sec->second.find("controllers.bluetooth.enabled");
    if (found == sec->second.end()) return -1;
    return std::atoi(found->second.c_str()) != 0 ? 1 : 0;
}

static std::string currentClock() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
    return std::string(buf);
}

// Once a second is plenty: the sysfs reads are cheap but 60x/s is pointless.
static void refreshStatus(SystemStatus& s, const AppConfig& cfg) {
    static Uint64 last = 0;
    Uint64 now = SDL_GetTicks();
    if (last != 0 && now - last < 1000) return;
    last = now;
    s.clock = currentClock();
    if (cfg.statusWifi >= 0) {
        s.wifi = cfg.statusWifi != 0;
        s.wifiName = cfg.wifiInterface;
    } else {
        s.wifi = readWifi(s.wifiName);
        if (!cfg.wifiInterface.empty()) s.wifiName = cfg.wifiInterface;
    }
    if (cfg.statusBattery >= 0) {
        s.battery = cfg.statusBattery;
        s.charging = false;
    } else if (!readBattery(s.battery, s.charging)) {
        s.battery = -1;
    }
    s.bt = cfg.statusBt >= 0 ? cfg.statusBt : readBluetooth();
    if (getenv("LAUNCHER_DEBUG")) {
        std::string bat = s.battery < 0 ? "none" : std::to_string(s.battery) + "%";
        std::string iface = s.wifiName.empty() ? "" : " (" + s.wifiName + ")";
        std::string bt = s.bt < 0 ? "none" : (s.bt == 1 ? "on" : "off");
        std::fprintf(stderr, "status: wifi=%s%s battery=%s%s bt=%s\n",
                     s.wifi ? "up" : "down", iface.c_str(), bat.c_str(),
                     s.charging ? " charging" : "", bt.c_str());
    }
}

// Colour for the battery widget: green above 60, amber above 20, red below.
static Col batteryColor(int percent) {
    if (percent < 0) return hex(0x8b98a6, 130);
    if (percent >= 60) return hex(0x5fd47f, 230);
    if (percent >= 20) return hex(0xe9b54c, 230);
    return hex(0xe0544f, 230);
}

static void drawThickLine(UI& ui, int x0, int y0, int x1, int y1, Col c, int thickness) {
    if (thickness <= 1) {
        ui.line(x0, y0, x1, y1, c);
        return;
    }

    double dx = (double)x1 - x0;
    double dy = (double)y1 - y0;
    double len = std::sqrt(dx * dx + dy * dy);

    // Offset the stroke symmetrically around the path. Offsetting to one side
    // only makes parallel edges disagree: the battery outline's top edge then
    // drops its ink inside the box while the bottom edge drops it outside, so
    // the two ends of the same shape look different.
    int start = -(thickness / 2);

    if (len < 1.0) {
        ui.rect(x0 + start, y0 + start, thickness, thickness, c);
        return;
    }

    double nx = -dy / len;
    double ny = dx / len;

    for (int t = 0; t < thickness; t++) {
        double o = start + t;
        int ox = (int)std::lround(nx * o);
        int oy = (int)std::lround(ny * o);
        ui.line(x0 + ox, y0 + oy, x1 + ox, y1 + oy, c);
    }
}

static void drawFilledCircle(UI& ui, int cx, int cy, int r, Col c) {
    if (r <= 0) return;

    if (r == 1) {
        ui.rect(cx, cy, 1, 1, c);
        return;
    }

    for (int dy = -r; dy <= r; dy++) {
        double span = std::sqrt((double)r * r - (double)dy * dy);
        int half = std::max(0, (int)std::floor(span));
        ui.line(cx - half, cy + dy, cx + half, cy + dy, c);
    }
}

// Five-pointed star, the badge a title gets when it is marked with SELECT + D.
// Filled by scanline: only the marked tiles are drawn, so the cost is a handful
// of thin rects per marked tile per frame.
static void drawStar(UI& ui, int cx, int cy, int r, Col c) {
    if (r < 2) return;
    double pts[10][2];
    for (int i = 0; i < 10; i++) {
        double a = -1.5707963267948966 + i * 0.6283185307179586;   // point up, 36 deg steps
        double rad = (i % 2 == 0) ? (double)r : r * 0.382;
        pts[i][0] = cx + rad * std::cos(a);
        pts[i][1] = cy + rad * std::sin(a);
    }
    for (int y = cy - r; y <= cy + r; y++) {
        double sy = y + 0.5;
        double xs[10];
        int n = 0;
        for (int i = 0; i < 10; i++) {
            int j = (i + 1) % 10;
            double y0 = pts[i][1], y1 = pts[j][1];
            if ((y0 <= sy) == (y1 <= sy)) continue;
            double t = (sy - y0) / (y1 - y0);
            xs[n++] = pts[i][0] + t * (pts[j][0] - pts[i][0]);
        }
        for (int i = 1; i < n; i++) {          // n <= 10: a small insertion sort beats std::sort
            double v = xs[i];
            int j = i - 1;
            while (j >= 0 && xs[j] > v) { xs[j + 1] = xs[j]; --j; }
            xs[j + 1] = v;
        }
        for (int i = 0; i + 1 < n; i += 2) {
            int x0 = (int)std::floor(xs[i] + 0.5);
            int x1 = (int)std::floor(xs[i + 1] - 0.5);
            if (x0 <= x1) ui.rect(x0, y, x1 - x0 + 1, 1, c);
        }
    }
}

// Wi-Fi glyph: a dot plus two arcs. SDL has no arc primitive, and stroking
// short polyline segments left the curves stair-stepped at status-bar size -
// thin 1-2 px lines have no room to hide the jaggies. So the glyph is drawn
// with per-pixel coverage instead: each pixel's alpha is the fraction of its
// area the shape covers (4x4 subsamples), and the renderer's alpha blending
// turns that into smooth edges. Coordinates follow the pixel convention -
// pixel (px, py) spans [px, px+1) x [py, py+1).
static void drawWifiGlyph(UI& ui, int x, int y, int w, int h, Col c) {
    // Drawn at output (physical) resolution, not logical: with a scaled
    // logical viewport the renderer rasterises each 1-logical-px quad on the
    // output grid, so AA coverage baked at logical size would land as chunky
    // blocks. Switching to physical coordinates (the same pattern as
    // UI::clearFull) lets the subsampled coverage resolve per output pixel.
    SDL_Renderer* ren = ui.ren;
    int lw = 0, lh = 0, ow = 0, oh = 0;
    SDL_RenderGetLogicalSize(ren, &lw, &lh);
    SDL_GetRendererOutputSize(ren, &ow, &oh);
    bool phys = lw > 0 && lh > 0 && ow > 0 && oh > 0;
    double sx = 1.0, sy = 1.0;
    if (phys) {
        sx = (double)ow / lw;
        sy = (double)oh / lh;
        SDL_RenderSetLogicalSize(ren, 0, 0);
    }
    x = (int)std::lround(x * sx);
    y = (int)std::lround(y * sy);
    w = std::max(1, (int)std::lround(w * sx));
    h = std::max(1, (int)std::lround(h * sy));

    constexpr int SS = 4;                          // subsamples per axis
    const double cx = x + w / 2.0;
    const int stroke = std::max(2, h / 7);         // a touch thicker than before
    const double halfT = stroke / 2.0;
    const double dotR = std::max(2.0, h / 8.0);
    const double dotCY = y + h - dotR - 1.0;       // dot sits at the box bottom
    // The arcs stay inside the box: the top arc's outer edge meets the top row.
    const double outerR = dotCY - y - halfT - 0.5;
    const double innerR = std::max(dotR + stroke + 1.0, outerR * 0.6);

    // A slightly wider arc angle reads as a Wi-Fi glyph better than a
    // quarter-circle at small sizes.
    const double a0 = M_PI / 6.0;                  // 30 deg .. 150 deg sweep
    const double a1 = 5.0 * M_PI / 6.0;
    const double dotR2 = dotR * dotR;
    const double outLim2 = (outerR + halfT + 1.0) * (outerR + halfT + 1.0);

    for (int py = y; py < y + h; py++) {
        for (int px = x; px < x + w; px++) {
            int cov = 0;
            for (int sy = 0; sy < SS; sy++) {
                double fy = py + (sy + 0.5) / SS;
                for (int sx = 0; sx < SS; sx++) {
                    double fx = px + (sx + 0.5) / SS;
                    double dx = fx - cx;
                    double dy = dotCY - fy;        // y-up towards the arcs
                    double d2 = dx * dx + dy * dy;
                    bool on = d2 <= dotR2;
                    if (!on && dy > 0.0 && d2 <= outLim2) {
                        double ang = std::atan2(dy, dx);
                        if (ang >= a0 && ang <= a1) {
                            double d = std::sqrt(d2);
                            on = std::fabs(d - innerR) <= halfT ||
                                 std::fabs(d - outerR) <= halfT;
                        }
                    }
                    if (on) cov++;
                }
            }
            if (cov) {
                Col pc = c;
                pc.a = (Uint8)((int)c.a * cov / (SS * SS));
                ui.rect(px, py, 1, 1, pc);
            }
        }
    }
    if (phys) SDL_RenderSetLogicalSize(ren, lw, lh);
}

static void drawRoundedOutline(UI& ui, int x, int y, int w, int h, Col c, int r, int thickness) {
    if (w <= 0 || h <= 0) return;

    r = std::min(r, std::min(w, h) / 2);
    if (r <= 1 || w <= 3 || h <= 3) {
        ui.frame(x, y, w, h, c, std::max(1, thickness));
        return;
    }

    // Segments run counter-clockwise (screen coords, y down) so that an even
    // thickness stroke - which drawThickLine biases against its normal - lands
    // inside the nominal rect on every side. With mixed directions the top
    // edge dropped its ink inside the box while the bottom edge dropped it
    // outside, and the shape read as lopsided.
    drawThickLine(ui, x + w - r - 1, y, x + r, y, c, thickness);                 // top    R->L
    drawThickLine(ui, x + r, y, x, y + r, c, thickness);                         // top-left
    drawThickLine(ui, x, y + r, x, y + h - r - 1, c, thickness);                 // left   T->B
    drawThickLine(ui, x, y + h - r - 1, x + r, y + h - 1, c, thickness);         // bottom-left
    drawThickLine(ui, x + r, y + h - 1, x + w - r - 1, y + h - 1, c, thickness); // bottom L->R
    drawThickLine(ui, x + w - r - 1, y + h - 1, x + w - 1, y + h - r - 1, c, thickness); // bottom-right
    drawThickLine(ui, x + w - 1, y + h - r - 1, x + w - 1, y + r, c, thickness); // right  B->T
    drawThickLine(ui, x + w - 1, y + r, x + w - r - 1, y, c, thickness);         // top-right
}

static void drawRoundedFill(UI& ui, int x, int y, int w, int h, Col c) {
    if (w <= 0 || h <= 0) return;

    int r = std::min(2, std::min(w, h) / 2);
    if (r <= 1) {
        ui.rect(x, y, w, h, c);
        return;
    }

    for (int yy = y; yy < y + h; yy++) {
        int x0 = x;
        int x1 = x + w - 1;

        int distTop = yy - y;
        int distBottom = y + h - 1 - yy;

        if (distTop < r) {
            int cut = r - distTop;
            x0 += cut;
            x1 -= cut;
        } else if (distBottom < r) {
            int cut = r - distBottom;
            x0 += cut;
            x1 -= cut;
        }

        if (x0 <= x1) ui.line(x0, yy, x1, yy, c);
    }
}

// Bluetooth glyph: the rune, five thick strokes in the logo's proportions -
// two diagonals crossing the vertical stem at its midpoint, plus the two short
// legs. Thick lines like the rest of the status cluster so it reads at header
// size; drawn in logical units like the battery glyph.
static void drawBtGlyph(UI& ui, int x, int y, int w, int h, Col c) {
    int stroke = std::max(2, h / 8);
    double inset = stroke / 2.0 + 0.5;   // keep the thick strokes inside the box
    double x0 = x + inset, x1 = x + w - inset;
    double y0 = y + inset, y1 = y + h - inset;
    auto px = [&](double fx) { return (int)std::lround(x0 + (x1 - x0) * fx); };
    auto py = [&](double fy) { return (int)std::lround(y0 + (y1 - y0) * fy); };
    // Normalised logo path: (0,.261) (1,.757) (.489,1) (.489,0) (1,.25) (0,.739)
    drawThickLine(ui, px(0), py(0.261), px(1), py(0.757), c, stroke);
    drawThickLine(ui, px(1), py(0.757), px(0.489), py(1), c, stroke);
    drawThickLine(ui, px(0.489), py(1), px(0.489), py(0), c, stroke);
    drawThickLine(ui, px(0.489), py(0), px(1), py(0.25), c, stroke);
    drawThickLine(ui, px(1), py(0.25), px(0), py(0.739), c, stroke);
}

// Battery glyph: thick rounded outline, terminal nub, and a rounded charge bar.
// The outline is neutral so the coloured level inside is easy to read.
static void drawBatteryGlyph(UI& ui, int x, int y, int w, int h, int percent, Col fill, Col border) {
    int corner = std::max(1, std::min(2, h / 6));
    int strokeW = std::max(2, h / 8);
    // The nub stays inside the glyph's width so the layout's batW budget holds
    // and the percent text never collides with it.
    int nubW = std::max(2, w / 7);
    int nubH = std::max(3, h / 3);
    int bodyW = w - nubW - 1;

    drawRoundedOutline(ui, x, y, bodyW, h, border, corner, strokeW);
    ui.rect(x + bodyW, y + (h - nubH) / 2, nubW, nubH, border);

    if (percent < 0) return;

    int inset = std::max(3, strokeW + 1);
    int maxFillW = std::max(1, bodyW - 2 * inset);
    int fillW = std::max(1, (int)((double)maxFillW * percent / 100.0 + 0.5));
    int fillH = std::max(1, h - 2 * inset);
    drawRoundedFill(ui, x + inset, y + inset, fillW, fillH, fill);
}

// ---------------------------------------------------------------- level card
// knulli-overlay's volume/brightness notification: a rounded card with an icon,
// segment bars that fill from the bottom, and the value as a percentage. The
// proportions are the overlay's own (ov_layout.c), so the panel reads the same
// here as it does in knulli-overlay; the ink is the launcher's accent/hint
// colour and the card is the launcher's card colour.

static const double kCardAspect = 71.0 / 145.0;   // width / height
static const double kCardH = 0.255;               // of sqrt(w * h)
static const double kCardMaxH = 0.45;
static const double kCardMaxW = 0.22;
static const double kCardRadius = 0.085;          // of panel width
static const double kCardBorder = 0.014;          // of panel width
static const double kEdgeMix = 0.62;              // hairline: ink pulled to card
static const double kIconW = 0.338, kIconH = 0.131, kIconTop = 0.028;
static const double kBarX = 0.099, kBarW = 0.803, kBarTop = 0.172;
static const double kBarH = 0.090, kBarStep = 0.128;
static const double kTextCap = 0.131, kTextBottom = 0.945, kTextMaxW = 0.78;

// A rectangle with rounded corners, one row at a time: the corners are cut by
// the distance from the nearest horizontal edge, so there is no straight edge
// framing them.
static void roundedSpan(UI& ui, int x, int y, int w, int h, int r, Col c) {
    if (w <= 0 || h <= 0) return;
    r = std::min(r, std::min(w, h) / 2);
    for (int row = 0; row < h; row++) {
        int t = std::min(row, h - 1 - row);
        int inset = 0;
        if (r > 1 && t < r) {
            double d = (double)(r - 1 - t);
            inset = r - (int)std::sqrt(std::max(0.0, (double)r * r - d * d));
        }
        int x0 = x + inset;
        int x1 = x + w - 1 - inset;
        if (x0 <= x1) ui.line(x0, y + row, x1, y + row, c);
    }
}

// Speaker cone with two sound waves, the shape the overlay's glyph atlas uses.
// The glyph is stretched to the icon box (the mockup's icon is wider than the
// atlas cell), which is what makes it read at these sizes.
static void drawSpeakerGlyph(UI& ui, int cx, int cy, int w, int h, Col ink) {
    const double ux = (double)w / 36.0;   // the glyph's ink spans 36x44 cell units
    const double uy = (double)h / 44.0;
    int x0 = cx - w / 2, y0 = cy - h / 2;
    auto UX = [&](double u) { return x0 + (int)((u - 2.0) * ux + 0.5); };
    auto UY = [&](double u) { return y0 + (int)((u - 6.0) * uy + 0.5); };
    int stroke = std::max(1, (int)(4.0 * uy + 0.5));

    ui.rect(UX(2), UY(20), std::max(1, UX(9) - UX(2)), std::max(1, UY(36) - UY(20) + 1), ink);
    for (int yy = UY(8); yy <= UY(48); yy++) {
        double u = (yy - y0) / uy + 6.0;
        double lx = (u <= 28.0) ? 9.0 + 13.0 * (28.0 - u) / 20.0
                                : 9.0 + 13.0 * (u - 28.0) / 20.0;
        int xa = UX(lx), xb = UX(22.0);
        if (xa <= xb) ui.line(xa, yy, xb, yy, ink);
    }
    for (double radius : {10.0, 20.0}) {
        int px = 0, py = 0;
        bool first = true;
        for (int deg = -52; deg <= 52; deg += 6) {
            double a = deg * 3.141592653589793 / 180.0;
            int X = UX(16.0 + radius * std::cos(a));
            int Y = UY(28.0 + radius * std::sin(a));
            if (!first) drawThickLine(ui, px, py, X, Y, ink, stroke);
            px = X; py = Y; first = false;
        }
    }
}

// Sun disc with eight rays (brightness).
static void drawSunGlyph(UI& ui, int cx, int cy, int w, int h, Col ink) {
    const double ux = (double)w / 51.0, uy = (double)h / 51.0;
    int rx = std::max(2, (int)(11.0 * ux + 0.5));
    int ry = std::max(2, (int)(11.0 * uy + 0.5));
    int stroke = std::max(1, (int)(4.0 * uy + 0.5));
    for (int dy = -ry; dy <= ry; dy++) {
        double t = 1.0 - (double)dy * dy / ((double)ry * ry);
        int dx = (int)std::floor(std::sqrt(std::max(0.0, t) * (double)rx * rx) + 0.5);
        ui.line(cx - dx, cy + dy, cx - dx + stroke - 1, cy + dy, ink);
        ui.line(cx + dx - stroke + 1, cy + dy, cx + dx, cy + dy, ink);
    }
    for (int i = 0; i < 8; i++) {
        double a = i * 3.141592653589793 / 4.0;
        drawThickLine(ui, cx + (int)(16.0 * ux * std::cos(a) + 0.5),
                      cy + (int)(16.0 * uy * std::sin(a) + 0.5),
                      cx + (int)(25.0 * ux * std::cos(a) + 0.5),
                      cy + (int)(25.0 * uy * std::sin(a) + 0.5), ink, stroke);
    }
}

static void showLevelPanel(AppState& st, const AppConfig& cfg, int kind, int value, bool muted) {
    if (!cfg.levelPanel) {   // the old one-line flash in the hint bar
        st.notice = (kind == 1 ? "VOLUME " : "BRIGHTNESS ") + std::to_string(value) + "%";
        st.noticeColor = (int)cfg.highlightColor;
        st.noticeTime = cfg.levelDuration;
        st.levelKind = 0;
        return;
    }
    // Refreshing an already visible card only extends its life: the fade-in is
    // driven by levelAge, not by the refresh, so holding the hotkey steps the
    // bars up without blinking the card on every press. It goes away levelDuration
    // seconds after the last press.
    if (st.levelTime <= 0.0f) st.levelAge = 0.0f;
    st.levelKind = kind;
    st.levelValue = value;
    st.levelMuted = muted;
    st.levelTime = cfg.levelDuration;
}

// Draws the card and ages it. Called after the menu and the view panel so the
// notification sits on top of them: the mixer and the backlight can be changed
// from any screen, including while a panel is open.
static void drawLevelPanel(UI& ui, const AppConfig& cfg, AppState& st, int W, int H, double dt) {
    if (!cfg.levelPanel || st.levelKind <= 0 || st.levelTime <= 0.0f) return;
    st.levelTime -= (float)dt;
    st.levelAge += (float)dt;
    float left = std::max(0.0f, st.levelTime);
    // The fade-in uses how long the card has been up, so refreshing it with another
    // press does not blink it. The fade-out starts levelDuration - kLevelFadeOut
    // seconds after the last press: while the keys keep coming the card stays solid.
    float out = std::min(0.5f, cfg.levelDuration);
    float fade = std::min(1.0f, st.levelAge / 0.18f) * std::min(1.0f, left / out);
    if (fade <= 0.0f) return;
    Uint8 inkA = (Uint8)(255.0f * fade);

    double ph = std::sqrt((double)W * (double)H) * kCardH * cfg.levelScale;
    ph = std::min(ph, (double)H * kCardMaxH * cfg.levelScale);
    double pw = ph * kCardAspect;
    if (pw > (double)W * kCardMaxW * cfg.levelScale) {
        pw = (double)W * kCardMaxW * cfg.levelScale;
        ph = pw / kCardAspect;
    }
    int pwI = std::max(24, (int)(pw + 0.5));
    int phI = std::max(24, (int)(ph + 0.5));

    int padX = (int)(W * 0.02f);
    int padY = (int)(H * 0.02f);
    int statusFont = headerFontPx(cfg);
    int x = W - padX - pwI;
    int y = std::min(padY + ui.textH(statusFont, Face::BODY) + (int)(H * 0.012f),
                     H - phI - (int)(H * 0.02f));

    int ar = (int)((cfg.highlightColor >> 16) & 0xff);
    int ag = (int)((cfg.highlightColor >> 8) & 0xff);
    int ab = (int)(cfg.highlightColor & 0xff);
    const int cr = 0x1A, cg = 0x23, cb = 0x2E;      // the launcher's card colour
    Col ink = hex(cfg.highlightColor, inkA);
    Col card = hex(0x1A232E, (Uint8)(235.0f * fade));
    Col edge = Col{(Uint8)(ar + (cr - ar) * kEdgeMix),
                   (Uint8)(ag + (cg - ag) * kEdgeMix),
                   (Uint8)(ab + (cb - ab) * kEdgeMix), inkA};

    int radius = std::max(1, (int)(pwI * kCardRadius + 0.5));
    int border = std::max(1, (int)(pwI * kCardBorder + 0.5));
    roundedSpan(ui, x, y, pwI, phI, radius, edge);
    roundedSpan(ui, x + border, y + border, pwI - 2 * border, phI - 2 * border,
                std::max(0, radius - border), card);

    int iw = std::max(6, (int)(pwI * kIconW + 0.5));
    int ih = std::max(6, (int)(phI * kIconH + 0.5));
    int iconY = y + (int)(phI * kIconTop + 0.5) + (int)((phI * kIconH - ih) * 0.5f);
    if (st.levelKind == 2) drawSunGlyph(ui, x + pwI / 2, iconY + ih / 2, iw, ih, ink);
    else drawSpeakerGlyph(ui, x + pwI / 2, iconY + ih / 2, iw, ih, ink);

    int segments = clampi(cfg.levelSegments, 1, 12);
    int filled = 0;
    if (st.levelValue > 0 && !st.levelMuted)
        filled = clampi((st.levelValue * segments + 50) / 100, 1, segments);
    int bx = x + (int)(pwI * kBarX + 0.5);
    int bw = std::max(2, (int)(pwI * kBarW + 0.5));
    int bh = std::max(2, (int)(phI * kBarH + 0.5));
    int step = std::max(bh + 1, (int)(phI * kBarStep + 0.5));
    for (int i = 0; i < segments; i++) {
        int by = y + (int)(phI * kBarTop + 0.5) + step * i;
        if (segments - 1 - i < filled) ui.rect(bx, by, bw, bh, ink);
        else ui.frame(bx, by, bw, bh, edge, 1);
    }

    std::string text = std::to_string(st.levelValue) + " %";
    int cap = std::max(8, (int)(phI * kTextCap + 0.5));
    double room = pwI * kTextMaxW;
    int tw = ui.textW(text, cap, Face::DISPLAY);
    if (tw > room) cap = std::max(8, (int)((double)cap * room / (double)tw));
    int ty = y + (int)(phI * kTextBottom + 0.5) - ui.textH(cap, Face::DISPLAY);
    ui.text(x + pwI / 2, ty, text, cap, ink, Face::DISPLAY, Align::CENTER);
}

// =================================================================== system level sync
// The hardware volume/brightness keys (triggerhappy -> /usr/bin/volume-button)
// move the sink and the backlight directly, behind the launcher's back -
// knulli-overlay, which the ES-era setups use for the on-screen readout, is a
// state-file writer with nothing drawing it on this image. The launcher mirrors
// the system the other way round: a small poller forks one reader every ~0.5 s
// and the frame loop adopts any level that moved outside the launcher - into
// cfg, the ini files, the open card and the level panel - so the menu always
// shows what the hardware shows. The sink and the backlight stay the truth;
// the menu follows.
//
// A reading is skipped, never adopted, while the launcher's own apply job for
// that channel is still in flight: a mid-apply reading says nothing, and the
// cfg comparison below would adopt the stale value back over the fresh one.
// While the music gate waits, the volume channel is no longer blind but
// selective: key-sized moves are adopted (through setVolume, so knulli.conf -
// the gate's saved value - retargets onto the user's level), bigger jumps are
// skipped as boot-settle artifacts (auto_null window, the zeroing gremlin).
// Brightness has no boot-settle race, so that channel runs from the first
// frame. A brightness reading below the dial's floor is ignored rather than
// adopted: the card cannot show below it, and copying it into cfg would make
// the frame loop's card copy-back push the floor back onto the panel, fighting
// the hardware key. knulli.conf's audio.volume is left to S27's shutdown
// write-back for hardware moves - the same thing ES-era knulli does.
struct LevelSync {
    pid_t pid = -1;
    std::string file;
    double acc = 0.0;        // seconds until the next poll may start
    bool volOn = false;      // knulli-audio present
    bool briOn = false;      // knulli-brightness present
};
static LevelSync gSync;

static void levelSyncArm() {
    gSync.volOn = volumeToolAvailable();
    gSync.briOn = brightnessToolAvailable();
    gSync.file = "/tmp/launcher_levels_" + std::to_string((long)getpid()) + ".txt";
}

// One fork per poll, both channels in a single reader. The default sink is
// checked for the auto_null fallback with the music gate's leniency (a machine
// whose ONLY sink is auto_null accepts its readings); the level comes from
// knulli-audio itself so the number matches what the menu pushes, and the
// sink's mute flag rides along. Channels that are off or unreadable come back
// as "-" and are ignored by the caller.
static void levelSyncFork(bool volPoll, bool briPoll) {
    std::string tool = "'" + volumeTool() + "'";
    std::string briTool = "'" + brightnessTool() + "'";
    std::string cmd =
        "vol=-; mute=-; bri=-; "
        "if [ " + std::to_string(volPoll ? 1 : 0) + " = 1 ]; then "
        "ds=$(pactl info 2>/dev/null | sed -n 's/^Default Sink: //p'); "
        "ok=1; "
        "case \"$ds\" in auto_null*) "
        "real=$(pactl list short sinks 2>/dev/null | grep -v auto_null | head -1); "
        "[ -n \"$real\" ] && ok=0 ;; "
        "esac; "
        "if [ $ok = 1 ]; then "
        "v=$(" + tool + " getSystemVolume 2>/dev/null); "
        "case \"$v\" in ''|*[!0-9]*) ok=0 ;; *) vol=$v ;; esac; "
        "fi; "
        "if [ $ok = 1 ]; then "
        "m=$(pactl get-sink-mute @DEFAULT_SINK@ 2>/dev/null | sed -n 's/^Mute: //p'); "
        "case \"$m\" in yes) mute=1 ;; no) mute=0 ;; esac; "
        "fi; "
        "fi; "
        "if [ " + std::to_string(briPoll ? 1 : 0) + " = 1 ]; then "
        "b=$(" + briTool + " 2>/dev/null); "
        "case \"$b\" in ''|*[!0-9]*) ;; *) bri=$b ;; esac; "
        "fi; "
        "printf 'vol %s %s\\nbri %s\\n' \"$vol\" \"$mute\" \"$bri\"";
    std::string file = gSync.file;
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        int fd = open(file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) dup2(fd, 1);
        int null = open("/dev/null", O_WRONLY);
        if (null >= 0) dup2(null, 2);
        execl("/bin/sh", "sh", "-c", cmd.c_str(), (char*)nullptr);
        _exit(127);
    }
    gSync.pid = pid;
}

// Called every frame: reaps a finished poll and adopts whatever moved outside
// the launcher, then starts the next one at most every 0.5 s. Nothing here
// pushes back to the system - setVolume()/setBrightness() would re-apply the
// value the system just reported and trip the panel again.
static void updateLevelSync(double dt, AppConfig& cfg, AppState& st) {
    if (gGuardPid > 0 && waitpid(gGuardPid, nullptr, WNOHANG) == gGuardPid)
        gGuardPid = -1;
    if (!gSync.volOn && !gSync.briOn) return;

    if (gSync.pid > 0) {
        int status = 0;
        if (waitpid(gSync.pid, &status, WNOHANG) == gSync.pid) {
            gSync.pid = -1;
            std::ifstream f(gSync.file);
            std::string line;
            int vol = -1, mute = -1, bri = -1;
            // "-" marks an unknown/skipped reading; a failed int extraction
            // would zero the value instead (C++11), so the fields are read as
            // strings and validated - same as the brightness get-back sync.
            auto pct = [](const std::string& s) -> int {
                if (s.empty()) return -1;
                for (char c : s)
                    if (c < '0' || c > '9') return -1;
                int v = atoi(s.c_str());
                return (v >= 0 && v <= 100) ? v : -1;
            };
            while (std::getline(f, line)) {
                std::istringstream is(line);
                std::string key;
                if (!(is >> key)) continue;
                if (key == "vol") {
                    std::string sv, sm;
                    is >> sv;
                    is >> sm;
                    vol = pct(sv);
                    mute = (sm == "0") ? 0 : ((sm == "1") ? 1 : -1);
                } else if (key == "bri") {
                    std::string sb;
                    is >> sb;
                    bri = pct(sb);
                }
            }
            unlink(gSync.file.c_str());

            // Volume: gVolume/gVolumeMuted lead, because writeVolumeFile reads
            // them rather than cfg, and the menu card must follow cfg in the
            // same step - the frame loop copies the card back into cfg, and a
            // cfg-only adoption would see the stale card and push it onto the
            // sink, undoing the hardware move.
            //
            // While the music gate waits the channel is no longer blind but
            // selective: key-sized moves (|delta| <= 10) are adopted through
            // setVolume, which writes knulli.conf - the gate re-reads it every
            // 0.5 s, so it retargets onto the user's level instead of holding
            // the first track for a sink value they just moved away from (boot
            // E: keys invisible for up to 30 s). Bigger jumps are the boot-
            // settle artifacts the suppression existed for (auto_null window,
            // the zeroing gremlin) - skipped, not shown.
            if (vol >= 0 && (vol != cfg.volume ||
                             (mute >= 0 && (mute == 1) != cfg.volumeMuted))) {
                bool gateWindow = (gGate.state == 1);
                int dvol = vol - gVolume.load();
                if (dvol < 0) dvol = -dvol;
                if (gateWindow && dvol > 10) {
                    if (audioTrace())
                        std::fprintf(stderr, "sync: gate window, skipped jump to %d%%\n", vol);
                } else if (gateWindow) {
                    bool nm = (mute >= 0) ? (mute == 1) : cfg.volumeMuted;
                    setVolume(cfg, vol, nm);
                    st.menu.setSoundSettings(cfg.volume, cfg.volumeMuted);
                    showLevelPanel(st, cfg, 1, cfg.volume, cfg.volumeMuted);
                    if (audioTrace())
                        std::fprintf(stderr, "sync: system volume %d%%%s (gate retarget)\n",
                                     vol, mute == 1 ? " muted" : "");
                } else {
                    if (mute >= 0) {
                        gVolumeMuted = (mute == 1);
                        cfg.volumeMuted = (mute == 1);
                    }
                    gVolume = vol;
                    cfg.volume = vol;
                    if (vol > 0) gLastVol = vol;
                    writeVolumeFile(cfg);
                    st.menu.setSoundSettings(cfg.volume, cfg.volumeMuted);
                    showLevelPanel(st, cfg, 1, cfg.volume, cfg.volumeMuted);
                    if (audioTrace())
                        std::fprintf(stderr, "sync: system volume %d%%%s\n", vol,
                                     mute == 1 ? " muted" : "");
                }
            }
            // Brightness: the panel already holds the level - adopt it into
            // cfg, brightness.ini and the card. Readings below the dial's
            // floor are ignored (see the block comment above).
            if (bri >= kBrightnessFloor && bri != cfg.lcdBrightness) {
                cfg.lcdBrightness = bri;
                writeBrightnessFile(cfg);
                st.menu.setBrightness(bri);
                showLevelPanel(st, cfg, 2, bri, false);
                if (audioTrace())
                    std::fprintf(stderr, "sync: system brightness %d%%\n", bri);
            }
        }
    }

    gSync.acc += dt;
    if (gSync.acc < 0.5 || gSync.pid > 0) return;
    bool volPoll = gSync.volOn && gVolJob.pid <= 0 && gVolPending.empty();
    bool briPoll = gSync.briOn && gBriJob.pid <= 0 && gBriPending < 0;
    if (!volPoll && !briPoll) return;     // both channels busy; retry next frame
    gSync.acc = 0.0;
    levelSyncFork(volPoll, briPoll);
}

// Name of the layout currently in use. Shown in the header and in the debug
// trace so the view cycle is easy to follow.
static std::string currentViewName(const AppState& st) {
    if (st.mode == AppState::Mode::Systems) return st.systemsGrid ? "grid" : "strip";
    if (st.coverFlowView) return "coverflow";
    if (st.gridView) return "grid";
    if (st.horizontalView) return "horizontal";
    return "list";
}

// Center the rom grid around `idx` and refresh the grid state the navigation
// code uses (columns and visible rows follow the layout).
static void centerRomGrid(AppState& st, const AppConfig& cfg, int idx) {
    GridGeom g = gridGeom(cfg, st.curSysConfig, viewSettings(st));
    int total = (int)st.roms.size();
    if (total <= 0) return;
    idx = std::clamp(idx, 0, total - 1);
    st.gridCols = g.cols;
    int totalRows = (total + g.cols - 1) / g.cols;
    st.visibleRows = std::clamp(g.rows, 1, totalRows);
    int rowAbs = idx / g.cols;
    int maxScroll = std::max(0, totalRows - st.visibleRows);
    st.scrollY = std::clamp(rowAbs - (st.visibleRows - 1) / 2, 0, maxScroll);
    st.gridRow = rowAbs - st.scrollY;
    st.gridCol = idx % g.cols;
    st.idx = idx;
    st.tileZoom.clear();
}

// Center the cover flow around `idx`. The fan's window is 2*sides+1 slots wide and
// the selected title always occupies the middle slot, so there is no separate
// hSelected the way the strip has one.
static void centerCoverFlow(AppState& st, const AppConfig& cfg, int idx) {
    CoverFlowGeom g = coverFlowGeom(cfg, st.curSysConfig, viewSettings(st));
    int total = (int)st.roms.size();
    if (total <= 0) return;
    idx = std::clamp(idx, 0, total - 1);
    // Whether the fan wraps or not, the selected title is always the middle slot:
    // at the ends of a non-wrapping list the fan simply runs short of covers, which
    // keeps the first and last titles reachable.
    st.scrollX = idx - g.sides;
    st.hSelected = g.sides;
    st.idx = idx;
    st.scrollAnimX = (float)st.scrollX;
    st.scrollAnimating = false;
    st.tileZoom.clear();
}

// Center the rom strip around `idx`, exactly like the systems strip does.
static void centerRomStrip(AppState& st, const AppConfig& cfg, int idx) {
    HorizontalLayout hl = horizontalLayout(cfg, st.curSysConfig, viewSettings(st));
    int total = (int)st.roms.size();
    if (total <= 0) return;
    idx = std::clamp(idx, 0, total - 1);
    int visible = std::min(hl.tiles, total);
    int slot = std::min((visible - 1) / 2, total - 1);
    if (horizontalCyclic(hl, total)) {
        st.scrollX = idx - slot;
        st.hSelected = slot;
    } else {
        int maxScroll = std::max(0, total - hl.tiles);
        st.scrollX = std::clamp(idx - slot, 0, maxScroll);
        st.hSelected = idx - st.scrollX;
    }
    st.scrollAnimX = (float)st.scrollX;
    st.scrollAnimating = false;
    st.tileZoom.clear();
}

// The rom name in the list view, and the pitch of one row: the real height of
// that text plus a gap. Counting the rows from the measured height instead of a
// fixed fraction of the screen is what makes a smaller title scale fit more roms
// and a bigger one fit fewer.
static int listTextSize(const AppConfig& cfg) {
    return fontPx(cfg, 0.035, cfg.titleScale);
}

static int listRowH(UI& ui, const AppConfig& cfg) {
    // One measured text height plus the small gap between rom names. Keep the gap
    // tight enough that the available height is not wasted in whole-row chunks.
    int gap = clampi((int)(cfg.logicalH * 0.008f), 4, 10);
    return std::max(10, ui.textH(listTextSize(cfg), Face::BODY) + gap);
}

// The list can use the space up to the bottom hint bar's rule line. Reserve the
// height the hint bar needs (including its text scale) and count rows from there,
// so "auto" really means the maximum number of rows that fit on the screen.
static int listAvailableHeight(UI& ui, const AppConfig& cfg, const LayoutRect& area) {
    int hintFont = clampi(fontPx(cfg, 0.024, cfg.chromeScale), 10, 20);
    int hintTextH = ui.textH(hintFont, Face::BODY);
    int reserve = hintTextH + clampi((int)(cfg.logicalH * 0.035f), 8, 28);

    int available = cfg.logicalH - reserve - (int)area.y;
    if (available < 1) available = (int)area.h;
    return available;
}

// Number of rom lines that fit in the list area. The View panel can shrink it.
static int listLines(UI& ui, const AppConfig& cfg, AppState& st) {
    LayoutRect area = cfg.themeLayout.listArea;
    if (st.curSysConfig) {
        auto it = cfg.systemThemeLayouts.find(st.curSysConfig->name);
        if (it != cfg.systemThemeLayouts.end()) area = it->second.listArea;
    }

    int areaH = listAvailableHeight(ui, cfg, area);
    int lineH = ui.textH(listTextSize(cfg), Face::BODY);
    int rowH = listRowH(ui, cfg);
    return std::max(1, (areaH - lineH) / rowH + 1);
}

// Bottom edge of the last actually visible rom name in the list. This is used to
// limit the cover metadata viewport so the description stops at the same vertical
// margin as the visible list text, not at the hint-bar rule line.
static int lastListTextBottom(UI& ui, const AppConfig& cfg, AppState& st) {
    LayoutRect area = cfg.themeLayout.listArea;
    if (st.curSysConfig) {
        auto it = cfg.systemThemeLayouts.find(st.curSysConfig->name);
        if (it != cfg.systemThemeLayouts.end()) area = it->second.listArea;
    }

    int textSz = listTextSize(cfg);
    int lineH = ui.textH(textSz, Face::BODY);
    int rowH = listRowH(ui, cfg);
    int visible = listLines(ui, cfg, st);

    int lines = viewSettings(st).lines;
    if (lines > 0) visible = std::min(visible, lines);
    if (visible < 1) visible = 1;

    int total = (int)st.roms.size();
    if (total <= 0) {
        int areaH = listAvailableHeight(ui, cfg, area);
        return (int)area.y + areaH - 12;
    }

    int startIdx = std::max(0, st.idx - visible / 2);
    int endIdx = std::min(startIdx + visible, total);
    int screenIdx = std::max(0, endIdx - startIdx - 1);
    return (int)area.y + screenIdx * rowH + lineH;
}

// The folder holding the cores. [settings] coresDir is the explicit way; when it
// is missing, the directory in front of {core}_libretro.so in the launch template
// is used, which is where the cores already are.
static std::string inferCoresDir(const AppConfig& cfg) {
    auto probe = [&](const std::string& cmd) -> std::string {
        size_t i = cmd.find("{core}_libretro.so");
        if (i == std::string::npos) return "";
        size_t slash = cmd.rfind('/', i);
        return slash == std::string::npos ? "" : cmd.substr(0, slash);
    };
    std::string dir = probe(cfg.launch.command);
    if (dir.empty())
        for (const auto& kv : cfg.systems) {
            dir = probe(kv.second.command);
            if (!dir.empty()) break;
        }
    return dir;
}

// The cores a system can run, as they are really installed. config.ini lists
// them with `cores = fbalpha2012_neogeo | FB ALPHA, fbneo_neogeo | FB NEO`; when
// [settings] coresDir is given, entries whose <name>_libretro.so is missing are
// dropped so the View panel never offers a core the card does not have. The
// core currently in use is always kept in the list, even if the config does not
// mention it, so the panel can show what the system is running.
static const std::vector<CoreChoice>& coreChoicesFor(const AppConfig& cfg, const SystemConfig& sys) {
    static std::unordered_map<std::string, std::vector<CoreChoice>> cache;
    auto it = cache.find(sys.name);
    if (it != cache.end()) return it->second;

    std::string dir = cfg.coresDir.empty() ? inferCoresDir(cfg) : cfg.coresDir;
    std::vector<CoreChoice> out;

    // `coreMatch = neogeo` discovers installed cores instead of naming them one
    // by one: a core is offered when one of its name's underscore-separated
    // words starts with one of the tokens (so "fbneo_neogeo" matches "neogeo"
    // but "fbalpha2012_cps2" does not).
    if (!sys.coreMatch.empty() && !dir.empty()) {
        std::vector<std::string> names = listDir(dir);
        std::sort(names.begin(), names.end());
        for (const std::string& n : names) {
            if (!endsWith(n, "_libretro.so")) continue;
            std::string stem = lower(n.substr(0, n.size() - 12));
            bool hit = false;
            size_t pos = 0;
            while (pos < stem.size() && !hit) {
                size_t next = stem.find('_', pos);
                std::string word = (next == std::string::npos) ? stem.substr(pos) : stem.substr(pos, next - pos);
                for (const std::string& tok : sys.coreMatch) {
                    if (startsWith(word, lower(tok))) { hit = true; break; }
                }
                pos = (next == std::string::npos) ? stem.size() : next + 1;
            }
            if (hit) {
                CoreChoice c;
                c.core = stem;
                c.label = coreDisplayName(stem);
                out.push_back(c);
            }
        }
        // The system's own core leads the list.
        for (size_t i = 0; i < out.size(); i++)
            if (out[i].core == sys.core) { std::swap(out[0], out[i]); break; }
    } else {
        for (const auto& c : sys.cores) {
            if (!dir.empty() && !fileExists(joinPath(dir, c.core + "_libretro.so")))
                continue;
            out.push_back(c);
        }
    }
    bool current = false;
    for (const auto& c : out) if (c.core == sys.core) { current = true; break; }
    if (!current && !sys.core.empty()) {
        CoreChoice c;
        c.core = sys.core;
        c.label = coreDisplayName(sys.core);
        out.push_back(c);
    }
    return cache[sys.name] = std::move(out);
}

// A core picked in the View panel is remembered in a small side file so the
// choice survives a reboot without rewriting config.ini.
static void loadCoreOverrides(const AppConfig& cfg, SystemMap& systems) {
    auto ini = parseIni(joinPath(cfg.baseDir, "core-overrides.ini"));
    for (auto& kv : systems) {
        auto it = ini.find(kv.first);
        if (it == ini.end()) continue;
        auto cIt = it->second.find("core");
        if (cIt == it->second.end()) continue;
        for (const auto& c : kv.second.cores) {
            if (c.core == cIt->second) { kv.second.core = cIt->second; break; }
        }
    }
}

static void saveCoreOverride(const AppConfig& cfg, const std::string& system, const std::string& core) {
    std::string path = joinPath(cfg.baseDir, "core-overrides.ini");
    auto ini = parseIni(path);           // keep the other systems' choices
    ini[system]["core"] = core;
    std::string tmp = path + ".new";
    std::ofstream f(tmp);
    if (!f) return;
    for (const auto& kv : ini) {
        f << "[" << kv.first << "]\n";
        for (const auto& p : kv.second) f << p.first << " = " << p.second << "\n";
    }
    f.flush();
    f.close();
    // exFAT does not like rewriting a file in place: write beside it, then rename.
    if (rename(tmp.c_str(), path.c_str()) != 0) remove(tmp.c_str());
}

// ---------------------------------------------------------- rom-list position memory
//
// The player's place in the system in front of them is recorded every time the
// selection or the scroll moves. It is written to resume.ini under the app
// directory (throttled, see the main loop) so it survives a launcher restart.

static void rememberSelection(AppState& st) {
    if (st.mode == AppState::Mode::Systems) {
        if (st.resumeSysIdx == st.idx && st.resumeSysGrid == st.systemsGrid) return;
        st.resumeSysIdx = st.idx;
        st.resumeSysGrid = st.systemsGrid;
        st.resumeDirty = true;
        if (getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "sel: systems idx=%d grid=%d\n", st.idx, st.systemsGrid ? 1 : 0);
        return;
    }
    if (st.curSystem.empty() || st.roms.empty()) return;
    Selection& s = st.selBySystem[st.curSystem];
    int view = st.coverFlowView ? 3 : (st.gridView ? 1 : (st.horizontalView ? 0 : 2));
    int fav = viewSettings(st).fav;
    int sides = viewSettings(st).sides;
    int flowStyle = viewSettings(st).flowStyle;
    int wrap = viewSettings(st).wrap;
    if (s.idx == st.idx && s.scrollX == st.scrollX && s.scrollY == st.scrollY &&
        s.hSelected == st.hSelected && s.gridCol == st.gridCol &&
        s.gridRow == st.gridRow && s.view == view && s.fav == fav &&
        s.sides == sides && s.flowStyle == flowStyle && s.wrap == wrap)
        return;
    s.idx = st.idx;
    s.scrollX = st.scrollX;
    s.scrollY = st.scrollY;
    s.hSelected = st.hSelected;
    s.gridCol = st.gridCol;
    s.gridRow = st.gridRow;
    s.view = view;
    s.fav = fav;
    s.sides = sides;
    s.flowStyle = flowStyle;
    s.wrap = wrap;
    st.resumeDirty = true;
    if (getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "sel: %s idx=%d scrollX=%d hSelected=%d view=%d fav=%d sides=%d style=%d wrap=%d\n",
                     st.curSystem.c_str(), st.idx, st.scrollX, st.hSelected, view, fav, sides, flowStyle, wrap);
}

static std::string resumePath(const AppConfig& cfg) {
    return joinPath(cfg.baseDir, "resume.ini");
}

static void saveResume(const AppConfig& cfg, const AppState& st) {
    std::string path = resumePath(cfg);
    std::string tmp = path + ".new";
    std::ofstream f(tmp);
    if (!f) return;
    f << "# Where the front end left off. Written by the launcher; [resume] is the\n"
      << "# screen it opens on next time, [sel.<system>] the title it was on.\n";
    f << "[resume]\n";
    f << "mode = " << (st.mode == AppState::Mode::RomList ? "romlist" : "systems") << "\n";
    f << "system = " << (st.mode == AppState::Mode::RomList ? st.curSystem : "") << "\n";
    f << "sysIdx = " << st.resumeSysIdx << "\n";
    f << "sysGrid = " << (st.resumeSysGrid ? 1 : 0) << "\n";
    for (const auto& kv : st.selBySystem) {
        f << "[sel." << kv.first << "]\n";
        f << "idx = " << kv.second.idx << "\n";
        f << "scrollX = " << kv.second.scrollX << "\n";
        f << "scrollY = " << kv.second.scrollY << "\n";
        f << "hSelected = " << kv.second.hSelected << "\n";
        f << "gridCol = " << kv.second.gridCol << "\n";
        f << "gridRow = " << kv.second.gridRow << "\n";
        f << "view = " << kv.second.view << "\n";
        f << "fav = " << kv.second.fav << "\n";
        if (kv.second.sides > 0) f << "sides = " << kv.second.sides << "\n";
        if (kv.second.flowStyle > 0) f << "flowStyle = " << kv.second.flowStyle << "\n";
        if (kv.second.wrap >= 0) f << "wrap = " << kv.second.wrap << "\n";
    }
    f.flush();
    f.close();
    if (rename(tmp.c_str(), path.c_str()) != 0) remove(tmp.c_str());
}

static int intField(const std::unordered_map<std::string, std::string>& sec,
                    const std::string& key, int fallback) {
    auto it = sec.find(key);
    if (it == sec.end()) return fallback;
    return std::atoi(it->second.c_str());
}

static void loadResume(const AppConfig& cfg, AppState& st) {
    auto ini = parseIni(resumePath(cfg));
    for (auto& kv : ini) {
        if (kv.first.compare(0, 4, "sel.") != 0) continue;
        std::string sys = kv.first.substr(4);
        Selection& s = st.selBySystem[sys];
        s.idx = intField(kv.second, "idx", 0);
        s.scrollX = intField(kv.second, "scrollX", 0);
        s.scrollY = intField(kv.second, "scrollY", 0);
        s.hSelected = intField(kv.second, "hSelected", 0);
        s.gridCol = intField(kv.second, "gridCol", 0);
        s.gridRow = intField(kv.second, "gridRow", 0);
        s.view = intField(kv.second, "view", -1);
        s.fav = intField(kv.second, "fav", 0);
        s.sides = intField(kv.second, "sides", 0);
        s.flowStyle = intField(kv.second, "flowStyle", 0);
        s.wrap = intField(kv.second, "wrap", -1);
    }
    auto r = ini.find("resume");
    if (r != ini.end()) {
        st.resumeSysIdx = std::max(0, intField(r->second, "sysIdx", 0));
        st.resumeSysGrid = intField(r->second, "sysGrid", 0) != 0;
        std::string mode = r->second.count("mode") ? r->second.at("mode") : "systems";
        std::string sys = r->second.count("system") ? r->second.at("system") : "";
        st.resumeInRoms = (mode == "romlist" && !sys.empty());
        st.resumeSystem = sys;
    }
}

// Put the rom list back on a given title, with the view centered on it. Used when
// a system is re-entered and when an emulator finishes.
static void gotoRomIndex(AppState& st, const AppConfig& cfg, int idx) {
    int total = (int)st.roms.size();
    if (total <= 0) { st.idx = 0; return; }
    idx = std::clamp(idx, 0, total - 1);
    if (st.coverFlowView) {
        centerCoverFlow(st, cfg, idx);
        CoverFlowGeom g = coverFlowGeom(cfg, st.curSysConfig, viewSettings(st));
        if (st.curSysConfig) {
            // The fan reads one slot beyond its sides on each end while it slides.
            for (int j = st.scrollX - 1; j <= st.scrollX + 2 * g.sides + 1; ++j) {
                if (!g.wrap && (j < 0 || j >= total)) continue;
                st.covers.loadCover(*st.curSysConfig, st.roms[wrapIndex(j, total)]);
            }
        }
    } else if (st.horizontalView) {
        centerRomStrip(st, cfg, idx);
        // centerRomStrip only places the strip; the selection index itself has to
        // follow, or the highlight lands on the wrong tile.
        st.idx = idx;
        HorizontalLayout hl = horizontalLayout(cfg, st.curSysConfig, viewSettings(st));
        int visible = std::min(hl.tiles, total);
        for (int j = st.scrollX - 1; j <= st.scrollX + visible; ++j)
            st.covers.loadCover(*st.curSysConfig, st.roms[wrapIndex(j, total)]);
    } else if (st.gridView) {
        centerRomGrid(st, cfg, idx);
    } else {
        GridGeom g = gridGeom(cfg, st.curSysConfig, viewSettings(st));
        int totalRows = (total + g.cols - 1) / g.cols;
        st.gridCols = g.cols;
        st.visibleRows = totalRows > 0 ? std::clamp(g.rows, 1, totalRows) : 1;
        st.scrollY = 0;
        st.gridCol = 0;
        st.gridRow = 0;
        st.idx = idx;
    }
    st.marquee.offset = 0;
    st.marquee.timer = 0;
    st.marquee.state = AppState::Marquee::State::Waiting;
    st.marquee.lastIdx = -1;
}

// ---------------------------------------------------------- favourites
//
// Titles the player marks with SELECT + D. They live in favorites.ini under the
// app directory: one [system] section per system, one rom per line, written with
// the same .new + rename dance as resume.ini because exFAT cannot replace a file
// in place. Which titles the list shows (all or only the marked ones) is a per
// system setting that travels in resume.ini with the rest of that system's view
// state, so a reboot comes back to the same filter.
static std::string favoritesPath(const AppConfig& cfg) {
    return joinPath(cfg.baseDir, "favorites.ini");
}

static std::string favKey(const std::string& system, const std::string& rom) {
    return system + "|" + rom;
}

static void loadFavorites(const AppConfig& cfg, AppState& st) {
    auto ini = parseIni(favoritesPath(cfg));
    for (const auto& kv : ini) {
        for (const auto& p : kv.second) {
            if (p.second == "0" || p.second == "false") continue;
            st.favs.insert(favKey(kv.first, p.first));
        }
    }
    if (getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "favorites: %d titles\n", (int)st.favs.size());
}

static void saveFavorites(const AppConfig& cfg, const AppState& st) {
    std::unordered_map<std::string, std::vector<std::string>> bySystem;
    for (const auto& key : st.favs) {
        size_t bar = key.find('|');
        if (bar == std::string::npos) continue;
        bySystem[key.substr(0, bar)].push_back(key.substr(bar + 1));
    }
    std::string path = favoritesPath(cfg);
    std::string tmp = path + ".new";
    std::ofstream f(tmp);
    if (!f) return;
    f << "# Titles marked favourite with SELECT + D. One [system] section per\n"
      << "# system, one rom per line.\n";
    for (auto& kv : bySystem) {
        std::sort(kv.second.begin(), kv.second.end());
        f << "[" << kv.first << "]\n";
        for (const auto& rom : kv.second) f << rom << " = 1\n";
    }
    f.flush();
    f.close();
    if (rename(tmp.c_str(), path.c_str()) != 0) remove(tmp.c_str());
}

static bool isFavorite(const AppState& st, const std::string& rom) {
    return st.favs.count(favKey(st.curSystem, rom)) > 0;
}

static int favoriteCount(const AppState& st, const std::string& system) {
    int n = 0;
    for (const auto& key : st.favs)
        if (key.compare(0, system.size(), system) == 0 && key[system.size()] == '|') ++n;
    return n;
}

// Rebuild the list on screen from the system's full rom list, keeping the title
// under the cursor where the filter still shows it. st.roms is what every view
// draws and navigates, so the filter has to be applied here and nowhere else.
static void applyRomFilter(const AppConfig& cfg, AppState& st) {
    if (st.mode != AppState::Mode::RomList) return;
    const std::string keep = (st.idx >= 0 && st.idx < (int)st.roms.size()) ? st.roms[st.idx] : "";
    const bool favOnly = viewSettings(st).fav > 0;
    st.roms.clear();
    for (const auto& r : st.allRoms)
        if (!favOnly || isFavorite(st, r)) st.roms.push_back(r);
    int idx = 0;
    if (!keep.empty()) {
        for (int i = 0; i < (int)st.roms.size(); ++i)
            if (st.roms[i] == keep) { idx = i; break; }
    }
    gotoRomIndex(st, cfg, idx);
    if (getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "filter %s favOnly=%d -> %d of %d titles\n",
                     st.curSystem.c_str(), favOnly ? 1 : 0, (int)st.roms.size(),
                     (int)st.allRoms.size());
}

// SELECT + D on the highlighted title: mark it, or mark it no more.
static void toggleFavorite(const AppConfig& cfg, AppState& st) {
    if (st.mode != AppState::Mode::RomList || st.roms.empty() ||
        st.idx < 0 || st.idx >= (int)st.roms.size())
        return;
    const std::string rom = st.roms[st.idx];
    std::string key = favKey(st.curSystem, rom);
    bool on;
    if (st.favs.erase(key)) on = false;
    else { st.favs.insert(key); on = true; }
    st.notice = romLabel(st, rom, cfg) + (on ? " marked favourite" : " unmarked");
    st.noticeColor = (int)cfg.highlightColor;
    st.noticeTime = 3.0f;
    saveFavorites(cfg, st);
    applyRomFilter(cfg, st);
    if (getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "fav: %s %s -> %s (%d marked)\n", st.curSystem.c_str(),
                     rom.c_str(), on ? "on" : "off", favoriteCount(st, st.curSystem));
}

// Snapshot of the layout the screen in front of the player is actually using, so
// the View panel always shows concrete numbers even when the theme leaves them
// "auto".
static ViewSettings effectiveViewSettings(const AppConfig& cfg, AppState& st, UI& ui) {
    ViewSettings v = viewSettings(st);
    if (st.mode == AppState::Mode::Systems) {
        v.mode = st.systemsGrid ? 1 : 0;
        v.tiles = systemsStripTiles(cfg, st);
        GridGeom g = systemsGridGeom(cfg, v);
        v.cols = g.cols;
        v.rows = g.rows;
        v.wrap = systemsStripWrap(cfg, st) ? 1 : 0;
    } else {
        v.mode = st.coverFlowView ? 3 : (st.horizontalView ? 0 : (st.gridView ? 1 : 2));
        HorizontalLayout hl = horizontalLayout(cfg, st.curSysConfig, v);
        GridGeom g = gridGeom(cfg, st.curSysConfig, v);
        v.tiles = hl.tiles;
        v.cols = g.cols;
        v.sides = coverFlowGeom(cfg, st.curSysConfig, v).sides;

        // Compute the real maximum even when the current view is not the list, so
        // cycling to the list starts with the number of rows that actually fit.
        int fit = listLines(ui, cfg, st);
        v.maxLines = fit;
        v.lines = v.lines > 0 ? std::min(v.lines, fit) : fit;

        if (v.mode != 2) {
            v.rows = g.rows;
        }
        v.wrap = hl.wrap ? 1 : 0;

        // Art kinds this system has covers for, in the order the cover finder
        // tries them. The panel only offers a choice when there is more than one.
        if (st.curSysConfig) {
            const auto& sources = CoverLoader::artSourcesFor(cfg.romsDir, *st.curSysConfig);
            for (const auto& s : sources) v.artNames.push_back(s.name);
            v.art = st.curSysConfig->artIndex;

            // Cores installed for this system, in the order config.ini lists them.
            for (const auto& c : coreChoicesFor(cfg, *st.curSysConfig)) {
                v.coreNames.push_back(c.core);
                v.coreLabels.push_back(c.label);
            }
            v.core = 0;
            for (int i = 0; i < (int)v.coreNames.size(); i++)
                if (v.coreNames[i] == st.curSysConfig->core) { v.core = i; break; }
        }

        // The SHOW row shows how many titles this system has marked, so the panel
        // can say "FAVOURITES (3)" instead of an empty list.
        v.favCount = favoriteCount(st, st.curSystem);
    }
    return v;
}

// Apply a View panel change: store the overrides, switch the view type, and put
// the selection back in the middle of the new layout.
static void applyViewSettings(AppConfig& cfg, AppState& st, const ViewSettings& v) {
    ViewSettings vs = v;
    vs.set = true;              // an explicit choice, unlike a layout measurement
    int oldFav = viewSettings(st).fav;
    viewSettings(st) = vs;
    // Changing SHOW re-lists the roms, so it has to happen before the layout
    // below re-centres the selection in the (possibly shorter) list.
    if (st.mode == AppState::Mode::RomList && vs.fav != oldFav)
        applyRomFilter(cfg, st);
    if (st.mode == AppState::Mode::Systems) {
        st.systemsGrid = (v.mode == 1);
        if (st.systemsGrid) setSystemsGridPos(st, cfg, st.idx);
        else centerSystemsStrip(st, cfg, st.idx);
    } else {
        st.coverFlowView = (v.mode == 3);
        st.horizontalView = (v.mode == 0);
        st.gridView = (v.mode == 1);
        if (st.curSysConfig) {
            st.curSysConfig->horizontalView = st.horizontalView;
            st.curSysConfig->gridView = st.gridView;
            st.curSysConfig->coverFlowView = st.coverFlowView;
            if (st.curSysConfig->artIndex != v.art) {
                // Different art kind: the cached cover textures no longer match.
                st.curSysConfig->artIndex = v.art;
                st.covers.dispose();
            }
            if (v.coreNames.size() > 1 && v.core >= 0 && v.core < (int)v.coreNames.size()) {
                const std::string& sel = v.coreNames[v.core];
                if (st.curSysConfig->core != sel) {
                    // The launch command substitutes {core}, so the pick takes
                    // effect on the next rom started from this system.
                    st.curSysConfig->core = sel;
                    saveCoreOverride(cfg, st.curSysConfig->name, sel);
                    if (getenv("LAUNCHER_DEBUG"))
                        std::fprintf(stderr, "view: %s core = %s\n",
                                     st.curSysConfig->name.c_str(), sel.c_str());
                }
            }
        }
        if (st.horizontalView) centerRomStrip(st, cfg, st.idx);
        else if (st.gridView) centerRomGrid(st, cfg, st.idx);
        else if (st.coverFlowView) centerCoverFlow(st, cfg, st.idx);   // the fan must stay centred on the selection
        else {
            st.scrollX = 0;
            st.scrollY = 0;
            st.gridRow = 0;
            st.gridCol = 0;
            st.hSelected = 0;
            st.scrollAnimX = 0.0f;
            st.scrollAnimating = false;
            st.tileZoom.clear();
        }
    }
    if (getenv("LAUNCHER_DEBUG")) {
        std::fprintf(stderr, "view: %s  tiles=%d cols=%d rows=%d lines=%d wrap=%d\n",
                     currentViewName(st).c_str(), v.tiles, v.cols, v.rows, v.lines, v.wrap);
    }
}

// The name a system is shown with. config.ini gives every system its own
// `name = Neo Geo Pocket Color` in its [roms.<system>] section; the table below is
// only the fallback for a system the profile does not name (the knulli ids that
// read better than their folder name: "neogeo" -> "Neo Geo", "gameboy" -> "Game
// Boy"), and anything else falls back to the prettified folder name.
static std::string systemDisplayName(const AppConfig& cfg, const std::string& name) {
    auto sysIt = cfg.systems.find(name);
    if (sysIt != cfg.systems.end() && !sysIt->second.displayName.empty())
        return sysIt->second.displayName;
    static const std::unordered_map<std::string, std::string> friendly = {
        {"nes", "NES"}, {"snes", "SNES"}, {"n64", "Nintendo 64"},
        {"gameboy", "Game Boy"}, {"gb", "Game Boy"}, {"gbc", "Game Boy Color"},
        {"gba", "Game Boy Advance"}, {"virtualboy", "Virtual Boy"},
        {"genesis", "Genesis"}, {"megadrive", "Mega Drive"}, {"segacd", "Sega CD"},
        {"mastersystem", "Master System"}, {"gamegear", "Game Gear"},
        {"neogeo", "Neo Geo"}, {"psx", "PlayStation"}, {"ps2", "PS2"},
        {"psp", "PSP"}, {"saturn", "Saturn"}, {"dreamcast", "Dreamcast"},
        {"pcengine", "PC Engine"}, {"pcenginecd", "PC Engine CD"},
        {"supergrafx", "Super Grafx"}, {"cps1", "CPS1"}, {"cps2", "CPS2"},
        {"cps3", "CPS3"}, {"mame", "MAME"}, {"fbneo", "FB Neo"},
        {"atari2600", "Atari 2600"}, {"atari5200", "Atari 5200"},
        {"atari7800", "Atari 7800"}, {"atarist", "Atari ST"}, {"lynx", "Atari Lynx"},
        {"intellivision", "Intellivision"}, {"colecovision", "ColecoVision"},
        {"amiga500", "Amiga 500"}, {"amiga1200", "Amiga 1200"}, {"c64", "Commodore 64"},
        {"zxspectrum", "ZX Spectrum"}, {"msx1", "MSX1"}, {"msx2", "MSX2"},
        {"msxturbor", "MSX Turbo-R"}, {"sg1000", "SG-1000"}, {"3do", "3DO"},
        {"gamecube", "GameCube"}, {"wii", "Wii"}, {"atomiswave", "Atomiswave"},
        {"naomi", "Naomi"}, {"gameandwatch", "Game & Watch"}, {"macintosh", "Macintosh"},
        {"dos", "DOS"}, {"ports", "Ports"}, {"tools", "Tools"}, {"uzebox", "Uzebox"},
        {"tic80", "TIC-80"}, {"lowresnx", "Low Res NX"}, {"prboom", "PrBoom"},
        {"mrboom", "Mr. Boom"}, {"gzdoom", "GZDoom"}, {"openbor", "OpenBOR"},
        {"cavestory", "Cave Story"}, {"xrick", "XRick"}, {"moonlight", "Moonlight"},
    };
    auto it = friendly.find(lower(name));
    if (it != friendly.end()) return it->second;
    return titleCase(prettify(name));
}

// Name shown on a systems tile. config.ini may give a system a short label
// ("GBA", "CPS1") when the friendly name is too long for the cell.
static std::string systemTileLabel(const AppConfig& cfg, const std::string& name) {
    auto it = cfg.systems.find(name);
    if (it != cfg.systems.end() && !it->second.label.empty()) return it->second.label;
    return systemDisplayName(cfg, name);
}

// Everything configgen needs for the rom under the cursor: the system folder
// name it knows, the absolute rom path, the gamelist label and the cover the
// in-game HUD can show.
// ------------------------------------------------ RetroArch factory settings
//
// config.ini can carry RetroArch defaults in [core.<core>] and [system.<system>]
// sections; the system section wins over the core one. Just before a game starts
// the launcher writes the merged set to a file on /tmp and passes it with
// --appendconfig. RetroArch applies the appendconfig after retroarch.cfg and
// *under* the override files it stacks on top (config/<library>/<core>.cfg,
// <rom folder>.cfg, <rom>.cfg), so these are genuinely the factory layer: a
// payload update can change them without touching anything the player saved in
// the in-game menu.
static std::string raOverrideText(const AppConfig& cfg, const GameInfo& g) {
    std::unordered_map<std::string, std::string> merged;
    auto core = cfg.raCoreCfg.find(g.core);
    if (core != cfg.raCoreCfg.end())
        for (const auto& kv : core->second) merged[kv.first] = kv.second;
    auto sys = cfg.raSystemCfg.find(g.system);
    if (sys != cfg.raSystemCfg.end())
        for (const auto& kv : sys->second) merged[kv.first] = kv.second;
    if (merged.empty()) return "";

    std::vector<std::string> keys;
    keys.reserve(merged.size());
    for (const auto& kv : merged) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());   // stable file, so relaunches differ little

    std::string out;
    out += "# RetroArch defaults for " + g.system + " with core " + g.core + "\n";
    out += "# written by the launcher from config.ini; the in-game menu saves its\n";
    out += "# own settings on top of these.\n";
    for (const auto& k : keys)
        out += k + " = \"" + merged[k] + "\"\n";
    return out;
}

// Returns the --appendconfig path for this launch, or "" when there is nothing
// to seed. /tmp is tmpfs inside the chroot, so this costs no card writes.
static std::string raOverrideFile(const AppConfig& cfg, const GameInfo& g) {
    if (cfg.launch.overrideFile.empty()) return "";
    std::string text = raOverrideText(cfg, g);
    if (text.empty()) return "";
    std::ofstream f(cfg.launch.overrideFile);
    if (!f) return "";
    f << text;
    f.flush();
    return cfg.launch.overrideFile;
}

static GameInfo buildGameInfo(const AppConfig& cfg, const AppState& st) {
    GameInfo gi;
    const std::string rom = st.roms[st.idx];
    gi.system = st.curSystem;
    gi.systemName = systemDisplayName(cfg, st.curSystem);
    std::string sysDir = joinPath(cfg.romsDir, st.curSystem);
    gi.rom = joinPath(sysDir, rom);
    gi.name = romLabel(st, rom, cfg);

    const RomMeta* m = romMeta(st, rom);
    if (m && !m->image.empty()) {
        std::string img = m->image;
        if (startsWith(img, "./")) img = img.substr(2);
        gi.thumbnail = (img[0] == '/') ? img : joinPath(sysDir, img);
    }
    if (gi.thumbnail.empty() && st.curSysConfig && !st.curSysConfig->coverDir.empty())
        gi.thumbnail = matchCoverFile(joinPath(sysDir, st.curSysConfig->coverDir), pathStem(rom));
    if (!gi.thumbnail.empty() && !fileExists(gi.thumbnail)) gi.thumbnail.clear();

    // config.ini may pin an emulator or a core for this system; without them
    // configgen uses its own defaults. A `command` here launches straight from
    // the shell instead of going through configgen.
    if (st.curSysConfig) {
        gi.emulator = st.curSysConfig->emulator;
        gi.core = st.curSysConfig->core;
        gi.command = st.curSysConfig->command;
    }
    // RetroArch factory settings for this core/system (config.ini [core.*] and
    // [system.*]); empty when the emulator is not RetroArch or nothing is set.
    gi.appendConfig = raOverrideFile(cfg, gi);
    return gi;
}

// The frame that stays on screen while the emulator runs: the view is still
// there, dimmed, with the game's name in the middle. launchGame() blocks until
// the emulator exits, so this is the last thing the launcher draws until the
// view comes back.
static void drawLaunchPanel(UI& ui, const AppConfig& cfg, const GameInfo& g) {
    const int W = cfg.logicalW, H = cfg.logicalH;
    // Almost black: the view is still there behind it, but the game name is the
    // only thing the player can read while the emulator boots.
    ui.dim(0, 0, W, H, 240);
    int big = clampi(fontPx(cfg, 0.055, cfg.titleScale), 12, 40);
    int small = clampi(fontPx(cfg, 0.026, cfg.chromeScale), 9, 18);
    std::string name = g.name.empty() ? prettify(pathStem(g.rom)) : g.name;
    // The core is named too: a system can have more than one, and the player
    // just picked one in the View panel.
    std::string sub = g.systemName;
    if (!g.core.empty()) {
        std::string label = coreDisplayName(g.core);
        auto it = cfg.systems.find(g.system);
        if (it != cfg.systems.end())
            for (const auto& c : coreChoicesFor(cfg, it->second))
                if (c.core == g.core) { label = c.label; break; }
        sub += "  ·  " + label;
    }
    // Stack the two lines by their measured heights and centre the block, so
    // the pair never collides however large the text scales get (fixed offsets
    // around H/2 overlap once the title font outgrows its band).
    int nameH = ui.textH(big, Face::DISPLAY);
    int subH = ui.textH(small, Face::BODY);
    int gap = clampi((int)(cfg.logicalH * 0.015f), 4, 16);
    int top = (H - (nameH + gap + subH)) / 2;
    ui.text(W / 2, top, name, big, hex(0xE9C467), Face::DISPLAY, Align::CENTER);
    ui.text(W / 2, top + nameH + gap, sub, small, hex(0x93a3b4, 210), Face::BODY, Align::CENTER);
    ui.text(W / 2, H - (int)(cfg.logicalH * 0.05f), "STARTING",
           clampi(fontPx(cfg, 0.02, cfg.chromeScale), 8, 14), hex(0x93a3b4, 150), Face::BODY, Align::CENTER);
}

// Where the hint band starts, in logical pixels. Shared by the shade and the rule
// line so the two always agree.
static int hintShadeTop(const AppConfig& cfg, UI& ui) {
    int font = clampi(fontPx(cfg, 0.024, cfg.chromeScale), 10, 20);
    int textH = ui.textH(font, Face::BODY);
    int y = cfg.logicalH - textH - clampi((int)(cfg.logicalH * 0.018f), 6, 14);
    int ruleY = y - clampi((int)(cfg.logicalH * 0.02f), 6, 12);
    return ruleY - clampi((int)(cfg.logicalH * 0.055f), 12, 30);
}

// Borderless dark band under the hint bar. The lower half of the band is at full
// opacity and the upper half fades to nothing with a cosine curve (zero slope at
// both ends), so there is no edge anywhere: the backdrop just fades into the bar.
// The band is the full width of the view, so the only "edges" are the bezel.
static void drawHintShade(UI& ui, const AppConfig& cfg, int top, int W, int H) {
    if (!cfg.hintShade || cfg.hintShadeAlpha <= 0 || top >= H) return;
    if (top < 0) top = 0;
    static const double kPi = 3.141592653589793;
    int rows = H - top;
    int solid = rows / 2;          // rows nearest the bottom keep full opacity
    int ramp = rows - solid;
    Uint8 full = (Uint8)cfg.hintShadeAlpha;
    for (int i = 0; i < rows; i++) {
        int fromBottom = rows - 1 - i;
        Uint8 a = full;
        if (fromBottom >= ramp) {
            double u = double(fromBottom - ramp) / double(ramp > 0 ? ramp : 1);
            a = (Uint8)(full * (1.0 + std::cos(kPi * u)) * 0.5 + 0.5);
        }
        if (a) ui.rect(0, top + i, W, 1, Col{0, 0, 0, a});
    }
}

// Controller hint bar along the bottom of every view, in the same style as the
// menu footer: the key in the accent colour, then what it does.
static void drawKeyHints(UI& ui, const AppConfig& cfg, const AppState& st, int W, int H) {
    // The bar is drawn even while the menu or the view panel is open: those panels
    // are opaque and full height, so it simply sits behind them. Hiding it here is
    // what made it blink out on the frame the panel starts sliding in.
    if (!cfg.showHints) return;
    struct Hint { const char* key; const char* action; };
    // Keys the onboard pad actually has: no L1/R1 or L2/R2 triggers, so the bar
    // lists the d-pad, the four face buttons and Select as a modifier. Short
    // wording keeps every hint on one line on a 320x240 panel.
    static const Hint sysHints[] = {
        {"DPAD", "NAV"}, {"A", "ENTER"}, {"SEL", "VIEW"}, {"START", "MENU"}};
    static const Hint romHints[] = {
        {"DPAD", "NAV"}, {"A", "PLAY"}, {"B", "BACK"}, {"SEL", "VIEW"},
        {"SEL+D", "FAV"}, {"START", "MENU"}};
    const Hint* hints = st.mode == AppState::Mode::Systems ? sysHints : romHints;
    size_t n = st.mode == AppState::Mode::Systems ? sizeof(sysHints) / sizeof(sysHints[0])
                                                 : sizeof(romHints) / sizeof(romHints[0]);
    int font = clampi(fontPx(cfg, 0.024, cfg.chromeScale), 10, 20);
    int padX = (int)(cfg.logicalW * 0.02f);
    const int gap = 12;                      // space between two hint pairs
    const int avail = W - 2 * padX;
    // Width of the bar from hint `from` up to (not including) `to`.
    auto lineW = [&](int f, size_t from, size_t to) {
        int total = 0;
        for (size_t i = from; i < to; i++)
            total += ui.textW(hints[i].key, f, Face::BODY) +
                     ui.textW(hints[i].action, f, Face::BODY) + gap;
        return total - gap;
    };
    // Shrinking the bar until every hint fits means raising the text scale does
    // not silently drop the last keys. Only if even the smallest type runs out of
    // width do the hints wrap onto a second line inside the band.
    while (font > 9 && lineW(font, 0, n) > avail) --font;
    bool wrap = lineW(font, 0, n) > avail;
    size_t split = n;
    if (wrap) {
        for (size_t i = 1; i < n; i++)
            if (lineW(font, 0, i) <= avail) split = i;
        while (split > 1 && lineW(font, split, n) > avail) --split;
    }
    int textH = ui.textH(font, Face::BODY);
    int y = H - textH - clampi((int)(cfg.logicalH * 0.018f), 6, 14);
    int ruleY = y - clampi((int)(cfg.logicalH * 0.02f), 6, 12);
    // The band itself is laid down with the background, so nothing drawn later is
    // dimmed by it; only the old rule line is still needed here, and only when
    // there is no band and the hints fit on one line.
    if (!cfg.hintShade && !wrap)
        ui.line(padX, ruleY, W - padX, ruleY, hex(0x9fb0c0, 60));
    const Col keyCol = hex(cfg.highlightColor, 210);
    const Col actCol = hex(0x9fb0c0, 160);
    auto drawLine = [&](size_t from, size_t to, int yy) {
        int x = padX;
        for (size_t i = from; i < to; i++) {
            int kw = ui.textW(hints[i].key, font, Face::BODY);
            int aw = ui.textW(hints[i].action, font, Face::BODY);
            if (x + kw + aw + 8 > W - padX) break;  // no room: stop, keep the first hints
            ui.text(x, yy, hints[i].key, font, keyCol, Face::BODY, Align::LEFT);
            ui.text(x + kw + 6, yy, hints[i].action, font, actCol, Face::BODY, Align::LEFT);
            x += kw + aw + gap;
        }
    };
    if (wrap) {
        drawLine(0, split, y - textH - 2);
        drawLine(split, n, y);
    } else {
        drawLine(0, n, y);
    }
}

static void drawUI(const AppConfig& cfg, AppState& st, UI& ui, double dt, const std::string& baseDir) {
    const int W = cfg.logicalW, H = cfg.logicalH;
    // Background: clear, then a theme image (per-system or global default) or a
    // procedural gradient fallback, with an optional dim overlay for legibility.
    ui.clear(hex(0x141a22));
    std::string theme = cfg.defaultBackground;
    if (st.mode == AppState::Mode::Systems)
        theme = cfg.systemsBackground.empty() ? cfg.defaultBackground : cfg.systemsBackground;
    else if (st.mode == AppState::Mode::RomList && st.curSysConfig)
        theme = st.curSysConfig->background.empty() ? cfg.defaultBackground : st.curSysConfig->background;
    SDL_Texture* bg = st.backgrounds.load(theme);
    if (bg) {
        ui.blit(bg, 0, 0, W, H);
        if (cfg.backgroundOverlay > 0) ui.dim(0, 0, W, H, cfg.backgroundOverlay);
    } else {
        drawGradient(ui.getRenderer(), W, H, hex(0x1a2433), hex(0x0e141d));
    }
    // The hint bar's band goes down before anything else is drawn, so the list,
    // the captions and the hint text all sit on top of it rather than being dimmed
    // by it. It is not hidden when the menu or the view panel is open - those
    // panels overlay it the way they overlay the rest of the content, so the bar
    // never blinks out while they slide in or out.
    if (cfg.showHints) drawHintShade(ui, cfg, hintShadeTop(cfg, ui), W, H);
    // Draw title (system name/logo)
    int padX = cfg.logicalW * 0.02f;
    int padY = cfg.logicalH * 0.02f;
    int titleFont = fontPx(cfg, 0.05, cfg.chromeScale);
    if (st.mode == AppState::Mode::Systems) {
        // Always show "Systems" title
        uint32_t sysColor = cfg.themeLayout.systemTextColor;
        if (st.curSysConfig) {
            auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
            if (sysIt != cfg.systemThemeLayouts.end()) {
                sysColor = sysIt->second.systemTextColor;
            }
        }
        ui.text(padX, padY, "Systems", titleFont, hex(sysColor));
    } else if (st.mode == AppState::Mode::RomList && st.curSysConfig) {
        // Title config (system-specific or global). The console name is the
        // top-left title of every rom view; a theme logo replaces the text when
        // one is configured and actually present.
        SystemTitleConfig titleCfg = cfg.themeLayout.title;
        uint32_t titleColor = titleCfg.textColor;
        if (st.curSysConfig) {
            auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
            if (sysIt != cfg.systemThemeLayouts.end()) {
                titleCfg = sysIt->second.title;
                if (sysIt->second.systemTextColor) titleColor = sysIt->second.systemTextColor;
            }
        }
        // The system name is header chrome, not a headline: it shares the status
        // row's size and sits on the same line, so the header is one shallow row and
        // the cover-flow fan can start a few pixels under it. A theme may ask for a
        // smaller name, never a taller one - a taller one would push the fan down.
        int titleX = titleCfg.x > 0 ? (int)titleCfg.x : padX;
        int titleY = padY;
        int font = titleCfg.fontSize > 0 ? (int)(titleCfg.fontSize * cfg.chromeScale)
                                         : headerFontPx(cfg);
        font = std::min(font, headerFontPx(cfg));
        std::string title = systemDisplayName(cfg, st.curSystem);

        std::string logoPath;
        if (titleCfg.visible && !titleCfg.logo.empty()) {
            logoPath = joinPath(baseDir, "themes/" + st.curSysConfig->name + "/media/logos/" + titleCfg.logo);
            if (!fileExists(logoPath)) logoPath = joinPath(baseDir, "themes/logos/" + titleCfg.logo);
            if (!fileExists(logoPath)) logoPath = joinPath(baseDir, "themes/" + titleCfg.logo);
        }
        if (!logoPath.empty() && fileExists(logoPath)) {
            SDL_Surface* logoSur = IMG_Load(logoPath.c_str());
            if (logoSur) {
                SDL_Texture* logoTex = SDL_CreateTextureFromSurface(ui.getRenderer(), logoSur);
                SDL_FreeSurface(logoSur);
                if (logoTex) {
                    // Scale the logo to the title height.
                    int logoW, logoH;
                    SDL_QueryTexture(logoTex, nullptr, nullptr, &logoW, &logoH);
                    float scale = (float)font / (float)logoH;
                    SDL_Rect logoRect{titleX, titleY, (int)(logoW * scale), font};
                    SDL_RenderCopy(ui.getRenderer(), logoTex, nullptr, &logoRect);
                    SDL_DestroyTexture(logoTex);
                }
            }
        } else {
            ui.text(titleX, titleY, title, font, hex(titleColor));
        }
    }
    // Status cluster (top right): the position line, then the Wi-Fi, Bluetooth
    // and battery widgets. The board's RTC resets to its 2011 default on every
    // boot, so the time is not worth the space: in a rom view that slot carries
    // where the selection sits in the system instead - year, genre and the
    // index/total position. Everything on this row is the same size, which is
    // what keeps the header shallow enough for the fan to start just under it.
    {
        int statusFont = headerFontPx(cfg);
        int boxH = ui.textH(statusFont, Face::BODY);
        int gap = int(cfg.logicalH * 0.012f);
        int wifiW = int(boxH * 1.4f);
        int btW = std::max(6, int(boxH * 0.85f));   // wider than the rune's natural
                                                     // proportion: it read too thin
                                                     // next to the Wi-Fi glyph
        int batH = boxH;
        int batW = int(batH * 1.7f);
        std::string pct = st.status.battery < 0 ? std::string("-")
                                                : std::to_string(st.status.battery) + "%";
        std::string statusStr = st.status.clock;
        if (st.mode == AppState::Mode::RomList && !st.roms.empty() &&
            st.idx >= 0 && st.idx < (int)st.roms.size()) {
            const RomMeta* m = romMeta(st, st.roms[st.idx]);
            std::string parts;
            if (m && m->year > 0) parts = std::to_string(m->year);
            if (m && !m->genre.empty()) {
                if (!parts.empty()) parts += "  ";
                parts += m->genre;
            }
            std::string pos = std::to_string(st.idx + 1) + "/" + std::to_string((int)st.roms.size());
            if (!parts.empty()) parts += "  ";
            statusStr = parts + pos;
        }
        int pctW = ui.textW(pct, statusFont, Face::BODY);
        int statusW = ui.textW(statusStr, statusFont, Face::BODY);
        // A widget is only drawn when the board actually has the hardware: no
        // wireless interface means no Wi-Fi glyph, no power_supply entry means no
        // battery, no KNULLI Bluetooth key means no rune. Boards that report the
        // hardware keep showing it even when the value is forced from config.ini.
        bool showWifi = cfg.statusWifi >= 0 || !st.status.wifiName.empty();
        bool showBat = cfg.statusBattery >= 0 || st.status.battery >= 0;
        bool showBt = cfg.statusBt >= 0 || st.status.bt >= 0;
        if (cfg.statusVisible) {
            int total = statusW;
            if (showWifi) total += wifiW + gap;
            if (showBt) total += btW + gap;
            if (showBat) total += batW + 2 + pctW + gap;
            int x = W - padX - total;
            int y = padY;
            ui.text(x, y, statusStr, statusFont, hex(0xdfe6ee, 220), Face::BODY, Align::LEFT);
            if (statusW > 0) x += statusW + gap;
            if (showWifi) {
                drawWifiGlyph(ui, x, y, wifiW, boxH, st.status.wifi ? hex(0x6fd6a1, 230) : hex(0x8b98a6, 120));
                x += wifiW + gap;
            }
            if (showBt) {
                drawBtGlyph(ui, x, y, btW, boxH, st.status.bt == 1 ? hex(0x5aa7e6, 230) : hex(0x8b98a6, 120));
                x += btW + gap;
            }
            if (showBat) {
                Col batFill = batteryColor(st.status.battery);
                Col batBorder = st.status.charging ? hex(0x7fc9e0, 220) : hex(0x9fb0c0, 170);
                drawBatteryGlyph(ui, x, y, batW, batH, st.status.battery, batFill, batBorder);
                x += batW + 2;
                ui.text(x, y, pct, statusFont, batFill, Face::BODY, Align::LEFT);
            }
        }
    }
    // List items: the row pitch is the height of the rom name plus a gap, so the
    // number of lines follows the text size (see listRowH/listLines).
    // Systems grid view: uniform cards of system icons + labels on the systems
    // screen (G toggles it with the horizontal strip), mirroring the rom grid.
    if (st.mode == AppState::Mode::Systems && st.systemsGrid) {
        int totalItems = (int)st.systems.size();
        if (totalItems > 0) {
            GridGeom g = systemsGridGeom(cfg, viewSettings(st));
            int gridCols = g.cols;
            int gridRows = g.rows;
            int gridX = (int)g.area.x;
            int gridY = (int)g.area.y;
            int gridW = (int)g.area.w;
            int gridH = (int)g.area.h;
            int gap = 12;
            int cellW = (gridW - gap * (gridCols - 1)) / gridCols;
            int cellH = (gridH - gap * (gridRows - 1)) / gridRows;
            int textSz = std::max(10, fontPx(cfg, 0.022, cfg.titleScale));
            const int cardPad = 6;
            int labelH = textSz + 10;
            int totalRows = (totalItems + gridCols - 1) / gridCols;
            int visibleRows = std::clamp(gridRows, 1, totalRows);
            int maxScroll = std::max(0, totalRows - visibleRows);
            st.sysGridScroll = std::clamp(st.sysGridScroll, 0, maxScroll);
            uint32_t sysColor = cfg.themeLayout.systemTextColor;
            if (st.curSysConfig) {
                auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                if (sysIt != cfg.systemThemeLayouts.end()) sysColor = sysIt->second.systemTextColor;
            }
            SDL_Rect gClip{gridX, gridY, gridW, gridH};
            SDL_RenderSetClipRect(ui.getRenderer(), &gClip);
            for (int row = 0; row < visibleRows; ++row) {
                for (int col = 0; col < gridCols; ++col) {
                    int sysIdx = (st.sysGridScroll + row) * gridCols + col;
                    if (sysIdx >= totalItems) break;
                    int drawX = gridX + col * (cellW + gap);
                    int drawY = gridY + row * (cellH + gap);
                    bool isCurrent = (row == st.sysGridRow && col == st.sysGridCol);
                    ui.box(drawX, drawY, cellW, cellH, hex(0x1A232E), isCurrent ? hex(cfg.highlightColor) : hex(0x394453), 1);
                    int iconAreaH = cellH - labelH - cardPad;
                    SDL_Texture* tex = st.covers.loadCover(cfg.systems.at(st.systems[sysIdx]), st.systems[sysIdx]);
                    if (tex) {
                        int tw = 1, th = 1;
                        if (!st.covers.getTextureSize(tex, tw, th) || tw <= 0 || th <= 0) { tw = 1; th = 1; }
                        float scale = std::min((float)(cellW - 2 * cardPad) / tw, (float)iconAreaH / th);
                        int iconW = std::max(1, (int)(tw * scale));
                        int iconH = std::max(1, (int)(th * scale));
                        int iconX = drawX + (cellW - iconW) / 2;
                        int iconY = drawY + cardPad + (iconAreaH - iconH) / 2;
                        SDL_Rect imgR{iconX, iconY, iconW, iconH};
                        SDL_RenderCopy(ui.getRenderer(), tex, nullptr, &imgR);
                        // System name inside the card, along its bottom edge.
                        ui.textFit(drawX + cellW / 2, drawY + cellH - textSz - 4, cellW - 12,
                                   systemTileLabel(cfg, st.systems[sysIdx]), textSz, hex(sysColor), Face::DISPLAY, Align::CENTER);
                    } else {
                        // No console art available: the name is the tile art.
                        ui.textFit(drawX + cellW / 2, drawY + (cellH - labelH) / 2, cellW - 16,
                                   systemTileLabel(cfg, st.systems[sysIdx]), std::max(textSz, fontPx(cfg, 0.05, cfg.chromeScale)),
                                   hex(sysColor), Face::DISPLAY, Align::CENTER);
                    }
                }
            }
            SDL_RenderSetClipRect(ui.getRenderer(), nullptr);
            // Page indicators when the grid can scroll up/down.
            if (st.sysGridScroll > 0)
                ui.text(gridX + gridW / 2, gridY - 14, "\xe2\x86\x91", fontPx(cfg, 0.025, cfg.chromeScale), hex(sysColor, 128), Face::BODY, Align::CENTER);
            if (st.sysGridScroll < maxScroll)
                ui.text(gridX + gridW / 2, gridY + gridH + 4, "\xe2\x86\x93", fontPx(cfg, 0.025, cfg.chromeScale), hex(sysColor, 128), Face::BODY, Align::CENTER);
        }
    }
    if (st.mode == AppState::Mode::Systems && !st.systemsGrid) {
        int totalItems = (int)st.systems.size();
        if (totalItems > 0) {
            int padX = (int)(cfg.logicalW * 0.02f);
            int numTiles = systemsStripTiles(cfg, st);
            const LayoutRect& sArea = cfg.themeLayout.horizontalArea;
            int hX = sArea.x > 0 ? (int)sArea.x : padX;
            int hW = sArea.w > 0 ? (int)sArea.w : cfg.logicalW - padX*2;
            int hY = sArea.y > 0 ? (int)sArea.y : (int)(cfg.logicalH * 0.22f);
            int hH = sArea.h > 0 ? (int)sArea.h : (int)(cfg.logicalH * 0.62f);
            int gap = cfg.themeLayout.horizontalGap;  // horizontal spacing between tiles
            int coverW = std::max(1, (hW - gap * (numTiles - 1)) / numTiles);
            int totalCoverWidth = numTiles * (coverW + gap) - gap;
            int textSz = std::max(10, fontPx(cfg, 0.022, cfg.titleScale));
            const int cardPad = 8;               // padding between card edge and icon
            int labelH = textSz + 12;            // band inside the card for the system name
            // Uniform tile height: a ~4:3 icon plus the label band, capped by the strip.
            int tileH = std::min(hH, (int)(coverW * 0.75f) + labelH + 2 * cardPad);
            int stripTop = hY + (hH - tileH) / 2; // center the uniform tiles in the strip
            int visibleCount = numTiles;
            int maxScroll = std::max(0, totalItems - visibleCount);
            bool cyclic = systemsStripWrap(cfg, st) && totalItems > visibleCount;
            if (!cyclic) st.scrollX = std::max(0, std::min(st.scrollX, maxScroll));
            float scrollAnimX = st.scrollAnimating ? st.scrollAnimX : (float)st.scrollX;
            if (st.scrollAnimating) {
                float diff = (float)st.scrollX - scrollAnimX;
                // Snap only when the remaining offset is under half a pixel (measured
                // in pixels, not slots, like the rom horizontal view), so the strip
                // eases smoothly all the way into position instead of jumping.
                if (std::fabs(diff) * (float)(coverW + gap) < 0.5f) {
                    // A cyclic strip scrolls through unbounded positions (-1, N, N+1...);
                    // fold back into [0, N) once settled so the numbers never grow.
                    if (cyclic) st.scrollX = wrapIndex(st.scrollX, totalItems);
                    scrollAnimX = (float)st.scrollX;
                    st.scrollAnimating = false;
                    st.scrollAnimX = scrollAnimX;
                } else {
                    scrollAnimX += diff * (1.0f - std::exp(-12.0f * (float)dt));
                    st.scrollAnimX = scrollAnimX;
                }
            }
            int firstSlot = (int)std::floor(scrollAnimX) - 1;
            int lastSlot = (int)std::ceil(scrollAnimX) + numTiles;
            if (!cyclic) {
                firstSlot = std::max(firstSlot, 0);
                lastSlot = std::min(lastSlot, totalItems - 1);
            }
            // Clip horizontally (tiles sliding in/out must not bleed past the strip)
            // but extend it vertically so zoomed tiles and labels are not cut off.
            SDL_Rect hClip{hX, stripTop - 40, hW, tileH + 80};
            SDL_RenderSetClipRect(ui.getRenderer(), &hClip);
            uint32_t sysColor = cfg.themeLayout.systemTextColor;
            if (st.curSysConfig) {
                auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                if (sysIt != cfg.systemThemeLayouts.end()) sysColor = sysIt->second.systemTextColor;
            }
            for (int slot = firstSlot; slot <= lastSlot; ++slot) {
                // In a cyclic strip slots map onto systems modulo N.
                int sysIdx = cyclic ? wrapIndex(slot, totalItems) : slot;
                float tileX = (float)hX + ((float)slot - scrollAnimX) * (float)(coverW + gap) + (float)(hW - totalCoverWidth) / 2.0f;
                bool isCurrent = (sysIdx == st.idx);
                // Zoom eases per tile: the outgoing card shrinks while the incoming
                // one grows, matching the strip slide (no pop on selection change).
                float zoomFactor = easeTileZoom(st.tileZoom, sysIdx, isCurrent ? 1.15f : 1.0f, (float)dt);
                if (zoomFactor == 1.0f) st.tileZoom.erase(sysIdx);
                int cellW = coverW, cellH = tileH;
                int drawX = (int)std::lround(tileX), drawY = stripTop;
                if (isCurrent) {
                    cellW = (int)(coverW * zoomFactor);
                    cellH = (int)(tileH * zoomFactor);
                    drawX = (int)std::lround(tileX) - (cellW - coverW) / 2;
                    drawY = stripTop - (cellH - tileH) / 2;
                }
                // Uniform card: every tile has the exact same size.
                ui.box(drawX, drawY, cellW, cellH, hex(0x1A232E), isCurrent ? hex(cfg.highlightColor) : hex(0x394453), 1);
                int iconAreaH = cellH - labelH - cardPad;
                SDL_Texture* tex = st.covers.loadCover(cfg.systems.at(st.systems[sysIdx]), st.systems[sysIdx]);
                if (tex) {
                    int tw = 1, th = 1;
                    if (!st.covers.getTextureSize(tex, tw, th) || tw <= 0 || th <= 0) {
                        tw = 1; th = 1;
                    }
                    float scale = std::min((float)(cellW - 2 * cardPad) / tw, (float)iconAreaH / th);
                    int iconW = std::max(1, (int)(tw * scale));
                    int iconH = std::max(1, (int)(th * scale));
                    int iconX = drawX + (cellW - iconW) / 2;
                    int iconY = drawY + cardPad + (iconAreaH - iconH) / 2;
                    SDL_Rect imgR{iconX, iconY, iconW, iconH};
                    SDL_RenderCopy(ui.getRenderer(), tex, nullptr, &imgR);
                    // System name sits inside the card, along its bottom edge.
                    ui.textFit(drawX + cellW / 2, drawY + cellH - textSz - 5, cellW - 16,
                               systemTileLabel(cfg, st.systems[sysIdx]), textSz, hex(sysColor), Face::DISPLAY, Align::CENTER);
                } else {
                    // No console art available: the name is the tile art.
                    ui.textFit(drawX + cellW / 2, drawY + (cellH - labelH) / 2, cellW - 16,
                               systemTileLabel(cfg, st.systems[sysIdx]), std::max(textSz, fontPx(cfg, 0.05, cfg.chromeScale)),
                               hex(sysColor), Face::DISPLAY, Align::CENTER);
                }
            }
            SDL_RenderSetClipRect(ui.getRenderer(), nullptr);
            if (cyclic || st.scrollX > 0) {
                ui.text(hX - 20, hY + hH / 2, "\xe2\x86\x90", fontPx(cfg, 0.03, cfg.chromeScale), hex(sysColor, 128), Face::BODY, Align::RIGHT);
            }
            if (cyclic || st.scrollX < maxScroll) {
                ui.text(hX + hW + 15, hY + hH / 2, "\xe2\x86\x92", fontPx(cfg, 0.03, cfg.chromeScale), hex(sysColor, 128), Face::BODY, Align::LEFT);
            }
        }
    }
    if (st.mode == AppState::Mode::RomList) {
        // Get theme layout (system-specific or global)
        LayoutRect listArea = cfg.themeLayout.listArea;
        LayoutRect coverArea = cfg.themeLayout.coverArea;
        LayoutRect infoArea = cfg.themeLayout.infoArea;
        if (st.curSysConfig) {
            auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
            if (sysIt != cfg.systemThemeLayouts.end()) {
                const SystemThemeConfig& stl = sysIt->second;
                listArea = stl.listArea;
                coverArea = stl.coverArea;
                infoArea = stl.infoArea;
            }
        }
            // Only draw list items if not in grid, horizontal or cover flow view
            // or if there are no ROMs
            if ((!st.gridView || st.roms.empty()) && !st.horizontalView && !st.coverFlowView) {
                uint32_t listColor = cfg.themeLayout.listTextColor;
                if (st.curSysConfig) {
                    auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                    if (sysIt != cfg.systemThemeLayouts.end()) {
                        listColor = sysIt->second.listTextColor;
                    }
                }
                int totalItems = (int)st.roms.size();
                int listX = (int)listArea.x;
                int listY = (int)listArea.y;
                int listH = listAvailableHeight(ui, cfg, listArea);
                // The text column stops short of the cover box, so the selection
                // highlight and a scrolling name never run under the cover art.
                int textGap = clampi((int)(cfg.logicalH * 0.03f), 10, 30);
                int listW = (int)listArea.w;
                if (coverArea.x > listX)
                    listW = std::min(listW, (int)coverArea.x - listX - textGap);
                listW = std::max(40, listW);
                int textSz = listTextSize(cfg);
                int rowH = listRowH(ui, cfg);
                int lineH = ui.textH(textSz, Face::BODY);
                int visibleItems = std::max(1, (listH - lineH) / rowH + 1);
                if (getenv("LAUNCHER_DEBUG"))
                    std::fprintf(stderr, "list: area %dx%d font %d line %d row %d -> %d lines\n",
                                 listW, listH, textSz, lineH, rowH, visibleItems);
                // The View panel can shrink the number of lines shown.
                int lines = viewSettings(st).lines;
                if (lines > 0) visibleItems = std::min(visibleItems, lines);
                if (visibleItems < 1) visibleItems = 1;
                int startIdx = std::max(0, st.idx - visibleItems / 2);
                int endIdx = std::min(startIdx + visibleItems, totalItems);
                SDL_Rect listClip{listX, listY, listW, listH};
                SDL_RenderSetClipRect(ui.getRenderer(), &listClip);
                for (int i=startIdx; i<endIdx; ++i) {
                    int screenIdx = i - startIdx;
                    int yTop = listY + screenIdx * rowH;
                    int textY = yTop;
                    if (i==st.idx) ui.rect(listX, yTop, listW, rowH, hex(0x555555, 128));
                    std::string name = romLabel(st, st.roms[i], cfg);
                    // A marked title carries the star in front of its name, and the
                    // name starts after it so the two never collide.
                    int nameX = listX;
                    int nameW = listW;
                    if (isFavorite(st, st.roms[i])) {
                        int sr = clampi((int)(rowH * 0.24f), 3, 7);
                        drawStar(ui, listX + sr + 1, yTop + rowH / 2, sr, hex(cfg.highlightColor, 230));
                        nameX = listX + 2 * sr + 4;
                        nameW = std::max(20, listW - (nameX - listX));
                    }
                    if (i == st.idx) {
                        float scrollSpeed = cfg.logicalW * 0.15f;
                        int fw = ui.textW(name, textSz, Face::BODY);
                        if (fw > nameW) {
                            switch (st.marquee.state) {
                            case AppState::Marquee::State::Waiting:
                                st.marquee.timer += (float)dt;
                                if (st.marquee.timer >= 1.0f) {
                                    st.marquee.state = AppState::Marquee::State::Scrolling;
                                    st.marquee.timer = 0;
                                    st.marquee.offset = 0;
                                }
                                break;
                            case AppState::Marquee::State::Scrolling:
                                st.marquee.offset += (float)(scrollSpeed * (float)dt);
                                if (st.marquee.offset >= fw - nameW) {
                                    st.marquee.offset = fw - nameW;
                                    st.marquee.state = AppState::Marquee::State::Paused;
                                    st.marquee.timer = 0;
                                }
                                break;
                            case AppState::Marquee::State::Paused:
                                st.marquee.timer += (float)dt;
                                if (st.marquee.timer >= 1.0f) {
                                    st.marquee.state = AppState::Marquee::State::Resetting;
                                    st.marquee.timer = 0;
                                }
                                break;
                            case AppState::Marquee::State::Resetting:
                                st.marquee.offset -= (float)(scrollSpeed * 1.5f * (float)dt);
                                if (st.marquee.offset <= 0) {
                                    st.marquee.offset = 0;
                                    st.marquee.state = AppState::Marquee::State::Waiting;
                                    st.marquee.timer = 0;
                                }
                                break;
                            }
                            int drawX = nameX - (int)st.marquee.offset;
                            ui.text(drawX, textY, name, textSz, hex(listColor));
                        } else {
                            ui.text(nameX, textY, name, textSz, hex(listColor));
                        }
                    } else {
                        ui.text(nameX, textY, name, textSz, hex(listColor));
                    }
                    }
                }
            SDL_RenderSetClipRect(ui.getRenderer(), nullptr);
            // Cover art for the selected rom, plus the gamelist metadata under it
            // (only in the list view: the strip and the fan draw their own art).
            if (st.curSysConfig && !st.gridView && !st.horizontalView && !st.coverFlowView) {
                bool shadowOn = cfg.themeLayout.shadowEnabled;
                int shadowOff = cfg.themeLayout.shadowOffset;
                if (st.curSysConfig) {
                    auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                    if (sysIt != cfg.systemThemeLayouts.end()) {
                        shadowOn = sysIt->second.shadowEnabled;
                        shadowOff = sysIt->second.shadowOffset;
                    }
                }

                // Align the cover column with the first rom label so the cover's
                // top edge sits on the same line as the list text. Metadata stays
                // below the cover, in the remainder of the cover box.
                int firstTextTop = (int)listArea.y;
                int coverTop = std::max((int)coverArea.y, firstTextTop);
                if (coverTop >= (int)coverArea.y + (int)coverArea.h)
                    coverTop = (int)coverArea.y;

                // The metadata viewport ends at the bottom edge of the last visible
                // rom line in the list. That keeps the cover description aligned with
                // the visible text column instead of extending past it toward the
                // hint bar.
                int metadataBottom = lastListTextBottom(ui, cfg, st);
                metadataBottom = std::min(metadataBottom, cfg.logicalH - 12);
                if (metadataBottom < coverTop + 40)
                    metadataBottom = cfg.logicalH - 12;

                int metaFont = clampi(fontPx(cfg, 0.026, cfg.titleScale), 11, 20);
                int metaLineH = metaFont + 5;
                int metaPad = 11;
                int metaW = std::max(24, (int)coverArea.w - 8);
                int metaBudget = clampi((int)(cfg.logicalH * 0.26f), 30, 180);
                int maxMetaLines = std::max(1, (metaBudget - metaPad) / metaLineH);
                const MetaBlock& initialBlock =
                    metaBlock(ui, st, st.roms[st.idx], metaW, metaFont, maxMetaLines,
                              cfg.showDescriptions);
                int metaH = initialBlock.lines.empty() ? 0 : (int)initialBlock.lines.size() * metaLineH + metaPad;
                int coverBottom = std::min(cfg.logicalH - 12, (int)coverArea.y + (int)coverArea.h);
                int covH = std::max((int)(cfg.logicalH * 0.22f), coverBottom - coverTop - metaH);

                int coverVisualBottom = coverTop + covH;

                SDL_Texture* tex = st.covers.loadCover(*st.curSysConfig, st.roms[st.idx]);
                if (tex) {
                    int cw = (int)coverArea.w;
                    int ch = covH;
                    uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[st.idx]);
                    int tw = st.covers.texW.count(h2) ? st.covers.texW[h2] : 1;
                    int th = st.covers.texH.count(h2) ? st.covers.texH[h2] : 1;
                    float scale = std::min((float)cw / tw, (float)ch / th);
                    int drawW = (int)(tw * scale);
                    int drawH = (int)(th * scale);
                    int dx = (int)coverArea.x + (cw - drawW) / 2;
                    int dy = coverTop;

                    if (shadowOn) {
                        uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[st.idx]);
                        SDL_Texture* shadowTex = st.covers.shadowTexCache.count(h2) ? st.covers.shadowTexCache[h2] : nullptr;
                        int shadowW = st.covers.shadowTexW.count(h2) ? st.covers.shadowTexW[h2] : 0;
                        int shadowH = st.covers.shadowTexH.count(h2) ? st.covers.shadowTexH[h2] : 0;
                        drawCachedShadow(ui.getRenderer(), dx, dy, drawW, drawH, shadowTex, shadowW, shadowH, shadowOff);
                    }

                    SDL_Rect rc{dx, dy, drawW, drawH};
                    SDL_RenderCopyEx(ui.getRenderer(), tex, nullptr, &rc, 0.0, nullptr, SDL_FLIP_NONE);
                    coverVisualBottom = dy + drawH;
                }

                int metaTextH = ui.textH(metaFont, Face::BODY);
                int availableMetaHeight = metadataBottom - (coverVisualBottom + metaPad);
                int finalMaxMetaLines = availableMetaHeight >= metaTextH
                                        ? (availableMetaHeight - metaTextH) / metaLineH + 1
                                        : 0;
                const MetaBlock& block =
                    metaBlock(ui, st, st.roms[st.idx], metaW, metaFont, finalMaxMetaLines,
                              cfg.showDescriptions);

                if (!block.lines.empty()) {
                    int metaX = (int)coverArea.x + 4;
                    // Put the metadata just below the drawn cover art, not at the
                    // bottom of the unused cover box. The description viewport is
                    // then allowed to grow down to the bottom edge of the visible
                    // list text.
                    int metaY = coverVisualBottom + metaPad;
                    metaY = std::min(metaY, metadataBottom - ((int)block.lines.size() - 1) * metaLineH - metaTextH);
                    metaY = std::max(metaY, coverTop);
                    ui.line(metaX, metaY - 4, metaX + metaW, metaY - 4, hex(0x394453, 150));
                    for (size_t i = 0; i < block.lines.size(); i++)
                        ui.textFit(metaX, metaY + (int)i * metaLineH, metaW, block.lines[i],
                                   metaFont, block.cols[i], Face::BODY, Align::LEFT);
                }
                if (getenv("LAUNCHER_DEBUG")) {
                    std::fprintf(stderr,
                                 "metadata: cover bottom %d bottom margin %d lines %d\n",
                                 coverVisualBottom, metadataBottom, (int)block.lines.size());
                }
            }
        }
       // Grid view
       if (st.mode == AppState::Mode::RomList && st.gridView && st.roms.size() > 0) {
           GridGeom g = gridGeom(cfg, st.curSysConfig, viewSettings(st));
           LayoutRect gridArea = g.area;
           int gridCols = g.cols;
           int gridRows = g.rows;
           int gridX = (int)gridArea.x;
           int gridY = (int)gridArea.y;
           int gridW = (int)gridArea.w;
           int gridH = (int)gridArea.h;
           int cellW = (gridW - 10 * (gridCols - 1)) / gridCols;
           int cellH = (gridH - 10 * (gridRows - 1)) / gridRows;
           int totalRows = (st.roms.size() + gridCols - 1) / gridCols;
           int visibleRows = gridRows;
           if (visibleRows < 1) visibleRows = 1;
           if (visibleRows > totalRows) visibleRows = totalRows;
          int startIdx = st.scrollY * gridCols;
          if (startIdx < 0) startIdx = 0;
          int endIdx = std::min(startIdx + visibleRows * gridCols, (int)st.roms.size());
          for (int i = startIdx; i < endIdx; ++i) {
              int row = (i - startIdx) / gridCols;
              int col = (i - startIdx) % gridCols;
              int cx = gridX + col * (cellW + 10);
              int cy = gridY + row * (cellH + 10);
              int romIdx = i;
               bool isCurrent = (st.gridRow == row && st.gridCol == col);
               int drawW = cellW - 4;
               int drawH = cellH - 4;
               int drawX = cx;
               int drawY = cy;
               if (isCurrent) {
                   drawW = (int)(cellW * 1.1f) - 4;
                   drawH = (int)(cellH * 1.1f);
                   drawX = cx + (cellW - drawW - 4) / 2;
                   drawY = cy + (cellH - drawH) / 2;
               }
              // Draw cover (track bottom edge for text positioning)
              int textSz = fontPx(cfg, 0.026, cfg.titleScale);
              bool shadowOn = cfg.themeLayout.shadowEnabled;
              int shadowOff = cfg.themeLayout.shadowOffset;
              if (st.curSysConfig) {
                  auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                  if (sysIt != cfg.systemThemeLayouts.end()) {
                      shadowOn = sysIt->second.shadowEnabled;
                      shadowOff = sysIt->second.shadowOffset;
                  }
              }
              int coverBottom = 0;
              int dw = 0, dh = 0, coverY = 0;
              if (st.curSysConfig) {
                  SDL_Texture* tex = st.covers.loadCover(*st.curSysConfig, st.roms[romIdx]);
                  if (tex) {
                      uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[romIdx]);
                      int tw = st.covers.texW.count(h2) ? st.covers.texW[h2] : 1;
                      int th = st.covers.texH.count(h2) ? st.covers.texH[h2] : 1;
                      int textAreaH = ui.textH(textSz, Face::BODY) + 6;
                       int coverH = cellH - textAreaH;
                       float scale = std::min((float)drawW / tw, (float)(drawH - textAreaH) / th);
                       dw = (int)(tw * scale);
                       dh = (int)(th * scale);
                       coverY = drawY + 4 + (coverH - dh) / 2;
                       int imgX = drawX + (drawW-dw)/2;
if (shadowOn) {
                           uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[romIdx]);
                           SDL_Texture* shadowTex = st.covers.shadowTexCache.count(h2) ? st.covers.shadowTexCache[h2] : nullptr;
                           int shadowW = st.covers.shadowTexW.count(h2) ? st.covers.shadowTexW[h2] : 0;
                           int shadowH = st.covers.shadowTexH.count(h2) ? st.covers.shadowTexH[h2] : 0;
                           drawCachedShadow(ui.getRenderer(), imgX, coverY, dw, dh, shadowTex, shadowW, shadowH, shadowOff);
                       }
                      coverBottom = coverY + dh;
                      SDL_Rect rc{imgX, coverY, dw, dh};
                      SDL_RenderCopyEx(ui.getRenderer(), tex, nullptr, &rc, 0.0, nullptr, SDL_FLIP_NONE);
                  }
              }
                std::string name = romLabel(st, st.roms[romIdx], cfg);
                uint32_t romColor = cfg.themeLayout.romListTextColor;
                if (st.curSysConfig) {
                    auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                    if (sysIt != cfg.systemThemeLayouts.end()) {
                        romColor = sysIt->second.romListTextColor;
                    }
                }
                if (coverBottom > 0) {
                    ui.textFit(drawX + drawW / 2, coverBottom + 4, cellW - 12, name, textSz,
                               hex(romColor), Face::BODY, Align::CENTER);
                } else {
                    // No cover art: the ROM name is the tile.
                    ui.box(drawX, drawY, drawW, drawH, hex(0x1A232E),
                           isCurrent ? hex(cfg.highlightColor) : hex(0x394453), 1);
                    ui.textFit(drawX + drawW / 2, drawY + (drawH - textSz) / 2, drawW - 12, name,
                               std::max(textSz, fontPx(cfg, 0.045, cfg.titleScale)), hex(romColor),
                               Face::DISPLAY, Align::CENTER);
                }
              if (isFavorite(st, st.roms[romIdx])) {
                  int sr = clampi((int)(cellH * 0.13f), 4, 9);
                  int sx = drawX + sr + 2, sy = drawY + sr + 2;
                  drawFilledCircle(ui, sx, sy, sr + 1, hex(0x141a22, 190));
                  drawStar(ui, sx, sy, sr, hex(cfg.highlightColor, 240));
              }
          }
    }
    // Horizontal cover art view
    if (st.mode == AppState::Mode::RomList && st.horizontalView && st.roms.size() > 0) {
        bool shadowOn = cfg.themeLayout.shadowEnabled;
        int shadowOff = cfg.themeLayout.shadowOffset;
        if (st.curSysConfig) {
            auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
            if (sysIt != cfg.systemThemeLayouts.end()) {
                shadowOn = sysIt->second.shadowEnabled;
                shadowOff = sysIt->second.shadowOffset;
            }
        }
        HorizontalLayout hl = horizontalLayout(cfg, st.curSysConfig, viewSettings(st));
        LayoutRect hArea = hl.area;
        int horizontalTiles = hl.tiles;
        int totalItems = (int)st.roms.size();
        bool cyclic = horizontalCyclic(hl, totalItems);
        int hX = (int)hArea.x;
        int hY = (int)hArea.y;
        int hW = (int)hArea.w;
        int hH = (int)hArea.h;
        int gap = hl.gap;  // cartridge spacing (theme-configurable via hlist_gap)
        int coverW = std::max(1, (hW - gap * (horizontalTiles - 1)) / horizontalTiles);
        int coverH = hH;
        int totalCoverWidth = horizontalTiles * (coverW + gap) - gap;
        int startX = hX;
        int visibleCount = horizontalTiles;
        int maxScroll = std::max(0, totalItems - visibleCount);
        // Fewer roms than slots (a system with one or two games): the row would
        // otherwise hug the left edge of the strip, so centre the cartridges.
        if (totalItems < horizontalTiles) {
            int groupW = totalItems * (coverW + gap) - gap;
            if (groupW > 0 && groupW < hW) startX = hX + (hW - groupW) / 2;
        }
        if (getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "strip tiles=%d items=%d coverW=%d hW=%d startX=%d anim=%.2f\n",
                         horizontalTiles, totalItems, coverW, hW, startX, st.scrollAnimX);
        // Smooth animation: ease scrollAnimX toward scrollX. Frame-rate independent,
        // and snaps once the remaining distance is under half a pixel.
        if (st.scrollAnimating) {
            const float speed = 12.0f;
            float step = (float)(coverW + gap);
            float diff = (float)st.scrollX - st.scrollAnimX;
            if (std::fabs(diff) * step < 0.5f) {
                // A cyclic list scrolls through unbounded positions (-1, N, N+1...);
                // fold back into [0, N) once settled so the numbers never grow.
                if (cyclic) st.scrollX = wrapIndex(st.scrollX, totalItems);
                st.scrollAnimX = (float)st.scrollX;
                st.scrollAnimating = false;
            } else {
                st.scrollAnimX += diff * (1.0f - std::exp(-speed * (float)dt));
            }
        }
        // Tile zoom is eased per tile in the draw loop below (easeTileZoom), so
        // the zoom crossfades smoothly as the strip slides.
        // Draw every slot that overlaps the strip, positioned relative to the animated
        // scroll position (one extra tile on each side for items sliding in/out).
        // In a cyclic list slots map onto roms modulo N; otherwise slot == rom index.
        int firstSlot = (int)std::floor(st.scrollAnimX) - 1;
        int lastSlot = (int)std::ceil(st.scrollAnimX) + visibleCount;
        if (!cyclic) {
            firstSlot = std::max(firstSlot, 0);
            lastSlot = std::min(lastSlot, totalItems - 1);
        }
        int selTitleBottom = -1;
        // On a 320x240 panel a label under every tile is illegible, so with
        // stripLabels = selected only the current cartridge is named - in a size
        // that can actually be read - and the neighbours stay bare.
        int selTitleSz = clampi(fontPx(cfg, 0.055, cfg.titleScale), 12, 28);
        bool onlySelLabels = cfg.stripLabelsSelectedOnly;
        int titleLineH = ui.textH(selTitleSz, Face::BODY);
        // A title too wide for the whole strip (compound titles like
        // "Samurai Shodown V Special / Samurai Spirits Zero Special (set 1)") is
        // broken into two centred lines instead of being ellipsised. The font
        // shrinks only as far as needed for both lines to fit, and the label band
        // reserves two lines so the covers make room for them.
        auto titleSplit = [&](const std::string& t, int sz, int maxW,
                              std::string& a, std::string& b) {
            int best = -1, bestScore = 0x7fffffff;
            for (size_t i = 1; i < t.size(); ++i) {
                if (t[i] != ' ') continue;   // ASCII space: safe UTF-8 boundary
                int wa = ui.textW(t.substr(0, i), sz, Face::BODY);
                int wb = ui.textW(t.substr(i + 1), sz, Face::BODY);
                if (wa > maxW || wb > maxW) continue;
                int score = std::abs(wa - wb);
                char cut = t[i - 1];
                if (cut == ':' || cut == '/' || cut == '-') score /= 2;  // prefer subtitle breaks
                if (score < bestScore) { bestScore = score; best = (int)i; }
            }
            if (best < 0) return false;
            a = t.substr(0, best);
            b = t.substr(best + 1);
            return true;
        };
        bool titleWrapped = false;
        int titleWrapSz = selTitleSz;
        if (onlySelLabels && totalItems > 0) {
            std::string a, b;
            std::string curTitle = romLabel(st, st.roms[st.idx], cfg);
            for (int sz = selTitleSz; sz > 9; --sz) {
                if (ui.textW(curTitle, sz, Face::BODY) > hW - 4 &&
                    titleSplit(curTitle, sz, hW - 4, a, b)) {
                    titleWrapped = true;
                    titleWrapSz = sz;
                    break;
                }
            }
        }
        int selTitleAreaH = (titleWrapped ? 2 * ui.textH(titleWrapSz, Face::BODY) : titleLineH) + 4;
        uint32_t hColor = cfg.themeLayout.romListTextColor;
        if (st.curSysConfig) {
            auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
            if (sysIt != cfg.systemThemeLayouts.end())
                hColor = sysIt->second.romListTextColor;
        }
        bool currentHasArt = false;  // the selected tile carries cover art
        // The selected tile grows by (zf - 1) / 2 * coverH above and below the strip.
        // Portrait art (MAME box art, PSX/PC Engine covers) is height-limited, so that
        // extra height lands outside a tight clip: the zoom animates but never shows.
        // Clip only horizontally (sliding tiles must not bleed out of the strip) and
        // leave the zoom room vertically, like the systems strip does.
        int zoomRoom = clampi((int)(coverH * 0.12f) + 8, 8, 40);
        SDL_Rect hClip{hX, hY - zoomRoom, hW, hH + 2 * zoomRoom};
        SDL_RenderSetClipRect(ui.getRenderer(), &hClip);
        for (int slot = firstSlot; slot <= lastSlot; ++slot) {
            int romIdx = wrapIndex(slot, totalItems);
            float itemX = (float)startX + ((float)slot - st.scrollAnimX) * (float)(coverW + gap);
            bool isCurrent = (romIdx == st.idx);
            // Zoom eases per tile so the zoomed cartridge crossfades between the
            // outgoing and incoming tiles while the strip slides.
            float zf = easeTileZoom(st.tileZoom, romIdx, isCurrent ? 1.15f : 1.0f, (float)dt);
            if (zf == 1.0f) st.tileZoom.erase(romIdx);
            std::string name = romLabel(st, st.roms[romIdx], cfg);
            int textSz = fontPx(cfg, 0.026, cfg.titleScale);
            // When only the selected cartridge is named, every tile keeps the same
            // label band: the title then has the whole width of the strip to run in
            // and never overlaps a neighbour's cover, so long names are not cut off.
            bool bigTitle = isCurrent && onlySelLabels;
            int titleSz = bigTitle ? selTitleSz : textSz;
            int textAreaH = onlySelLabels ? selTitleAreaH
                                         : ui.textH(textSz, Face::BODY) + 6;
            int tileCoverH = coverH - textAreaH;
            int coverBottom = 0;
            int dw = 0, dh = 0, adjCoverY = 0;
            int tileX = (int)std::lround(itemX);
            int drawW = coverW;
            int drawH = coverH;
            int drawX = tileX;
            int drawY = hY;
            if (isCurrent) {
                drawW = (int)(coverW * zf);
                drawH = (int)(coverH * zf);
                drawX = tileX - (drawW - coverW) / 2;
                drawY = hY - (drawH - coverH) / 2;
            }
            int tileArtX = drawX;
            if (st.curSysConfig) {
                SDL_Texture* tex = st.covers.loadCover(*st.curSysConfig, st.roms[romIdx]);
                if (tex) {
                    uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[romIdx]);
                    int tw = st.covers.texW.count(h2) ? st.covers.texW[h2] : 1;
                    int th = st.covers.texH.count(h2) ? st.covers.texH[h2] : 1;
                    float scale = std::min((float)drawW / tw, (float)(drawH - textAreaH) / th);
                    dw = (int)(tw * scale);
                    dh = (int)(th * scale);
                    // Portrait art is scaled to the slot's height, so it is usually
                    // narrower than the slot - and with one title per view the slot
                    // spans the whole strip. Centre the cover inside its slot instead
                    // of pinning it to the slot's left edge.
                    int artX = drawX + (drawW - dw) / 2;
                    tileArtX = artX;
                    adjCoverY = drawY + (tileCoverH - dh) / 2;
                    coverBottom = adjCoverY + dh;
                    if (isCurrent) {
                        currentHasArt = true;
                        // Use the unzoomed cover/title baseline so the subtitle does
                        // not move with the zoom animation.
                        int labelTextH = ui.textH(titleSz, Face::BODY);
                        float baseScale = std::min((float)coverW / tw, (float)tileCoverH / th);
                        int dh0 = std::max(1, (int)(th * baseScale));
                        int adjCoverY0 = hY + (tileCoverH - dh0) / 2;
                        selTitleBottom = adjCoverY0 + dh0 + 4 + labelTextH;
                    }
                    if (shadowOn) {
                        uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[romIdx]);
                        SDL_Texture* shadowTex = st.covers.shadowTexCache.count(h2) ? st.covers.shadowTexCache[h2] : nullptr;
                        int shadowW = st.covers.shadowTexW.count(h2) ? st.covers.shadowTexW[h2] : 0;
                        int shadowH = st.covers.shadowTexH.count(h2) ? st.covers.shadowTexH[h2] : 0;
                        drawCachedShadow(ui.getRenderer(), artX, adjCoverY, dw, dh, shadowTex, shadowW, shadowH, shadowOff);
                    }
                    SDL_Rect rc{artX, adjCoverY, dw, dh};
                    SDL_RenderCopyEx(ui.getRenderer(), tex, nullptr, &rc, 0.0, nullptr, SDL_FLIP_NONE);
                }
            }
              if (coverBottom > 0) {
                // In stripLabels = selected mode the name of the current cartridge is
                // printed after the loop, pinned to the strip. Only the unselected
                // tiles get a label here.
                if (!isCurrent && !onlySelLabels) {
                    ui.textFit(drawX + drawW / 2, coverBottom + 4, coverW, name, textSz,
                               hex(hColor), Face::BODY, Align::CENTER);
                }
              } else {
                // No cover art: the ROM name is the tile, so every slot keeps its name
                // even when stripLabels = selected.
                ui.box(drawX, drawY, drawW, tileCoverH, hex(0x1A232E),
                       isCurrent ? hex(cfg.highlightColor) : hex(0x394453), 1);
                int noArtSz = std::max(titleSz, fontPx(cfg, 0.045, cfg.titleScale));
                ui.textFit(drawX + drawW / 2, drawY + (tileCoverH - noArtSz) / 2, coverW - 12, name,
                           noArtSz, hex(hColor), Face::DISPLAY, Align::CENTER);
              }

              if (isFavorite(st, st.roms[romIdx])) {
                  int sr = clampi((int)(coverH * 0.13f), 4, 9);
                  int sx = tileArtX + sr + 2, sy = drawY + sr + 2;
                  drawFilledCircle(ui, sx, sy, sr + 1, hex(0x141a22, 190));
                  drawStar(ui, sx, sy, sr, hex(cfg.highlightColor, 240));
              }

              if (isCurrent && selTitleBottom < 0) {
                // No cover art: the tile’s text box is the selected title tile.
                selTitleBottom = hY + tileCoverH + 4 + ui.textH(titleSz, Face::BODY);
            }
        }

        // stripLabels = selected: the name of the highlighted cartridge is pinned to
        // the strip instead of riding along with the sliding tile. It sits in the
        // reserved label band under the slot the selection occupies - the centre of
        // the strip while the strip is centred on it - and crossfades to the next
        // name when the selection moves, exactly like the description underneath it.
        if (onlySelLabels && totalItems > 0 && currentHasArt) {
            std::string tKey = st.curSystem + "|" + st.roms[st.idx];
            std::string newTitle = romLabel(st, st.roms[st.idx], cfg);
            std::string prevTitleKey = st.titleKey;
            if (tKey != st.titleKey) {
                st.titleOldText = st.titleText;
                st.titleKey = tKey;
                st.titleText = newTitle;
                // Only crossfade between two known titles: the first title of a
                // freshly opened system appears without a fade.
                st.titleFade = (st.titleOldText.empty() && !st.titleText.empty()) ? 1.0f : 0.0f;
            } else {
                st.titleText = newTitle;
            }
            // Same one-third-of-a-second crossfade as the description.
            if (st.titleFade < 1.0f)
                st.titleFade = std::min(1.0f, st.titleFade + (float)dt * cfg.fadeRate);

            int titleH = ui.textH(selTitleSz, Face::BODY);
            int titleY = hY + coverH - titleH - 2;   // bottom of the reserved label band
            // The slot the selection sits in, measured from the strip grid rather
            // than from the animated tile position: the caption does not slide.
            int slot = std::clamp(st.hSelected, 0, visibleCount - 1);
            int anchorX = startX + slot * (coverW + gap) + coverW / 2;
            int boxW = 2 * std::min(anchorX - hX, hX + hW - anchorX);
            int widest = std::max(ui.textW(st.titleOldText, selTitleSz, Face::BODY),
                                  ui.textW(st.titleText, selTitleSz, Face::BODY));
            if (widest > boxW) {   // too long for one slot: use the whole strip
                boxW = hW - 4;
                anchorX = hX + hW / 2;
            }
            if (getenv("LAUNCHER_DEBUG") && (st.titleFade < 1.0f || tKey != prevTitleKey))
                std::fprintf(stderr, "title: scrollX=%d animX=%.2f slot=%d anchor=%d "
                                     "boxW=%d fade=%.2f oldA=%d newA=%d hasArt=%d \"%s\" -> \"%s\"\n",
                             st.scrollX, st.scrollAnimX, slot, anchorX, boxW, st.titleFade,
                             st.titleFade < 1.0f ? (int)(255.0f * (1.0f - st.titleFade)) : 0,
                             (int)(255.0f * st.titleFade), currentHasArt ? 1 : 0,
                             st.titleOldText.c_str(), st.titleText.c_str());
            auto drawTitle = [&](const std::string& text, Uint8 alpha) {
                if (text.empty() || alpha == 0) return;
                std::string l1, l2;
                int sz = selTitleSz;
                bool wrapped = false;
                for (int s = selTitleSz; s > 9; --s) {
                    if (ui.textW(text, s, Face::BODY) <= boxW) { sz = s; break; }
                    if (titleSplit(text, s, boxW, l1, l2)) { sz = s; wrapped = true; break; }
                }
                if (wrapped) {
                    ui.textFit(anchorX, titleY - ui.textH(sz, Face::BODY), boxW, l1, sz, hex(hColor, alpha),
                               Face::BODY, Align::CENTER);
                    ui.textFit(anchorX, titleY, boxW, l2, sz, hex(hColor, alpha),
                               Face::BODY, Align::CENTER);
                } else {
                    ui.textFit(anchorX, titleY, boxW, text, sz, hex(hColor, alpha),
                               Face::BODY, Align::CENTER);
                }
            };
            if (st.titleFade < 1.0f) {
                Uint8 oldAlpha = (Uint8)clampi((int)(255.0f * (1.0f - st.titleFade)), 0, 255);
                drawTitle(st.titleOldText, oldAlpha);
            }
            Uint8 newAlpha = (Uint8)clampi((int)(255.0f * st.titleFade), 0, 255);
            drawTitle(st.titleText, newAlpha);
            selTitleBottom = titleY + titleH;
        }

        SDL_RenderSetClipRect(ui.getRenderer(), nullptr);
        uint32_t arrowCol = cfg.themeLayout.arrowColor;
        if (st.curSysConfig) {
            auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
            if (sysIt != cfg.systemThemeLayouts.end()) {
                arrowCol = sysIt->second.arrowColor;
            }
        }

        // Draw scroll indicators if there are more items
        if (cyclic || st.scrollX > 0) {
            // Left arrow
            int arrowX = startX - 25;
            int arrowY = hY + coverH / 2;
            ui.text(arrowX, arrowY, "<", fontPx(cfg, 0.03, cfg.chromeScale), hex(arrowCol, 128),
                    Face::BODY, Align::RIGHT);
        }
        if (cyclic || st.scrollX < maxScroll) {
            // Right arrow
            int arrowX = startX + totalCoverWidth + 25;
            int arrowY = hY + coverH / 2;
            ui.text(arrowX, arrowY, ">", fontPx(cfg, 0.03, cfg.chromeScale), hex(arrowCol, 128),
                    Face::BODY, Align::LEFT);
        }

        // Gamelist description of the selected rom, in a fixed viewport under the
        // selected cover/title tile. It crossfades when the selected rom changes,
        // instead of following the strip or zoom animation. The USER INTERFACE
        // switch DESCRIPTIONS turns the whole block off.
        if (cfg.showDescriptions && !st.roms.empty() &&
            !st.menu.isVisible() && !st.view.isVisible()) {
            const RomMeta* m = romMeta(st, st.roms[st.idx]);
            std::string newKey = st.curSystem + "|" + st.roms[st.idx];
            std::string newText = m ? (m->desc.empty() ? metaSummary(*m) : m->desc) : "";
            if (getenv("LAUNCHER_DEBUG") && newKey != st.descKey)
                std::fprintf(stderr, "desc: idx=%d rom=%s meta=%d textLen=%d\n",
                             st.idx, st.roms[st.idx].c_str(), m ? 1 : 0, (int)newText.size());

            if (newKey != st.descKey) {
                st.descOldText = st.descText;
                st.descOldScroll = st.descScroll;
                st.descKey = newKey;
                st.descText = newText;
                st.descScroll = 0.0f;
                st.descScrollPhase = 0;
                st.descScrollTimer = 0.0f;
                if (st.descOldText.empty() && !st.descText.empty()) {
                    // First description of a freshly opened system: no fade needed.
                    st.descFade = 1.0f;
                    st.descOutFade = 1.0f;
                    st.descDelayLeft = 0.0f;
                } else {
                    // The caption crossfades as soon as the selection moves. The
                    // description clears at the same rate and then fades in
                    // cfg.descDelay seconds later, so the title is read first.
                    st.descFade = 0.0f;
                    st.descOutFade = 0.0f;
                    st.descDelayLeft = cfg.descDelay;
                }
            } else {
                st.descText = newText;
            }

            // Same crossfade rate as the caption. The previous description clears
            // first and the new one only starts fading in once that is done, which
            // is also how the scroll loop returns to the top: the last lines fade
            // out, the first lines fade back in.
            if (st.descDelayLeft > 0.0f) {
                st.descDelayLeft = std::max(0.0f, st.descDelayLeft - (float)dt);
                st.descOutFade = std::min(1.0f, st.descOutFade + (float)dt * cfg.fadeRate);
            } else {
                if (st.descOutFade < 1.0f)
                    st.descOutFade = std::min(1.0f, st.descOutFade + (float)dt * cfg.fadeRate);
                else if (st.descFade < 1.0f)
                    st.descFade = std::min(1.0f, st.descFade + (float)dt * cfg.fadeRate);
            }

            int descFont = clampi(fontPx(cfg, 0.032, cfg.titleScale), 12, 22);
            int descTextH = ui.textH(descFont, Face::BODY);
            int lineH = descTextH + 3;
            // The description has the whole strip width to run in, not half the
            // screen: at 320x240 that is 304 px, enough for two readable lines.
            int maxW = hW;
            int cx = std::clamp(hX + hW / 2, padX + maxW / 2, W - padX - maxW / 2);

            int hintFont = clampi(fontPx(cfg, 0.024, cfg.chromeScale), 10, 20);
            int hintReserve = ui.textH(hintFont, Face::BODY)
                            + clampi((int)(cfg.logicalH * 0.03f), 6, 20);
            int viewportBottom = H - hintReserve;

            // 5-10 px below the unzoomed selected cover/title text baseline.
            int pad = clampi((int)(cfg.logicalH * 0.014f), 5, 10);
            int descY = selTitleBottom > 0 ? selTitleBottom + pad : hY + hH + pad;
            descY = std::min(descY, viewportBottom - lineH);
            descY = std::max(hY, descY);

            // Keep at least two lines of description on this panel: tighten the
            // leading first, then fall back to a smaller font if that is not enough.
            int avail = viewportBottom - descY;
            int maxLines = avail > 0 ? avail / lineH : 0;
            if (maxLines < 2) {
                int tightLineH = descTextH + 2;
                if (avail / tightLineH >= 2) {
                    lineH = tightLineH;
                    maxLines = avail / lineH;
                } else {
                    int smallFont = clampi(fontPx(cfg, 0.026, cfg.titleScale), 10, descFont - 1);
                    int smallTextH = ui.textH(smallFont, Face::BODY);
                    int smallLineH = smallTextH + 2;
                    if (avail / smallLineH >= 2) {
                        descFont = smallFont;
                        descTextH = smallTextH;
                        lineH = smallLineH;
                        maxLines = avail / lineH;
                    }
                }
            }
            maxLines = std::max(1, std::min(maxLines, 8));

            uint32_t descColor = cfg.themeLayout.romListTextColor;
            if (st.curSysConfig) {
                auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                if (sysIt != cfg.systemThemeLayouts.end())
                    descColor = sysIt->second.romListTextColor;
            }

            // The description is wrapped in full (no ellipsis) so a window of
            // maxLines lines can slide over it when it is longer than the band.
            const auto& fullLines = wrappedText(ui, newKey, st.descText, maxW, descFont, 32);
            int scrollMax = ((int)fullLines.size() > maxLines)
                            ? ((int)fullLines.size() - maxLines) * lineH : 0;

            // Scroll loop: the first lines hold for descScrollHold seconds, the text
            // then slides up at descScrollSpeed px/s until the last line fits, holds
            // again, and the cycle restarts from the top.
            if (cfg.descScroll && scrollMax > 0) {
                if (st.descFade < 1.0f) {
                    st.descScroll = 0.0f;  // still fading in: keep the top of the text
                } else {
                    st.descScrollTimer += (float)dt;
                    if (st.descScrollPhase == 0) {
                        if (st.descScrollTimer >= cfg.descScrollHold) {
                            st.descScrollPhase = 1;
                            st.descScrollTimer = 0.0f;
                        }
                    } else if (st.descScrollPhase == 1) {
                        st.descScroll += (float)dt * cfg.descScrollSpeed;
                        if (st.descScroll >= (float)scrollMax) {
                            st.descScroll = (float)scrollMax;
                            st.descScrollPhase = 2;
                            st.descScrollTimer = 0.0f;
                        }
                    } else if (st.descScrollTimer >= cfg.descScrollHold) {
                        // Wrap to the top with the same crossfade a selection change
                        // uses, but without the descDelay.
                        st.descOldText = st.descText;
                        st.descOldScroll = st.descScroll;
                        st.descScroll = 0.0f;
                        st.descScrollPhase = 0;
                        st.descScrollTimer = 0.0f;
                        st.descFade = 0.0f;
                        st.descOutFade = 0.0f;
                        st.descDelayLeft = 0.0f;
                    }
                }
            } else {
                st.descScroll = 0.0f;
                st.descScrollPhase = 0;
                st.descScrollTimer = 0.0f;
            }

            if (getenv("LAUNCHER_DEBUG") &&
                (st.descFade < 1.0f || st.descOutFade < 1.0f || st.descScroll > 0.0f))
                std::fprintf(stderr, "desc: y=%d bottom=%d font=%d lineH=%d window=%d w=%d "
                                     "lines=%d scroll=%.1f/%d phase=%d delayLeft=%.2f "
                                     "fade=%.2f outFade=%.2f\n",
                             descY, viewportBottom, descFont, lineH, maxLines, maxW,
                             (int)fullLines.size(), st.descScroll, scrollMax,
                             st.descScrollPhase, st.descDelayLeft, st.descFade,
                             st.descOutFade);

            // Everything the description draws is clipped to its own band, so a line
            // sliding out of the top disappears behind the caption instead of
            // overwriting the tiles.
            SDL_Rect band{hX, descY, hW, viewportBottom - descY};
            SDL_RenderSetClipRect(ui.getRenderer(), &band);

            auto drawDescription = [&](const std::string& text, Uint8 alpha, float scroll) {
                if (text.empty() || alpha == 0) return;
                Col c = hex(descColor, alpha);
                if (!cfg.descScroll) {
                    const auto& lines = wrappedText(ui, newKey, text, maxW, descFont, maxLines);
                    for (size_t i = 0; i < lines.size(); i++) {
                        ui.textFit(cx, descY + (int)i * lineH, maxW, lines[i], descFont, c,
                                   Face::BODY, Align::CENTER);
                    }
                    return;
                }
                const auto& lines = wrappedText(ui, newKey, text, maxW, descFont, 32);
                for (size_t i = 0; i < lines.size(); i++) {
                    int ly = descY + (int)(i * (float)lineH - scroll);
                    if (ly + descTextH <= descY || ly >= viewportBottom) continue;
                    // A line that is only partly inside the band (entering or leaving
                    // the scroll window) fades instead of being sliced in half.
                    float inside = std::min((float)(ly + descTextH - descY) / (float)descTextH,
                                           (float)(viewportBottom - ly) / (float)descTextH);
                    Uint8 a = (Uint8)clampi((int)(alpha * std::min(1.0f, inside)), 0, 255);
                    if (a == 0) continue;
                    ui.textFit(cx, ly, maxW, lines[i], descFont, hex(descColor, a),
                               Face::BODY, Align::CENTER);
                }
            };

            if (st.descOutFade < 1.0f) {
                Uint8 oldAlpha = (Uint8)clampi((int)(255.0f * (1.0f - st.descOutFade)), 0, 255);
                drawDescription(st.descOldText, oldAlpha, st.descOldScroll);
            }
            Uint8 newAlpha = (Uint8)clampi((int)(255.0f * st.descFade), 0, 255);
            drawDescription(st.descText, newAlpha, st.descScroll);

            SDL_RenderSetClipRect(ui.getRenderer(), nullptr);
        }
    }
    // Cover flow view: one title at a time. The fan is a perspective one, like
    // the reference coverflow: the selected cover faces the viewer, the neighbours
    // are turned away around their vertical axis and pushed back in depth, and
    // the caption stays centered underneath. No card scales - the perspective
    // alone makes the side cards read as smaller and further back. The fan runs on
    // the strip's scroll state: scrollX is the first slot of the window,
    // scrollAnimX the eased position, and the selection is always the middle slot.
    if (st.mode == AppState::Mode::RomList && st.coverFlowView && st.roms.size() > 0) {
        CoverFlowGeom g = coverFlowGeom(cfg, st.curSysConfig, viewSettings(st));
        int total = (int)st.roms.size();
        int visible = 2 * g.sides + 1;
        bool cyclic = g.wrap && total > visible;

        // Ease the fan toward the target with a critically damped spring: the
        // covers glide in and settle like a record pushed across a table -
        // smooth start, smooth stop, no overshoot - instead of the snappy
        // exponential decay that read as a card shuffle. Velocity carries over
        // if the target changes mid-glide, so re-pressing reverses naturally.
        if (st.scrollAnimating) {
            const float omega = g.speed;          // natural frequency; settles in ~4/omega s
            float sdt = std::min((float)dt, 0.05f); // keep the explicit integrator stable on hitches
            float diff = (float)st.scrollX - st.scrollAnimX;
            float accel = omega * omega * diff - 2.0f * omega * st.cfVel;
            st.cfVel += accel * sdt;             // semi-implicit Euler: velocity first...
            st.scrollAnimX += st.cfVel * sdt;    // ...then position with the new velocity
            if (std::fabs(diff) < 0.002f && std::fabs(st.cfVel) < 0.02f) {
                if (cyclic) st.scrollX = wrapIndex(st.scrollX, total);
                st.scrollAnimX = (float)st.scrollX;
                st.cfVel = 0.0f;
                st.scrollAnimating = false;
            }
        } else {
            st.cfVel = 0.0f;
        }

        float centerPos = st.scrollAnimX + (float)g.sides;   // continuous index at the centre
        int cx = (int)g.area.x + (int)g.area.w / 2;
        int cy = g.bandTop + g.maxH / 2;    // vertical centre of the fan
        int coverHalfW = (int)(g.maxW / 2.0f), coverHalfH = (int)(g.maxH / 2.0f);

        // Carousel style: the deck lies on one FIXED diagonal slope with the
        // selected cover at the top and the rest trailing down and back beneath
        // it, like a fanned stack of records. The orientation never follows the
        // navigation: up-right means the deck comes from the bottom left and
        // travels to the top right (up-left is the mirror); pressing the other
        // way simply sends the covers back along the same path.
        bool carousel = viewSettings(st).flowStyle > 0;
        const float cfSlope = cfg.cflow.carouselUpRight ? 1.0f : -1.0f;
        float carHalfW = 0.0f, carHalfH = 0.0f, carStepX = 0.0f, carStepY = 0.0f,
              carTopX = 0.0f, carTopY = 0.0f;
        const float carRecede = 620.0f;   // depth a deck cover settles back to
        if (carousel) {
            carHalfW = (float)g.maxW * 0.42f;   // hero stands at 84% of the fan cover
            carHalfH = (float)g.maxH * 0.42f;
            float bandBottom = (float)(g.bandTop + g.maxH + g.reflH);
            carTopY = (float)g.bandTop + carHalfH + 4.0f;   // hero clear of the header
            // Solve the step so the deepest cover's bottom edge stays in the band.
            float deepHalf = carHalfH * (float)g.persp / (float)(g.persp + carRecede);
            carStepY = std::max(14.0f, (bandBottom - carTopY - deepHalf) / (float)g.sides);
            carStepX = carStepY * 0.62f;   // about 58 degrees from horizontal
            // The deck trails to one side of the hero by sides*carStepX; shift
            // the top point half that way so the whole diagonal stays centred.
            carTopX = (float)cx + cfSlope * (float)g.sides * carStepX * 0.5f;
        }

        // Project a local card corner through the CSS rotateY + translateX/Z +
        // perspective chain, exactly like the reference coverflow. yOff shifts
        // the card's centre vertically (zero in the classic fan, the carousel
        // slope offset there).
        auto project = [&](float lx, float ly, float cosY, float sinY, float xOff, float yOff, float zDepth,
                          float& px, float& py, float& scale) {
            float xp = lx * cosY;
            float zp = -lx * sinY + zDepth;
            scale = g.persp / (g.persp - zp);
            px = cx + (xp + xOff) * scale;
            py = cy + ly * scale + yOff;
        };

        // A single card in the fan. Everything needed to re-project its texture
        // (yaw, depth, offsets) is kept around so each slice of the quad can be
        // projected exactly the same way a full quad would be.
        struct FlowCard {
            int rom;
            float d;          // signed distance from the centre (slots)
            float cosY, sinY; // rotation around the vertical axis
            float xOff, yOff, zDepth;
            float lw, lh;     // local half extents of the card (fan vs carousel size)
            float cL, cR;     // x extent of the projected quad (left, right)
            float yTL, yTR;   // top edge corners
            float yBL, yBR;   // bottom edge corners
            int bright;       // vertex color brightness (0..255)
            float fade;       // edge fade (0..1): 1 inside the fan, 0 past its edge
            SDL_Texture* tex; // real art or baked placeholder (may be null)
        };
        // Per-system theme colour for the caption and the placeholder covers.
        uint32_t flowColor = cfg.themeLayout.romListTextColor;
        if (st.curSysConfig) {
            auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
            if (sysIt != cfg.systemThemeLayouts.end()) flowColor = sysIt->second.romListTextColor;
        }

        std::vector<FlowCard> cards;
        int firstSlot = (int)std::floor(centerPos) - g.sides - 1;
        int lastSlot  = (int)std::ceil(centerPos) + g.sides + 1;
        for (int slot = firstSlot; slot <= lastSlot; ++slot) {
            if (!cyclic && (slot < 0 || slot >= total)) continue;
            // The carousel window stops just past the deck's edge: the edge fade
            // zeroes covers beyond sides+1, so building further out would only
            // draw invisible strips and clutter the band mid-swing.
            if (carousel && std::fabs((float)slot - centerPos) > g.sides + 1.05f) continue;
            int romIdx = cyclic ? wrapIndex(slot, total) : slot;
            float pos = (float)slot - centerPos;
            float absPos = std::fabs(pos);

            // Art for this slot; a title without artwork gets a baked
            // placeholder so the fan shows proper covers even on systems
            // that have no images scraped (the flat no-art box in the draw
            // loop is only the last resort if the placeholder fails).
            SDL_Texture* tex = st.curSysConfig
                                   ? st.covers.loadCover(*st.curSysConfig,
                                                         st.roms[romIdx])
                                   : nullptr;
            if (!tex && st.curSysConfig) {
                tex = st.covers.placeholderCover(
                    fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[romIdx]),
                    romLabel(st, st.roms[romIdx], cfg),
                    ui.fontPaths[(int)Face::BODY], hex(0x1A232E),
                    hex(0x394453), hex(cfg.highlightColor), hex(flowColor));
            }

            float xOff, yOff, zDepth, yaw, lw, lh;
            float k = 0.0f;   // pose factor: turn/recede/dim progress (classic)
            if (!carousel) {
                // Turn first, then slide: k runs 0 at the centre to 1 at
                // turnSpan slots out and stays 1 beyond. The cover finishes
                // its turn (and its recede and its dim) before it reaches the
                // neighbour's slot, so when the crossing pair swaps order at
                // |d| = 0.5 both are already at the full fan pose - and at
                // 60 degrees the projected gap between them is ~47 px
                // (measured on the 640x480 canvas, box 405 px), so the swap
                // happens without the planes overlapping and nothing pops.
                // From |d| = turnSpan on the cover carries the fan pose - the
                // same yaw and depth as the resting side covers - so mover and
                // fan are parallel planes, which never intersect: a moving
                // cover cannot cut through the background. The spring
                // (critically damped, omega = speed) is the only easing in the
                // motion. Side covers lean with the inner edge - the edge
                // facing the centre - towards the viewer, the reference
                // coverflow orientation. Sign follows the side: positive yaw
                // leans a right-hand card's left (inner) edge in, negative yaw
                // leans a left-hand card's right (inner) edge in.
                float side = pos < 0 ? -1.0f : 1.0f;
                k = std::min(absPos / g.turnSpan, 1.0f);
                yaw = side * g.rotation * k;
                // Horizontal offset: the neighbours travel centerGap out, then
                // stackSpacing per card beyond it.
                xOff = absPos < 1.0f ? pos * g.centerGap
                                     : side * (g.centerGap +
                                               (absPos - 1.0f) * g.stackSpacing);
                // Depth: the selected cover is the closest; the others recede
                // to the fixed stand-off together with the turn and stay there.
                zDepth = -g.recede * k;
                yOff = 0.0f;
                lw = (float)coverHalfW;
                lh = (float)coverHalfH;
            } else {
                // Carousel: no turn - the covers face the viewer and the deck
                // reads through its diagonal placement, its size and its light.
                // Covers still to come hang below the hero along the slope;
                // covers already passed climb above it and dim towards the
                // background, so the deck reads one way at a time.
                yaw = 0.0f;
                xOff = (carTopX - (float)cx) - pos * carStepX;
                yOff = (carTopY - (float)cy) + cfSlope * pos * carStepY;
                zDepth = -carRecede * flowRamp(absPos, 0.0f, 1.2f);
                lw = carHalfW;
                lh = carHalfH;
            }

            float cosY = std::cos(yaw * (float)M_PI / 180.0f);
            float sinY = std::sin(yaw * (float)M_PI / 180.0f);

            float xTL, yTL, xTR, yTR, xBR, yBR, xBL, yBL, scale;
            project(-lw, -lh, cosY, sinY, xOff, yOff, zDepth, xTL, yTL, scale);
            project(lw, -lh, cosY, sinY, xOff, yOff, zDepth, xTR, yTR, scale);
            project(lw, lh, cosY, sinY, xOff, yOff, zDepth, xBR, yBR, scale);
            project(-lw, lh, cosY, sinY, xOff, yOff, zDepth, xBL, yBL, scale);

            FlowCard c;
            c.rom = romIdx;
            c.d = pos;
            c.cosY = cosY; c.sinY = sinY;
            c.xOff = xOff; c.yOff = yOff; c.zDepth = zDepth;
            c.lw = lw; c.lh = lh;
            c.cL = std::min(xTL, xBL);
            c.cR = std::max(xTR, xBR);
            c.yTL = yTL; c.yTR = yTR; c.yBL = yBL; c.yBR = yBR;
            // Brightness: full at the centre, the side covers' rest brightness
            // one pose-step out, eased with the same factor as the pose (the
            // turn span in the classic fan, one slot in the carousel) - the
            // dim finishes with the turn and the row stays even beyond it.
            float bk = carousel ? std::min(absPos, 1.0f) : k;
            int bright = (int)((float)g.sideBright +
                               (255.0f - (float)g.sideBright) * (1.0f - bk));
            if (carousel) {
                // Covers already passed dim towards nothing, so the deck reads
                // one way at a time: what is on the turntable and what is coming.
                float up = pos * cfSlope;   // > 0: still to come, < 0: passed
                if (up < 0.0f)
                    bright = (int)((float)bright * std::max(0.10f, 1.0f + up * 0.9f));
            }
            // Edge fade: covers beyond the fan's edge fade to nothing, so at rest
            // exactly `sides` covers show on each side. The extra slot (between
            // sides and sides+1) exists only so a cover can slide in and out.
            float fade = std::clamp((float)(g.sides + 1) - absPos, 0.0f, 1.0f);
            // Round, don't truncate: a cover a hair past the fade-band edge would
            // otherwise land one unit darker (127 vs 128) than its twin a hair
            // inside it, and the resting row must read as perfectly even.
            bright = (int)((float)bright * fade + 0.5f);
            c.bright = bright;
            c.fade = fade;
            c.tex = tex;
            cards.push_back(c);
        }

        // The fan is drawn as thin vertical strips of a quad. SDL_RenderGeometry
        // interpolates texture UVs linearly in screen space, which folds a full
        // quad along its diagonals: the top-right and bottom-left triangles are
        // parameterised differently, and the texture looks sheared instead of
        // oblique. A strip of near-rectangular quads (a few pixels wide) has a
        // near-linear screen->texture mapping, so each strip looks like a proper
        // piece of the tilted plane.
        constexpr int kSlices = 16;
        const int quadIdx[6] = {0, 1, 2, 0, 2, 3};
        // One projected strip. Strips exist for texture mapping only - the draw
        // order is per whole card, not per strip: cards sort outermost first
        // (the centre last, on top) and all strips of a card are emitted
        // together. The turn-first pose is what makes that safe: when the two
        // crossing covers swap order at |d| = 0.5 both already carry the full
        // fan pose, and the 60-degree turn leaves ~47 px between them (measured
        // on the 640x480 canvas), so the flip is invisible; from there on the
        // mover is parallel to the fan's planes (same yaw, same depth), which
        // never intersect, and drawn over the covers further out - the state it
        // lands in. The carousel keeps a pure per-card depth order: its deck is
        // a real 3D line of covers.
        struct FlowStrip {
            int card;            // index into cards
            int seq;             // emission index: deterministic within-card tiebreak
            float xL, xR;        // screen-x range of the strip (overlap trace)
            float zL, zR;        // camera-space depth at the strip's edges (overlap trace)
            SDL_Vertex vv[4];
            SDL_Texture* tex;
        };
        auto emitStrips = [&](bool mirrored, const std::vector<SDL_Texture*>& texPerCard,
                              std::vector<FlowStrip>& out, SDL_Texture* vidTex = nullptr,
                              float alphaScale = 1.0f) {
            for (int ci = 0; ci < (int)cards.size(); ++ci) {
                SDL_Texture* tex = texPerCard[ci];
                if (!tex) continue;
                const FlowCard& c = cards[ci];
                if (c.fade <= 0.0f) continue;   // fully faded out: nothing to draw
                // A live video frame in the mirrored pass: still covers arrive
                // with their reflection pre-baked (vertically mirrored, squashed
                // and alpha-faded by buildCoverReflection), but a video frame is
                // a raw forward-oriented bitmap. Mirror it at draw time instead:
                // flip the V mapping so the frame's bottom row sits at the
                // contact line, and fade the vertex alpha from the baked
                // reflection's contact-line opacity down to nothing - a linear
                // stand-in for the baked (1-t)^2 curve, which over a ~75 px
                // band under moving footage does not read differently.
                const bool vidRefl = mirrored && vidTex && tex == vidTex;
                float halfW = c.lw, halfH = c.lh;
                for (int i = 0; i < kSlices; ++i) {
                    float u0 = (float)i / kSlices, u1 = (float)(i + 1) / kSlices;
                    float lx0 = (u0 - 0.5f) * 2.0f * halfW, lx1 = (u1 - 0.5f) * 2.0f * halfW;
                    float xTL, yTL, xTR, yTR, xBR, yBR, xBL, yBL, sc;
                    project(lx0, -halfH, c.cosY, c.sinY, c.xOff, c.yOff, c.zDepth, xTL, yTL, sc);
                    project(lx1, -halfH, c.cosY, c.sinY, c.xOff, c.yOff, c.zDepth, xTR, yTR, sc);
                    project(lx1,  halfH, c.cosY, c.sinY, c.xOff, c.yOff, c.zDepth, xBR, yBR, sc);
                    project(lx0,  halfH, c.cosY, c.sinY, c.xOff, c.yOff, c.zDepth, xBL, yBL, sc);
                    float y0T = mirrored ? yBL : yTL, y0B = mirrored ? yBL + g.reflH : yBL;
                    float y1T = mirrored ? yBR : yTR, y1B = mirrored ? yBR + g.reflH : yBR;
                    float x0Top = mirrored ? xBL : xTL,  x1Top = mirrored ? xBR : xTR;
                    float x0Bot = mirrored ? xBL : xBL,  x1Bot = mirrored ? xBR : xBR;
                    SDL_Vertex vv[4];
                    vv[0].position.x = x0Top; vv[0].position.y = y0T;
                    vv[1].position.x = x1Top; vv[1].position.y = y1T;
                    vv[2].position.x = x1Bot; vv[2].position.y = y1B;
                    vv[3].position.x = x0Bot; vv[3].position.y = y0B;
                    Uint8 dim = (Uint8)c.bright;
                    Uint8 alpha = (Uint8)(c.fade * 255.0f * alphaScale);
                    if (vidRefl) {
                        Uint8 aTop = (Uint8)(c.fade * 255.0f * kReflectionOpacity * alphaScale + 0.5f);
                        vv[0].color.a = aTop; vv[1].color.a = aTop;
                        vv[2].color.a = 0;    vv[3].color.a = 0;
                    } else {
                        for (int k = 0; k < 4; ++k) vv[k].color.a = alpha;
                    }
                    for (int k = 0; k < 4; ++k) {
                        vv[k].color.r = dim; vv[k].color.g = dim; vv[k].color.b = dim;
                    }
                    const float vTop = vidRefl ? 1.0f : 0.0f;
                    const float vBot = vidRefl ? 0.0f : 1.0f;
                    vv[0].tex_coord.x = u0; vv[0].tex_coord.y = vTop;
                    vv[1].tex_coord.x = u1; vv[1].tex_coord.y = vTop;
                    vv[2].tex_coord.x = u1; vv[2].tex_coord.y = vBot;
                    vv[3].tex_coord.x = u0; vv[3].tex_coord.y = vBot;
                    FlowStrip s;
                    s.card = ci;
                    s.seq = (int)out.size();
                    // The strip's screen-x range with the camera-space depth at
                    // its two edges - used by the overlap trace only. Depth is
                    // linear in lx across a strip and screen-x is monotonic in
                    // lx here, so the edge values interpolate.
                    float zpl0 = -lx0 * c.sinY + c.zDepth;
                    float zpl1 = -lx1 * c.sinY + c.zDepth;
                    if (xTL <= xTR) { s.xL = xTL; s.xR = xTR; s.zL = zpl0; s.zR = zpl1; }
                    else            { s.xL = xTR; s.xR = xTL; s.zL = zpl1; s.zR = zpl0; }
                    s.tex = tex;
                    for (int k = 0; k < 4; ++k) s.vv[k] = vv[k];
                    out.push_back(s);
                }
            }
        };

        // Textures per card: the resolved cover (with placeholder) and the baked
        // mirrored reflection, if there is one (reflection = 0 skips the bake).
        std::vector<SDL_Texture*> coverTex(cards.size(), nullptr);
        std::vector<SDL_Texture*> reflTex(cards.size(), nullptr);
        for (size_t i = 0; i < cards.size(); ++i) {
            coverTex[i] = cards[i].tex;
            if (g.reflH <= 0) continue;
            uint32_t hsh = st.curSysConfig ? fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[cards[i].rom]) : 0u;
            int rw = 0, rh = 0;
            reflTex[i] = st.covers.reflection(hsh, rw, rh);
            if (!reflTex[i] || rw <= 0 || rh <= 0) reflTex[i] = nullptr;
        }
        // Video preview: while the focused title's clip plays, its card shows
        // the live frame instead of the still cover. The reflection pass
        // reuses the same texture - the mirrored geometry reads as a
        // reflection of the video, and it stays in sync for free. Side cards
        // keep their still covers: one decoder, one animating card.
        //
        // The hand-over is a short cross-fade (cfg.videoFadeMs): the still
        // card keeps drawing while the clip's strips go on top with rising
        // vertex alpha - blending opaque frames over the opaque still IS the
        // cross-fade, so neither layer needs its own fade-out. When the fade
        // completes the still steps aside (the swap below) and the overlay
        // passes stop costing anything.
        SDL_Texture* vt = gVideo.playing() ? gVideo.texture() : nullptr;
        float vidFade = 1.0f;   // 0..1 cross-fade progress; 1 = fully handed over
        {
            // The fade clock runs from the frame the clip first appears; it
            // resets whenever playback stops (focus move, launch, loop gap),
            // so a re-played clip fades in again.
            static Uint64 s_vidFadeAt = 0;
            static bool  s_vidWasPlaying = false;
            const Uint64 vNow = SDL_GetPerformanceCounter();
            if (vt) {
                if (!s_vidWasPlaying) s_vidFadeAt = vNow;
                s_vidWasPlaying = true;
                // Counter units -> ms the same way the settle timer does:
                // ms * freq / 1000 is the fade's length in counter ticks.
                const double fadeCounts = (double)std::max(1, cfg.videoFadeMs) *
                                          (double)SDL_GetPerformanceFrequency() / 1000.0;
                vidFade = (float)((double)(vNow - s_vidFadeAt) / fadeCounts);
                if (vidFade > 1.0f) vidFade = 1.0f;
            } else {
                s_vidWasPlaying = false;
            }
        }
        if (vt && vidFade >= 1.0f) {
            for (size_t i = 0; i < cards.size(); ++i) {
                if (st.roms[cards[i].rom] == gVideo.rom()) {
                    coverTex[i] = vt;
                    if (g.reflH > 0) reflTex[i] = vt;
                }
            }
        }

        // Every strip of every card, reflections and covers as separate passes.
        std::vector<FlowStrip> reflStrips, coverStrips;
        if (g.reflH > 0) {
            // The live frame texture, when one plays, needs the mirror
            // treatment in the reflected pass (see emitStrips).
            SDL_Texture* vidTex = (vt && vidFade >= 1.0f) ? vt : nullptr;
            emitStrips(true, reflTex, reflStrips, vidTex);
        }
        emitStrips(false, coverTex, coverStrips);
        // Cross-fade overlay: the clip's strips for the focused card only,
        // drawn over that card's still (and its baked reflection) with the
        // fade's alpha. Same geometry source, so it tracks a card still in
        // motion pixel-for-pixel.
        std::vector<FlowStrip> vidCovStrips, vidReflStrips;
        if (vt && vidFade < 1.0f) {
            std::vector<SDL_Texture*> onlyVid(cards.size(), nullptr);
            for (size_t i = 0; i < cards.size(); ++i)
                if (st.roms[cards[i].rom] == gVideo.rom()) onlyVid[i] = vt;
            if (g.reflH > 0) emitStrips(true, onlyVid, vidReflStrips, vt, vidFade);
            emitStrips(false, onlyVid, vidCovStrips, nullptr, vidFade);
        }
        // Draw order, per whole card, far to near: the carousel sorts by the
        // card's depth (its deck is a real 3D line of covers, so depth order is
        // the deck order); the classic fan sorts by |d|, outermost first, so
        // the centre comes last (on top) and inner covers are drawn over outer
        // ones. The seq tiebreak keeps a card's strips together and the order
        // deterministic where two cards share a key (the fan's mirrored pairs).
        auto byCard = [&](const FlowStrip& a, const FlowStrip& b) {
            if (carousel) {
                float za = cards[a.card].zDepth, zb = cards[b.card].zDepth;
                if (za != zb) return za < zb;       // far (more negative) first
            } else {
                float da = std::fabs(cards[a.card].d), db = std::fabs(cards[b.card].d);
                if (da != db) return da > db;       // outermost first
            }
            return a.seq < b.seq;
        };
        std::sort(reflStrips.begin(), reflStrips.end(), byCard);
        std::sort(coverStrips.begin(), coverStrips.end(), byCard);

        if (getenv("LAUNCHER_DEBUG")) {
            // Overlap trace, per column: at every column of the fan, which card
            // is drawn on top vs which is truly the nearest (max depth of the
            // planes covering that column). A mismatch with a real depth gap
            // (>= 16 units - not a crossing seam where two planes meet and
            // either order reads the same) is a visible wrong overlap.
            // Pairs where the drawn card is the INNER one (smaller |d|) than
            // the truly-nearest card are the settled design layering: the fan
            // rule draws inner covers over outer ones, and at the same screen
            // x the outer cover's turned-in edge sits nearer the camera - the
            // reference fan look (the resting fan has always done this; the
            // trace used to exclude it as fanfan). Whole-card |d| order makes
            // the drawn card the innermost one covering a column by
            // construction, so mism below can only be an OUTER card drawn over
            // an inner one - a real bug, expected 0.
            //   ovlcol: mism=N seam=M design=K w=W px=P d=D t=T
            // (d/t = roms drawn / truly front at the first mismatch column;
            //  w = widest contiguous wrong band in 2-px columns)
            float pxmin = 1e9f, pxmax = -1e9f;
            for (const FlowCard& c : cards) {
                if (c.fade <= 0.0f) continue;
                pxmin = std::min(pxmin, c.cL);
                pxmax = std::max(pxmax, c.cR);
            }
            if (pxmax > pxmin) {
                std::vector<float> cardZ(cards.size());
                int mism = 0, seam = 0, design = 0, maxW = 0, run = 0, firstPx = -1;
                int drawnRom = -1, trueRom = -1;
                for (float px = std::ceil(pxmin); px <= pxmax; px += 2.0f) {
                    std::fill(cardZ.begin(), cardZ.end(), -1e9f);
                    int drawn = -1;
                    for (const FlowStrip& s : coverStrips) {
                        if (px < s.xL || px > s.xR) continue;
                        float f = (s.xR > s.xL) ? (px - s.xL) / (s.xR - s.xL) : 0.0f;
                        float z = s.zL + f * (s.zR - s.zL);
                        if (z > cardZ[s.card]) cardZ[s.card] = z;
                        drawn = s.card;   // sorted far-to-near: last covering = on top
                    }
                    int trueCard = -1;
                    float zTrue = -1e9f;
                    for (size_t ci = 0; ci < cards.size(); ++ci)
                        if (cardZ[ci] > zTrue) { zTrue = cardZ[ci]; trueCard = (int)ci; }
                    if (drawn < 0 || trueCard < 0 || drawn == trueCard) { run = 0; continue; }
                    if (!carousel && std::fabs(cards[drawn].d) < std::fabs(cards[trueCard].d)) {
                        design++; run = 0; continue;   // inner-over-outer fan layering
                    }
                    if (zTrue - cardZ[drawn] < 16.0f) { seam++; run = 0; continue; }
                    mism++;
                    if (firstPx < 0) {
                        firstPx = (int)px;
                        drawnRom = cards[drawn].rom;
                        trueRom = cards[trueCard].rom;
                    }
                    run++;
                    maxW = std::max(maxW, run);
                }
                std::fprintf(stderr, "ovlcol: mism=%d seam=%d design=%d w=%d px=%d d=%d t=%d\n",
                             mism, seam, design, maxW, firstPx, drawnRom, trueRom);
            }
            // Swap trace (classic flow only - the carousel deck overlaps by
            // design and orders by depth): the two covers crossing the centre
            // - one leaving (d in (0,1) or (-1,0); the exact sides depend on
            // the step direction) and one arriving. Their on-screen x overlap
            // and which one is drawn on top (the smaller |d|, per the draw
            // order). The order flips when they exchange |d| = 0.5; the
            // turn-first pose leaves a gap between them there (measured
            // ~47 px at 60 degrees on the 640x480 canvas), so the flip must
            // happen with ovl <= 0.
            //   swap: a=ROM d=+0.42 b=ROM d=-0.58 ovl=-12.3 top=a
            if (!carousel) {
                const FlowCard* A = nullptr;   // crossing pair, d > 0
                const FlowCard* B = nullptr;   // crossing pair, d < 0
                for (const FlowCard& c : cards) {
                    if (c.fade <= 0.0f) continue;
                    if (c.d > 0.0f && c.d < 1.0f && (!A || c.d < A->d)) A = &c;
                    if (c.d < 0.0f && c.d > -1.0f && (!B || c.d > B->d)) B = &c;
                }
                if (A && B) {
                    float ovl = std::min(A->cR, B->cR) - std::max(A->cL, B->cL);
                    bool aTop = std::fabs(A->d) < std::fabs(B->d);
                    std::fprintf(stderr, "swap: a=%d d=%+.3f b=%d d=%+.3f ovl=%.1f top=%c\n",
                                 A->rom, A->d, B->rom, B->d, ovl, aTop ? 'a' : 'b');
                }
            }
        }

        SDL_Rect fanClip{(int)g.area.x, g.bandTop - 8,
                         (int)g.area.w, g.maxH + g.reflH + 8};
        SDL_RenderSetClipRect(ui.getRenderer(), &fanClip);

        // Reflections first (behind), then covers - each pass far to near by depth.
        // The cross-fade overlays (if any) follow their own pass: same card,
        // drawn on top of its still strips. Single-card lists, already in
        // emission order - no sort needed.
        bool geoOk = true;
        for (const FlowStrip& s : reflStrips) {
            if (SDL_RenderGeometry(ui.getRenderer(), s.tex, s.vv, 4, quadIdx, 6) != 0) {
                geoOk = false;
                break;
            }
        }
        if (geoOk) {
            for (const FlowStrip& s : vidReflStrips) {
                if (SDL_RenderGeometry(ui.getRenderer(), s.tex, s.vv, 4, quadIdx, 6) != 0) {
                    geoOk = false;
                    break;
                }
            }
        }
        if (geoOk) {
            for (const FlowStrip& s : coverStrips) {
                if (SDL_RenderGeometry(ui.getRenderer(), s.tex, s.vv, 4, quadIdx, 6) != 0) {
                    geoOk = false;
                    break;
                }
            }
        }
        if (geoOk) {
            for (const FlowStrip& s : vidCovStrips) {
                if (SDL_RenderGeometry(ui.getRenderer(), s.tex, s.vv, 4, quadIdx, 6) != 0) {
                    geoOk = false;
                    break;
                }
            }
        }
        if (!geoOk) {
            // No geometry support: whole-card upright bounding boxes, far to near.
            std::vector<int> order(cards.size());
            for (size_t i = 0; i < order.size(); ++i) order[i] = (int)i;
            std::sort(order.begin(), order.end(), [&](int a, int b) {
                return std::fabs(cards[a].d) > std::fabs(cards[b].d);
            });
            for (int pass = 0; pass < 2; ++pass) {   // 0 = reflections, 1 = covers
                for (int ci : order) {
                    const FlowCard& c = cards[ci];
                    SDL_Texture* tex = pass == 0 ? reflTex[ci] : c.tex;
                    if (!tex) continue;
                    float top = std::min(std::min(c.yTL, c.yTR), std::min(c.yBL, c.yBR));
                    float bot = std::max(std::max(c.yTL, c.yTR), std::max(c.yBL, c.yBR));
                    if (pass == 0) {
                        top = std::min(c.yBL, c.yBR);
                        bot = std::max(c.yBL, c.yBR) + g.reflH;
                    }
                    SDL_Rect rc{(int)std::lround(c.cL), (int)std::lround(top),
                                (int)std::lround(c.cR - c.cL), (int)std::lround(bot - top)};
                    SDL_RenderCopy(ui.getRenderer(), tex, nullptr, &rc);
                }
            }
        }

        // Last resort for a card that could not get any texture at all (the baked
        // placeholder failing): a plain upright card with the title.
        for (const FlowCard& c : cards) {
            if (c.tex) continue;
            bool sel = (c.rom == st.idx);
            int x0 = (int)std::lround(c.cL);
            int x1 = (int)std::lround(c.cR);
            int top = (int)std::lround(std::min(std::min(c.yTL, c.yTR), std::min(c.yBL, c.yBR)));
            int bot = (int)std::lround(std::max(std::max(c.yTL, c.yTR), std::max(c.yBL, c.yBR)));
            ui.box(x0, top, x1 - x0, bot - top, hex(0x1A232E),
                   hex(sel ? cfg.highlightColor : 0x394453), 1);
            int noArtSz = clampi(fontPx(cfg, 0.040, cfg.titleScale), 10, 22);
            ui.textFit((x0 + x1) / 2, (top + bot) / 2, x1 - x0 - 12,
                       romLabel(st, st.roms[c.rom], cfg), noArtSz,
                       hex(sel ? cfg.highlightColor : flowColor),
                       Face::DISPLAY, Align::CENTER);
        }

        // The star badge on the selected cover, if marked as a favourite.
        for (const FlowCard& c : cards) {
            if (c.rom != st.idx) continue;
            if (!isFavorite(st, st.roms[st.idx])) break;
            int sr = clampi((int)(g.maxH * 0.09f), 4, 9);
            int sx = (int)std::lround(c.cL) + sr + 3;
            int sy = (int)std::lround(c.yTL) + sr + 3;
            drawFilledCircle(ui, sx, sy, sr + 1, hex(0x141a22, 190));
            drawStar(ui, sx, sy, sr, hex(cfg.highlightColor, 240));
        }
        SDL_RenderSetClipRect(ui.getRenderer(), nullptr);

        // Caption: just the title, centered under the fan. Where the title sits
        // in the system - year, genre, index/total - is read out in the header.
        int titleSz = clampi(fontPx(cfg, 0.052, cfg.titleScale), 12, 26);
        int titleH = ui.textH(titleSz, Face::DISPLAY);
        int titleY = g.captionY;
        if (titleY + titleH > cfg.logicalH - g.hintReserve)
            titleY = cfg.logicalH - g.hintReserve - titleH;
        std::string title = romLabel(st, st.roms[st.idx], cfg);
        ui.textFit(cx, titleY, (int)g.area.w - 8, title, titleSz, hex(flowColor),
                   Face::DISPLAY, Align::CENTER);

        // Arrows at the ends of the fan when the list runs past it.
        uint32_t arrowCol = cfg.themeLayout.arrowColor;
        if (st.curSysConfig) {
            auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
            if (sysIt != cfg.systemThemeLayouts.end()) arrowCol = sysIt->second.arrowColor;
        }
        int arrowFont = clampi(fontPx(cfg, 0.03, cfg.chromeScale), 10, 20);
        int arrowY = g.bandTop + g.maxH / 2;
        bool moreLeft = cyclic || st.idx > 0;
        bool moreRight = cyclic || st.idx < total - 1;
        // A dark backing so the glyph still reads where a cover runs to the edge.
        // ui.text takes the top of the glyph, so lift both by half a line to keep
        // them level with the middle of the fan.
        int arrowTop = arrowY - arrowFont / 2;
        if (moreLeft) {
            ui.rect((int)g.area.x, arrowTop - 2, 13, arrowFont + 4, hex(0x0b0f14, 120));
            ui.text((int)g.area.x + 2, arrowTop, "<", arrowFont, hex(arrowCol, 210), Face::BODY, Align::LEFT);
        }
        if (moreRight) {
            ui.rect((int)g.area.x + (int)g.area.w - 13, arrowTop - 2, 13, arrowFont + 4, hex(0x0b0f14, 120));
            ui.text((int)g.area.x + (int)g.area.w - 2, arrowTop, ">", arrowFont, hex(arrowCol, 210),
                    Face::BODY, Align::RIGHT);
        }

        if (getenv("LAUNCHER_DEBUG")) {
            std::fprintf(stderr, "coverflow: %s sides=%d rotation=%.0f recede=%.0f gap=%.1f stack=%.1f box=%dx%d band=%d caption=%d anim=%.2f target=%d side=%+.2f cards=%d turn=%.2f persp=%d bright=%d speed=%.1f refl=%.2f dir=%s\n",
                         carousel ? "carousel" : "flow", g.sides, g.rotation, g.recede, g.centerGap, g.stackSpacing,
                         g.maxW, g.maxH, g.bandTop, g.captionY, st.scrollAnimX, st.scrollX, cfSlope, (int)cards.size(),
                         g.turnSpan, g.persp, g.sideBright, g.speed, cfg.cflow.reflection,
                         cfg.cflow.carouselUpRight ? "up-right" : "up-left");
            for (const FlowCard& c : cards)
                std::fprintf(stderr, "  card d=%+.2f yaw=%.2f z=%.1f x=[%.1f,%.1f] y=[%.1f,%.1f] bright=%d fade=%.2f%s rom=%d\n",
                             c.d, std::atan2(c.sinY, c.cosY) * 180.0f / (float)M_PI, c.zDepth,
                             c.cL, c.cR, c.yTL, c.yBR, c.bright, c.fade,
                             c.rom == st.idx ? " (selected)" : "", c.rom);
        }
    }

    // A favourites filter can leave a system with nothing to list; without a word
    // on the screen the panel would just be wallpaper and the hint bar.
    if (st.mode == AppState::Mode::RomList && st.roms.empty() && !st.allRoms.empty()) {
        int f = clampi(fontPx(cfg, 0.045f, cfg.titleScale), 12, 26);
        int g = clampi(fontPx(cfg, 0.024f, cfg.chromeScale), 9, 16);
        int titleH = ui.textH(f, Face::DISPLAY);
        int midY = H / 2 - titleH - 6;
        ui.textFit(W / 2, midY, W - 20, "NO FAVOURITES HERE", f, hex(cfg.highlightColor, 220),
                   Face::DISPLAY, Align::CENTER);
        ui.textFit(W / 2, midY + titleH + 4, W - 20, "SELECT + D MARKS A TITLE", g,
                   hex(0xb9c6d4, 200), Face::BODY, Align::CENTER);
    }
    // A launch that failed leaves a short note above the hint bar.
    if (st.noticeTime > 0.0f) {
        st.noticeTime -= (float)dt;
        int noteFont = clampi(fontPx(cfg, 0.022, cfg.chromeScale), 9, 16);
        int noteY = H - ui.textH(noteFont, Face::BODY) - (int)(H * 0.055f);
        Uint8 a = (Uint8)(220 * clampd(st.noticeTime, 0.0, 1.0));
        ui.text(W / 2, noteY, st.notice, noteFont, hex(st.noticeColor, a), Face::BODY, Align::CENTER);
    }
    drawKeyHints(ui, cfg, st, W, H);
}

// Opens a system's rom view from the strip: the rom list, the view mode the
// player last used in that system, the favourites filter, and the title the
// cursor was on. Shared by SELECT on the strip and by start-up: with
// [launch] exec = 1 the emulator replaces the launcher process, so coming back
// from a game means a fresh process that has to restore the view straight from
// resume.ini rather than showing the systems screen and injecting a synthetic
// SELECT to walk back into it.
static void enterRomView(AppState& st, AppConfig& cfg, int sysIdx) {
    if (sysIdx < 0 || sysIdx >= (int)st.systems.size()) return;
    st.idx = sysIdx;
    st.curSystem = st.systems[sysIdx];
    st.curSysConfig = &cfg.systems.at(st.curSystem);
    st.roms = getRoms(joinPath(st.baseDir, st.curSystem), *st.curSysConfig);
    st.allRoms = st.roms;   // the filter below narrows st.roms, never this
    st.meta = gameListFor(st.baseDir, st.curSystem);
    st.covers.meta = &st.meta;
    st.descFade = 1.0f;
    st.descKey.clear();
    st.descText.clear();
    st.descOldText.clear();
    st.covers.romsDir = st.baseDir;
    st.mode = AppState::Mode::RomList;
    st.sysIdx = sysIdx;
    // The view the player was last using in this system wins over the
    // config.ini default; an explicit View-panel choice wins over that.
    auto vit = st.viewCfg.find(st.curSystem);
    auto sit = st.selBySystem.find(st.curSystem);
    int mode = st.curSysConfig->coverFlowView ? 3
             : (st.curSysConfig->gridView ? 1 : (st.curSysConfig->horizontalView ? 0 : 2));
    if (sit != st.selBySystem.end() && sit->second.view >= 0) mode = sit->second.view;
    if (vit != st.viewCfg.end() && vit->second.set) mode = vit->second.mode;
    // The fan's side count and the list's wrap setting travel with the system in
    // resume.ini as well, so a cover flow set up once looks the same next time.
    if (sit != st.selBySystem.end()) {
        if (sit->second.sides > 0) viewSettings(st).sides = sit->second.sides;
        if (sit->second.flowStyle > 0) viewSettings(st).flowStyle = sit->second.flowStyle;
        if (sit->second.wrap >= 0) viewSettings(st).wrap = sit->second.wrap;
    }
    st.coverFlowView = mode == 3;
    st.horizontalView = mode == 0;
    st.gridView = mode == 1;
    st.scrollX = 0;
    st.scrollY = 0;
    st.hSelected = 0;
    st.gridCol = 0;
    st.gridRow = 0;
    st.scrollAnimX = 0.0f;
    st.scrollAnimating = false;
    st.tileZoom.clear();
    // Re-open on the title they left, not at the top of the list.
    int start = 0;
    if (sit != st.selBySystem.end() && !st.roms.empty())
        start = std::clamp(sit->second.idx, 0, (int)st.roms.size() - 1);
    // The system's SHOW filter (all titles or only the marked favourites)
    // travels in resume.ini with the rest of its view state.
    viewSettings(st).fav = (sit != st.selBySystem.end()) ? sit->second.fav : 0;
    if (viewSettings(st).fav > 0) {
        st.idx = start;
        applyRomFilter(cfg, st);
    } else {
        gotoRomIndex(st, cfg, start);
    }
    if (getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "enter %s: %d titles, selection %d\n",
                     st.curSystem.c_str(), (int)st.roms.size(), st.idx);
}

// Update UI state based on input
static void updateUI(AppState& st, const InputFrame& in, AppConfig& cfg, UI& ui) {
    if (!in.any()) return;
    if (st.menu.isVisible() || st.view.isVisible()) return;
    if (in.back) {
        if (st.mode == AppState::Mode::RomList) {
            rememberSelection(st);
            st.mode = AppState::Mode::Systems;
            st.idx = st.sysIdx;
            st.curSysConfig = nullptr;
            st.gridView = false;
            st.coverFlowView = false;
            st.horizontalView = st.curSysConfig ? st.curSysConfig->horizontalView : true;
            st.scrollY = 0;
            st.gridCol = 0;
            st.gridRow = 0;
            // Re-center the strip (or grid) around the previously selected system.
            if (st.systemsGrid) {
                setSystemsGridPos(st, cfg, st.idx);
            } else {
                centerSystemsStrip(st, cfg, st.idx);
            }
            // The next launcher start should open on the systems screen.
            saveResume(cfg, st);
            st.resumeDirty = false;
        }
        return;
    }
    if (in.gridToggle) {
        if (getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "view: cycle key\n");
        // X cycles the views quickly: strip <-> grid on the systems screen,
        // horizontal -> grid -> list in a rom list. Selecting the View panel
        // (Select) is where the view type and its element counts are configured.
        ViewSettings v = effectiveViewSettings(cfg, st, ui);
        int n = st.mode == AppState::Mode::Systems ? 2 : 4;
        v.mode = wrapIndex(v.mode + 1, n);
        applyViewSettings(cfg, st, v);
        return;
    }
    // L1/R1 (or the triggers) jump a whole page through long lists.
    if (in.pageLeft || in.pageRight) {
        int dir = in.pageRight ? 1 : -1;
        if (st.mode == AppState::Mode::Systems) {
            int total = (int)st.systems.size();
            if (total <= 0) return;
            if (st.systemsGrid) {
                GridGeom g = systemsGridGeom(cfg, viewSettings(st));
                int totalRows = (total + g.cols - 1) / g.cols;
                int rows = std::clamp(g.rows, 1, totalRows);
                st.sysGridScroll = std::clamp(st.sysGridScroll + dir * rows, 0, std::max(0, totalRows - rows));
                st.sysGridRow = dir > 0 ? rows - 1 : 0;
                st.idx = std::min((st.sysGridScroll + st.sysGridRow) * g.cols + st.sysGridCol, total - 1);
            } else {
                int numTiles = systemsStripTiles(cfg, st);
                bool cyclic = systemsStripWrap(cfg, st) && total > numTiles;
                if (cyclic) st.scrollX += dir * numTiles;
                else st.scrollX = std::clamp(st.scrollX + dir * numTiles, 0, std::max(0, total - numTiles));
                st.scrollAnimating = true;
                st.idx = cyclic ? wrapIndex(st.scrollX + st.hSelected, total)
                                : std::clamp(st.scrollX + st.hSelected, 0, total - 1);
            }
        } else if (!st.roms.empty()) {
            int total = (int)st.roms.size();
            if (st.gridView) {
                int cols = st.gridCols;
                int totalRows = (total + cols - 1) / cols;
                st.scrollY = std::clamp(st.scrollY + dir, 0, std::max(0, totalRows - 1));
                st.gridRow = dir > 0 ? st.visibleRows - 1 : 0;
                st.idx = std::min((st.scrollY + st.gridRow) * cols + st.gridCol, total - 1);
            } else if (st.coverFlowView) {
                CoverFlowGeom g = coverFlowGeom(cfg, st.curSysConfig, viewSettings(st));
                int visible = 2 * g.sides + 1;
                if (g.wrap && total > visible) st.scrollX += dir * visible;
                else st.scrollX = std::clamp(st.scrollX + dir * visible, -g.sides, total - 1 - g.sides);
                st.scrollAnimating = true;
                st.idx = wrapIndex(st.scrollX + g.sides, total);
            } else if (st.horizontalView) {
                HorizontalLayout hl = horizontalLayout(cfg, st.curSysConfig, viewSettings(st));
                int visible = std::min(hl.tiles, total);
                if (horizontalCyclic(hl, total)) st.scrollX += dir * visible;
                else st.scrollX = std::clamp(st.scrollX + dir * visible, 0, std::max(0, total - visible));
                st.scrollAnimating = true;
                st.idx = wrapIndex(st.scrollX + st.hSelected, total);
            } else {
                // A page is a screen of list lines, which follows the text size.
                int page = std::max(1, effectiveViewSettings(cfg, st, ui).lines);
                st.idx = std::clamp(st.idx + dir * page, 0, total - 1);
            }
        }
        return;
    }
    if (in.select) {
        if (st.mode == AppState::Mode::Systems) {
            enterRomView(st, cfg, st.idx);
        } else if (!st.roms.empty()) {
            // A on a rom: the main loop starts the game and waits for it to end.
            st.playRequested = true;
            std::printf("play: %s/%s\n", st.curSystem.c_str(), st.roms[st.idx].c_str());
        }
        return;
    }
    // Navigation
    // Handle HOME/END for jumping to first/last
    if (st.mode == AppState::Mode::Systems) {
        int totalItems = (int)st.systems.size();
        if (totalItems <= 0) return;
        if (st.systemsGrid) {
            GridGeom g = systemsGridGeom(cfg, viewSettings(st));
            int cols = g.cols;
            int totalRows = (totalItems + cols - 1) / cols;
            int visibleRows = std::clamp(g.rows, 1, totalRows);
            if (in.home) {
                setSystemsGridPos(st, cfg, 0);
            } else if (in.end_) {
                setSystemsGridPos(st, cfg, totalItems - 1);
            } else {
                if (in.dx > 0.5f) { if (st.sysGridCol < cols - 1) ++st.sysGridCol; }
                else if (in.dx < -0.5f) { if (st.sysGridCol > 0) --st.sysGridCol; }
                if (in.dy > 0.5f) {
                    if (st.sysGridRow < visibleRows - 1) ++st.sysGridRow;
                    else if (st.sysGridScroll + visibleRows < totalRows) { ++st.sysGridScroll; st.sysGridRow = visibleRows - 1; }
                } else if (in.dy < -0.5f) {
                    if (st.sysGridRow > 0) --st.sysGridRow;
                    else if (st.sysGridScroll > 0) { --st.sysGridScroll; st.sysGridRow = visibleRows - 1; }
                }
                st.idx = (st.sysGridScroll + st.sysGridRow) * cols + st.sysGridCol;
                if (st.idx >= totalItems) st.idx = totalItems - 1;
            }
            return;
        }
        int numTiles = systemsStripTiles(cfg, st);
        int maxScroll = std::max(0, totalItems - numTiles);
        // Same wrap setting as the horizontal rom list: when more systems exist
        // than slots, the strip cycles so the selection never pins to an edge.
        bool cyclic = systemsStripWrap(cfg, st) && totalItems > numTiles;

        // Preload the icons for tiles about to slide in (like the rom horizontal
        // view), so the animation never stalls on a texture load.
        auto preloadAround = [&](int scroll) {
            for (int j = scroll - 1; j <= scroll + numTiles; ++j) {
                int sysIdx = cyclic ? wrapIndex(j, totalItems) : j;
                if (sysIdx < 0 || sysIdx >= totalItems) continue;
                st.covers.loadCover(cfg.systems.at(st.systems[sysIdx]), st.systems[sysIdx]);
            }
        };

        if (in.home) {
            // Center the first system in the middle slot.
            st.hSelected = std::min((numTiles - 1) / 2, totalItems - 1);
            st.scrollX = cyclic ? -st.hSelected : 0;
            st.idx = 0;
            st.scrollAnimX = (float)st.scrollX;
            st.scrollAnimating = false;
        } else if (in.end_) {
            // Center the last system in the middle slot.
            st.hSelected = std::min(numTiles - 1, totalItems - 1);
            st.scrollX = cyclic ? totalItems - 1 - st.hSelected : maxScroll;
            st.idx = totalItems - 1;
            st.scrollAnimX = (float)st.scrollX;
            st.scrollAnimating = false;
        } else {
            int step = 0;
            if (in.dx > 0.5f) step = 1;
            else if (in.dx < -0.5f) step = -1;
            else if (in.dy > 0.5f) step = 1;
            else if (in.dy < -0.5f) step = -1;
            if (step != 0) {
                if (cyclic) {
                    // Unbounded scroll; the draw code folds it back into range
                    // once the animation settles. The selection stays in the
                    // same visible slot, so it remains centered.
                    st.scrollX += step;
                    st.scrollAnimating = true;
                    preloadAround(st.scrollX);
                } else {
                    int newScroll = st.scrollX + step;
                    if (newScroll >= 0 && newScroll <= maxScroll) {
                        st.scrollX = newScroll;
                        st.scrollAnimating = true;
                        preloadAround(st.scrollX);
                    } else {
                        // List fits entirely on screen: wrap the highlight slots.
                        int slotMax = std::min(numTiles - 1, totalItems - 1);
                        st.hSelected = wrapIndex(st.hSelected + step, slotMax + 1);
                    }
                }
            }
            st.idx = cyclic ? wrapIndex(st.scrollX + st.hSelected, totalItems)
                            : std::clamp(st.scrollX + st.hSelected, 0, totalItems - 1);
        }
        return;
    } else if (st.mode == AppState::Mode::RomList) {
        if (in.home && !st.roms.empty()) {
            if (st.coverFlowView) { centerCoverFlow(st, cfg, 0); return; }
            st.idx = 0;
            st.scrollY = 0;
            st.gridRow = 0;
            st.gridCol = 0;
            st.scrollX = 0;
            if (st.horizontalView) {
                int visibleCount = std::min(horizontalLayout(cfg, st.curSysConfig, viewSettings(st)).tiles, (int)st.roms.size());
                st.hSelected = (visibleCount - 1) / 2;
            } else {
                st.hSelected = 0;
            }
            st.scrollAnimX = 0.0f;
            st.scrollAnimating = false;
        } else if (in.end_ && !st.roms.empty()) {
            if (st.coverFlowView) { centerCoverFlow(st, cfg, (int)st.roms.size() - 1); return; }
            st.idx = (int)st.roms.size() - 1;
            // Recalculate grid position from idx
            int colsPerScreen = st.gridCols;
            st.gridCol = st.idx % colsPerScreen;
            st.gridRow = (st.idx / colsPerScreen) % st.visibleRows;
            st.scrollY = st.idx / (colsPerScreen * st.visibleRows);
            // Recalculate horizontal view position from idx with animation
            if (st.horizontalView) {
                int visibleCount = std::min(horizontalLayout(cfg, st.curSysConfig, viewSettings(st)).tiles, (int)st.roms.size());
                st.scrollX = std::max(0, st.idx - (visibleCount - 1));
                st.hSelected = st.idx - st.scrollX;
                st.scrollAnimX = (float)st.scrollX;
                st.scrollAnimating = false;
            }
        }
    }
    if (st.mode == AppState::Mode::RomList && st.gridView && st.roms.size() > 0) {
        int colsPerScreen = st.gridCols;
        int totalRows = (st.roms.size() + colsPerScreen - 1) / colsPerScreen;
        // Handle horizontal movement
        if (in.dx < -0.5f) {
            --st.gridCol;
            if (st.gridCol < 0) st.gridCol = 0;
        } else if (in.dx > 0.5f) {
            ++st.gridCol;
            if (st.gridCol >= colsPerScreen) {
                st.gridCol = colsPerScreen - 1;
            }
        }
        // Handle vertical movement
        if (in.dy < -0.5f) {
            --st.gridRow;
            if (st.gridRow < 0) {
                st.gridRow = 0;
                if (st.scrollY > 0) --st.scrollY;
            }
        } else if (in.dy > 0.5f) {
            ++st.gridRow;
            if (st.gridRow >= st.visibleRows) {
                if (st.scrollY + st.visibleRows < totalRows) {
                    ++st.scrollY;
                    st.gridRow = st.visibleRows - 1;
                } else {
                    st.gridRow = st.visibleRows - 1;
                }
            }
        }
        // Calculate idx from grid position
        st.idx = (st.scrollY * colsPerScreen) + (st.gridRow * colsPerScreen) + st.gridCol;
        if (st.idx >= (int)st.roms.size()) st.idx = st.roms.size() - 1;
    } else if (st.mode == AppState::Mode::RomList && st.coverFlowView && st.roms.size() > 0) {
        // The fan has one slot, so left/right (and up/down, for players who think
        // of it as a list) step to the neighbouring title and the whole fan slides.
        int total = (int)st.roms.size();
        CoverFlowGeom g = coverFlowGeom(cfg, st.curSysConfig, viewSettings(st));
        int visible = 2 * g.sides + 1;
        bool cyclic = g.wrap && total > visible;

        int step = 0;
        if (in.dx > 0.5f) step = 1;
        else if (in.dx < -0.5f) step = -1;
        else if (in.dy > 0.5f) step = 1;
        else if (in.dy < -0.5f) step = -1;
        if (step == 0) return;

        int newScroll = st.scrollX + step;
        // The window may hang over either end of the list as long as the middle slot
        // is a real title; the slots that fall off are simply not drawn.
        if (cyclic || (newScroll >= -g.sides && newScroll <= total - 1 - g.sides)) {
            st.scrollX = newScroll;
            st.scrollAnimating = true;
            if (st.curSysConfig) {
                for (int j = newScroll - 1; j <= newScroll + visible + 1; ++j) {
                    if (!cyclic && (j < 0 || j >= total)) continue;
                    st.covers.loadCover(*st.curSysConfig, st.roms[wrapIndex(j, total)]);
                }
            }
        }
        st.hSelected = g.sides;
        st.idx = wrapIndex(st.scrollX + g.sides, total);
    } else if (st.mode == AppState::Mode::RomList && st.horizontalView && st.roms.size() > 0) {
        // Horizontal view navigation. scrollX changes immediately; drawUI animates
        // scrollAnimX toward it, so repeats never wait on the animation.
        int totalItems = (int)st.roms.size();
        HorizontalLayout hl = horizontalLayout(cfg, st.curSysConfig, viewSettings(st));
        int visibleCount = std::min(hl.tiles, totalItems);
        int maxScroll = std::max(0, totalItems - visibleCount);
        bool cyclic = horizontalCyclic(hl, totalItems);

        int step = (in.dx < -0.5f) ? -1 : (in.dx > 0.5f) ? 1 : 0;
        if (step != 0) {
            int newScroll = st.scrollX + step;
            if (cyclic || (newScroll >= 0 && newScroll <= maxScroll)) {
                // Scroll the strip (cyclic: unbounded, drawUI folds it back into range)
                st.scrollX = newScroll;
                st.scrollAnimating = true;
                if (st.curSysConfig) {
                    for (int j = newScroll - 1; j <= newScroll + visibleCount; ++j) {
                        if (!cyclic && (j < 0 || j >= totalItems)) continue;
                        st.covers.loadCover(*st.curSysConfig, st.roms[wrapIndex(j, totalItems)]);
                    }
                }
            } else if (hl.wrap) {
                // Whole list fits on screen: move the highlight, wrapping around
                st.hSelected = wrapIndex(st.hSelected + step, visibleCount);
            } else {
                // Scroll limit reached: move the highlight on towards the end of the list
                st.hSelected = std::clamp(st.hSelected + step, 0, visibleCount - 1);
            }
        }

        // Handle vertical movement (select within visible range)
        if (in.dy < -0.5f) --st.hSelected;
        else if (in.dy > 0.5f) ++st.hSelected;
        st.hSelected = std::clamp(st.hSelected, 0, visibleCount - 1);

        st.idx = wrapIndex(st.scrollX + st.hSelected, totalItems);
    } else {
        // List navigation (RomList, plain list view)
        if (in.dy < -0.5f) {
            if (st.idx > 0) --st.idx;
        } else if (in.dy > 0.5f) {
            if (st.mode == AppState::Mode::RomList && st.idx+1 < (int)st.roms.size()) ++st.idx;
        }
    }
}

// =================================================================== main

// The emulator needs the RAM more than the front end does: the board has 121 MB
// and the heavier cores run right up to it, with a resident front end being what
// tips them into the OOM killer. Everything the launcher caches is rebuildable,
// so it is dropped before the fork and read back when the game is over.
static void releaseViewMemory(AppState& st) {
    st.covers.dispose();
    st.backgrounds.dispose();
    std::unordered_map<std::string, RomMeta>().swap(st.meta);
    std::vector<std::string>().swap(st.roms);
    std::unordered_map<int, float>().swap(st.tileZoom);
    st.descText.clear();
    st.descOldText.clear();
    st.titleText.clear();
    st.titleOldText.clear();
#if defined(__linux__)
    malloc_trim(0);
#endif
}

// =================================================================== display handoff

// KMSDRM holds DRM master, and a Vulkan/KMS emulator cannot modeset while we
// hold it: with the launcher up, retroarch dies at "[Vulkan] Failed to create
// KHR_display surface". The knulli SDL2's kmsdrm driver is built for exactly
// this coexistence: KMSDRM_InitDisplays() drops master right after probing
// ("Block for Vulkan compatibility"), and master is taken again per window -
// KMSDRM_CreateWindow() -> GBMInit() sets master, KMSDRM_DestroyWindow() ->
// GBMDeinit() drops it (or closes the fd) for the last window. So handing the
// display over is just destroying window + renderer: every texture dies with
// the renderer (releaseViewMemory, ui.releaseGpu and gVideo.halt have already
// dropped their caches), master goes with the window, and everything
// renderer-bound is re-pointed and reloaded from disk when the game exits.
// The video subsystem itself (display list, evdev) stays up - no re-probing,
// which matters because the driver pins one connector (/var/run/drmConn) and
// re-probing after a Vulkan session is not reliable.
static void releaseDisplay(SDL_Window*& win, SDL_Renderer*& ren, UI& ui) {
    ui.releaseGpu();          // text textures; the TTF faces are CPU-side
    gDisplay.detach();        // the rotation canvas, if any
    SDL_DestroyRenderer(ren); // takes every remaining texture with it
    ren = nullptr;
    if (gDisplay.fbMode()) {
        gDisplay.closeFb();   // unmapped, and the console back in text mode
        return;
    }
    SDL_DestroyWindow(win);   // last window -> GBMDeinit -> DRM master released
    win = nullptr;
}

// Rebuild window + renderer after the emulator is gone. Window creation takes
// DRM master again (GBMInit) and modesets the panel; retry for a couple of
// seconds in case the device is slow to hand it back. Hints (render driver,
// scale quality, X11 EGL) are process-global, so the same creation path as
// startup applies.
static bool acquireDisplay(SDL_Window*& win, SDL_Renderer*& ren, UI& ui,
                           const AppConfig& cfg) {
    const bool dbg = getenv("LAUNCHER_DEBUG") != nullptr;
    // The frame buffer had no window: open it again at the same logical size.
    if (win == nullptr && SDL_GetCurrentVideoDriver() &&
        std::string(SDL_GetCurrentVideoDriver()) == "dummy") {
        int lw = cfg.logicalW, lh = cfg.logicalH;
        ren = gDisplay.openFb(lw, lh, false);
        if (!ren) return false;
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        ui.ren = ren;
        return true;
    }
    int winW = 0, winH = 0;
    gDisplay.windowSize(cfg.logicalW, cfg.logicalH, cfg.windowScale, winW, winH);
    for (int attempt = 0;; attempt++) {
        if (attempt > 0) {
            if (attempt >= 8) return false;
            SDL_Delay(250);
        }
        win = SDL_CreateWindow(
            "emulation launcher", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
            winW, winH, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
        if (!win) {
            if (dbg)
                std::fprintf(stderr, "display: acquire %d: window failed: %s\n",
                             attempt, SDL_GetError());
            continue;
        }
        ren = SDL_CreateRenderer(win, -1,
                                 SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
        if (ren) break;
        if (dbg)
            std::fprintf(stderr, "display: acquire %d: renderer failed: %s\n",
                         attempt, SDL_GetError());
        SDL_DestroyWindow(win);
        win = nullptr;
    }
    gDisplay.attach(ren, cfg.logicalW, cfg.logicalH);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    ui.ren = ren;
    if (getenv("LAUNCHER_DEBUG")) {
        SDL_RendererInfo ri{};
        SDL_GetRendererInfo(ren, &ri);
        std::fprintf(stderr, "display: re-acquired renderer=%s\n",
                     ri.name ? (const char*)ri.name : "?");
    }
    return true;
}

static void reloadViewMemory(AppState& st, const AppConfig& cfg) {
    if (st.mode != AppState::Mode::RomList || st.curSysConfig == nullptr) return;
    st.allRoms = getRoms(joinPath(st.baseDir, st.curSystem), *st.curSysConfig);
    st.meta = gameListFor(st.baseDir, st.curSystem);
    st.covers.meta = &st.meta;
    st.covers.romsDir = st.baseDir;
    // The list on screen is the filtered one, so rebuilding it has to honour the
    // system's SHOW setting rather than just re-reading the directory.
    applyRomFilter(cfg, st);
}

// GAME menu -> RESCAN ROMS: re-read the rom folders from disk so content added
// over wifi or adb shows up without a restart. The systems list is rebuilt (a
// system whose last rom went away drops off, a newly-filled one joins) and the
// open system's list is refreshed through reloadViewMemory, which keeps the
// title under the cursor and honours the favourites filter.
static void rescanRomFolders(AppState& st, AppConfig& cfg) {
    st.systems = getSystems(cfg.romsDir, cfg.systems);
    const int maxIdx = std::max(0, (int)st.systems.size() - 1);

    if (st.mode == AppState::Mode::RomList && st.curSysConfig != nullptr) {
        auto it = std::find(st.systems.begin(), st.systems.end(), st.curSystem);
        if (it == st.systems.end()) {
            // The open system lost its last rom: fall back to the systems
            // screen the way BACK would.
            bool hv = st.curSysConfig->horizontalView;
            rememberSelection(st);
            st.mode = AppState::Mode::Systems;
            st.idx = clampi(st.sysIdx, 0, maxIdx);
            st.curSysConfig = nullptr;
            st.gridView = false;
            st.coverFlowView = false;
            st.horizontalView = hv;
            st.scrollY = 0;
            st.gridCol = 0;
            st.gridRow = 0;
            if (!st.systems.empty()) {
                if (st.systemsGrid) setSystemsGridPos(st, cfg, st.idx);
                else centerSystemsStrip(st, cfg, st.idx);
            }
            saveResume(cfg, st);
            st.resumeDirty = false;
        } else {
            st.sysIdx = (int)(it - st.systems.begin());
            reloadViewMemory(st, cfg);
            st.notice = st.curSystem + ": " +
                        std::to_string((int)st.allRoms.size()) + " TITLES";
        }
    } else {
        st.idx = clampi(st.idx, 0, maxIdx);
        if (!st.systems.empty()) {
            if (st.systemsGrid) setSystemsGridPos(st, cfg, st.idx);
            else centerSystemsStrip(st, cfg, st.idx);
        }
        st.notice = std::to_string((int)st.systems.size()) + " SYSTEMS";
    }
    st.noticeColor = (int)cfg.highlightColor;
    st.noticeTime = 3.0f;
    if (getenv("LAUNCHER_DEBUG"))
        std::fprintf(stderr, "rescan: %d systems, mode %d, notice \"%s\"\n",
                     (int)st.systems.size(), (int)st.mode, st.notice.c_str());
}

int main(int argc, char** argv) {
    // Optional: --snapshot <file.bmp> renders a few frames then writes the final
    // frame to a BMP and exits (useful for headless UI checks / screenshots).
    std::string snapshotPath;
    int snapshotFrame = 60;  // --snapshot-frame N: capture at frame N (default 60)
    int autoNav = 0;  // --autonav N: inject N right-presses (headless nav testing)
    int autoNavV = 0; // --autonav-v N: inject N down-presses
    int cliApiEnable = -1;        // --api / --no-api override [api] enabled
    int cliApiPort = -1;          // --api-port N
    std::string cliApiBind;       // --api-bind ADDR
    bool gridStart = false; // --grid: start the systems view in grid mode
    int gridToggles = 0;    // --toggle-grid N: inject N G-presses
    int autoPage = 0;       // --autopage N: inject N R1/L1 presses (negative = page left)
    int selectFrame = 0;    // --select-frame N: inject a select press at frame N
    std::vector<int> menuFrames;  // --menu-frame N[,N...]: inject Start presses at those frames
    bool liveKeys = false;        // --live-keys: read one pad key per line from stdin
    std::vector<int> viewFrames;  // --view-frame N[,N...]: inject Select presses (View panel)
    struct Inject {
        int frame = 0;            // frame-based press: fire while frameCount is in [frame, frame+frames)
        std::string key;
        int frames = 1;
        double at = -1.0;         // time-based press: fire when the loop has run for `at` seconds
        double hold = 1.0 / 61.0; // seconds held, for the time-based form
        bool holdExplicit = false; // "T:key:N" with an N: the press really is a hold
        bool fired = false;
    };
    std::vector<Inject> injects;  // --script "F:key[,F:key:N]...": press key at frame F,
                                   // optionally held for N frames (for tap/hold behaviour).
                                   // A time with a dot - "1.5:select" or "1.5:sel:0.1" - is
                                   // seconds of wall clock since the main loop started, which
                                   // keeps a scripted walkthrough lined up with real time even
                                   // when the emulator blocks the loop for a minute.
    // "20,40" -> {20, 40}: frame lists for the headless test hooks.
    auto parseFrames = [](const std::string& spec) {
        std::vector<int> out;
        size_t pos = 0;
        while (pos < spec.size()) {
            size_t next = spec.find(',', pos);
            int f = std::atoi(spec.substr(pos, next - pos).c_str());
            if (f > 0) out.push_back(f);
            if (next == std::string::npos) break;
            pos = next + 1;
        }
        return out;
    };
    int cliBattery = -1;    // --battery N: force the header battery percentage
    int cliWifi = -1;       // --wifi 0/1: force the header Wi-Fi indicator
    int cliBt = -1;         // --bt 0/1: force the header Bluetooth indicator
    bool noStatus = false;  // --no-status: hide the status cluster
    bool noHints = false;   // --no-hints: hide the bottom controller hint bar
    bool noDescriptions = false;  // --no-descriptions: hide the rom description block
    std::string cliStripLabels;   // --strip-labels all|selected: horizontal strip labels
    double cliFadeRate = 0.0;     // --fade-rate X: crossfade speed of caption/description
    double cliDescDelay = -1.0;   // --desc-delay X: seconds before the description fades in
    bool noDescScroll = false;    // --no-desc-scroll: long descriptions stay cut off
    double cliScrollSpeed = -1.0; // --desc-scroll-speed X: px/s of the scroll-up loop
    double cliScrollHold = -1.0;  // --desc-scroll-hold X: seconds held at each end
    int cliVolume = -1;       // --volume N: global mixer level for this run (0..100)
    int cliBrightness = -1;   // --brightness N: LCD backlight for this run (15..100)
    bool noLaunch = false;  // --no-launch: print the command instead of starting the game
    bool noDaemon = false;  // --no-daemon: exec emulatorlauncher instead of asking configgend
    double cliFontScale = 0.0;  // --font-scale X: base text scale for this run
    double cliTitle = 0.0;      // --title-scale X: rom labels, descriptions, metadata
    double cliChrome = 0.0;     // --chrome-scale X: header, clock, hint bar
    double cliMenu = 0.0;       // --menu-scale X: menu and view card
    std::string startSystem; // --system <name>: jump straight into that system
    std::string cliArt;      // --art <kind>: prefer that art kind (title, snap, box, marquee, ...)
    std::string cliBg;       // --background <name>: use this backdrop for the whole run
    std::string cliCore;     // --core <name>: run the system with that libretro core
    std::string baseArg;    // --base <dir>: app directory (config.ini, theme.ini, assets/)
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "--grid") { gridStart = true; continue; }
        if (std::string(argv[i]) == "--no-status") { noStatus = true; continue; }
        if (std::string(argv[i]) == "--no-hints") { noHints = true; continue; }
        if (std::string(argv[i]) == "--no-descriptions") { noDescriptions = true; continue; }
        if (std::string(argv[i]) == "--no-launch") { noLaunch = true; continue; }
        if (std::string(argv[i]) == "--no-daemon") { noDaemon = true; continue; }
        if (std::string(argv[i]) == "--font-scale") { cliFontScale = std::atof(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--title-scale") { cliTitle = std::atof(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--chrome-scale") { cliChrome = std::atof(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--menu-scale") { cliMenu = std::atof(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--fade-rate") { cliFadeRate = std::atof(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--desc-delay") { cliDescDelay = std::atof(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--no-desc-scroll") { noDescScroll = true; continue; }
        if (std::string(argv[i]) == "--desc-scroll-speed") { cliScrollSpeed = std::atof(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--desc-scroll-hold") { cliScrollHold = std::atof(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--volume") { cliVolume = std::atoi(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--brightness") { cliBrightness = std::atoi(argv[i + 1]); continue; }
        if (std::string(argv[i]) == "--system") { startSystem = argv[i + 1]; continue; }
        if (std::string(argv[i]) == "--art") { cliArt = argv[i + 1]; continue; }
        if (std::string(argv[i]) == "--background") { cliBg = argv[i + 1]; continue; }
        if (std::string(argv[i]) == "--core") { cliCore = argv[i + 1]; continue; }
        if (std::string(argv[i]) == "--api") { cliApiEnable = 1; continue; }
        if (std::string(argv[i]) == "--no-api") { cliApiEnable = 0; continue; }
        if (i + 1 >= argc) continue;
        if (std::string(argv[i]) == "--api-port") cliApiPort = std::atoi(argv[i + 1]);
        else if (std::string(argv[i]) == "--api-bind") cliApiBind = argv[i + 1];
        else if (std::string(argv[i]) == "--strip-labels") cliStripLabels = lower(trim(argv[i + 1]));
        else if (std::string(argv[i]) == "--base") baseArg = argv[i + 1];
        else if (std::string(argv[i]) == "--snapshot") snapshotPath = argv[i + 1];
        else if (std::string(argv[i]) == "--autonav") autoNav = std::atoi(argv[i + 1]);
        else if (std::string(argv[i]) == "--autonav-v") autoNavV = std::atoi(argv[i + 1]);
        else if (std::string(argv[i]) == "--snapshot-frame") snapshotFrame = std::atoi(argv[i + 1]);
        else if (std::string(argv[i]) == "--toggle-grid") gridToggles = std::atoi(argv[i + 1]);
        else if (std::string(argv[i]) == "--autopage") autoPage = std::atoi(argv[i + 1]);
        else if (std::string(argv[i]) == "--menu-frame") {
            // Accept a comma separated list so the slide in and out can both be
            // captured in one run: --menu-frame 20,40.
            menuFrames = parseFrames(argv[i + 1]);
        }
        else if (std::string(argv[i]) == "--view-frame")
            viewFrames = parseFrames(argv[i + 1]);
        else if (std::string(argv[i]) == "--select-frame") selectFrame = std::atoi(argv[i + 1]);
        else if (std::string(argv[i]) == "--live-keys") liveKeys = true;
        else if (std::string(argv[i]) == "--script") {
            // --script "20:menu,25:down,30:select" injects presses at given
            // frames so menu/sub-menu flows can be driven headlessly.
            std::string spec = argv[i + 1];
            size_t pos = 0;
            while (pos < spec.size()) {
                size_t next = spec.find(',', pos);
                std::string item = spec.substr(pos, next - pos);
                size_t colon = item.find(':');
                if (colon != std::string::npos) {
                    std::string key = trim(item.substr(colon + 1));
                    int held = 1;
                    double holdSec = -1.0;
                    // "F:key:N" holds the key for N frames, which is how the
                    // tap-vs-hold behaviour of Select is exercised headlessly.
                    size_t colon2 = key.find(':');
                    if (colon2 != std::string::npos) {
                        std::string h = trim(key.substr(colon2 + 1));
                        if (h.find('.') != std::string::npos) holdSec = std::atof(h.c_str());
                        else held = std::atoi(h.c_str());
                        key = trim(key.substr(0, colon2));
                    }
                    if (held < 1) held = 1;
                    Inject inj;
                    inj.key = key;
                    std::string when = trim(item.substr(0, colon));
                    if (when.find('.') != std::string::npos) {
                        inj.at = std::atof(when.c_str());
                        inj.hold = (holdSec > 0.0) ? holdSec : (double)held / 61.0;
                        inj.holdExplicit = holdSec > 0.0;
                    } else {
                        inj.frame = std::atoi(when.c_str());
                        inj.frames = (holdSec > 0.0) ? std::max(1, (int)(holdSec * 61.0)) : held;
                        inj.holdExplicit = holdSec > 0.0;
                    }
                    injects.push_back(inj);
                }
                if (next == std::string::npos) break;
                pos = next + 1;
            }
        }
        else if (std::string(argv[i]) == "--battery") cliBattery = std::atoi(argv[i + 1]);
        else if (std::string(argv[i]) == "--wifi") cliWifi = clampi(std::atoi(argv[i + 1]), 0, 1);
        else if (std::string(argv[i]) == "--bt") cliBt = clampi(std::atoi(argv[i + 1]), 0, 1);
    }

    // Read the configuration before opening the window: the logical resolution
    // and the window scale both come from config.ini.
    std::string baseDir = resolveBaseDir(baseArg);
    AppConfig cfg;
    parseSettings(baseDir, cfg);
    parseDisplay(baseDir, cfg);
    if (getenv("LAUNCHER_DEBUG") && !cfg.launch.command.empty()) {
        std::fprintf(stderr, "launch: shell command: %s\n", cfg.launch.command.c_str());
    }
    // Command line wins over config.ini for the status widgets (test hooks).
    if (cliBattery >= 0) cfg.statusBattery = cliBattery;
    if (cliWifi >= 0) cfg.statusWifi = cliWifi;
    if (cliBt >= 0) cfg.statusBt = cliBt;
    if (noStatus) cfg.statusVisible = false;
    if (noHints) cfg.showHints = false;
    if (noDescriptions) cfg.showDescriptions = false;
    // Command line wins over config.ini for the control API as well.
    if (cliApiEnable >= 0) cfg.apiEnabled = cliApiEnable == 1;
    if (cliApiPort >= 0) cfg.apiPort = clampi(cliApiPort, 0, 65535);
    if (!cliApiBind.empty()) cfg.apiBind = cliApiBind;
    // Command line wins over config.ini for the strip label mode too.
    if (cliStripLabels == "selected" || cliStripLabels == "current" || cliStripLabels == "one")
        cfg.stripLabelsSelectedOnly = true;
    else if (cliStripLabels == "all") cfg.stripLabelsSelectedOnly = false;
    if (cliFadeRate > 0.0) cfg.fadeRate = (float)cliFadeRate;
    if (cliDescDelay >= 0.0) cfg.descDelay = (float)cliDescDelay;
    if (noDescScroll) cfg.descScroll = false;
    if (cliScrollSpeed > 0.0) cfg.descScrollSpeed = (float)cliScrollSpeed;
    if (cliScrollHold >= 0.0) cfg.descScrollHold = (float)cliScrollHold;
    if (noLaunch) cfg.launch.dryRun = true;
    if (noDaemon) cfg.launch.useDaemon = false;
    auto applyScale = [&](double cli, float& current) {
        if (cli <= 0.0) return;
        double v = cli;
        if (v > 3.0) v /= 100.0;   // "110" read as a percentage
        current = (float)clampd(v, 0.6, 2.0);
    };
    if (cliFontScale > 0.0) {
        applyScale(cliFontScale, cfg.titleScale);
        applyScale(cliFontScale, cfg.chromeScale);
        applyScale(cliFontScale, cfg.menuScale);
    }
    applyScale(cliTitle, cfg.titleScale);
    applyScale(cliChrome, cfg.chromeScale);
    applyScale(cliMenu, cfg.menuScale);
    // Background music: config.ini seeds the toggle, volume.ini remembers the
    // last choice. Loaded BEFORE initVolume: initVolume mirrors the mixer state
    // into volume.ini, and that file now carries the music key too - the toggle
    // has to be in gMusicOn first or the write would reset it to the default.
    // The player opens its audio device lazily, so a machine without one (or
    // without the knulli tracks) simply runs without music.
    initMusic(cfg);
    // Mixer: config.ini seeds the level, volume.ini from an earlier session wins,
    // --volume overrides for this run.
    initVolume(cfg);
    if (cliVolume >= 0) setVolume(cfg, cliVolume, cfg.volumeMuted);
    initBrightness(cfg);
    if (cliBrightness >= 0) setBrightness(cfg, cliBrightness);
    // System level sync: start watching the sink and the backlight from the
    // first frames, so the hardware volume/brightness keys show up in the menu
    // (value and level panel). While the music gate waits, key-sized volume
    // moves are still adopted - they retarget the gate onto the user's level
    // (updateLevelSync handles the window).
    levelSyncArm();
    // Music gate: started only now, so the volume init above has already put
    // the saved level on the sink when the gate starts watching it.
    if (gMusicGateWanted) startMusicGate();
    cfg.systems = loadSystemConfig(baseDir + "config.ini", cfg.defaultCoverDir, cfg.defaultArtOrder);
    loadCoreOverrides(cfg, cfg.systems);
    if (!cliCore.empty()) {
        // --core <name>: force the core for this run. With --system it applies to
        // that system; otherwise to every system that lists the core.
        if (!startSystem.empty()) {
            auto it = cfg.systems.find(startSystem);
            if (it != cfg.systems.end()) {
                bool known = false;
                for (const auto& c : it->second.cores) if (c.core == cliCore) { known = true; break; }
                if (!known) {
                    CoreChoice c;
                    c.core = cliCore;
                    c.label = coreDisplayName(cliCore);
                    it->second.cores.push_back(c);
                }
                it->second.core = cliCore;
            }
        } else {
            for (auto& kv : cfg.systems) {
                for (const auto& c : kv.second.cores)
                    if (c.core == cliCore) { kv.second.core = cliCore; break; }
            }
        }
    }
    if (!cliBg.empty()) {
        // --background <name>: draw this backdrop (backgrounds/<name>.png) on the
        // systems screen and on every system that has no backdrop of its own.
        cfg.defaultBackground = cliBg;
        cfg.systemsBackground = cliBg;
    }
    if (!cliArt.empty()) {
        // --art <kind>: put the requested kind first for every system, keeping the
        // rest of the order as fallback for roms that have no art of that kind.
        std::vector<std::string> order{cliArt};
        for (const auto& k : artKinds())
            if (k.first != cliArt) order.push_back(k.first);
        cfg.defaultArtOrder = order;
        for (auto& kv : cfg.systems) kv.second.artOrder = order;
    }
    parseTheme(baseDir, cfg);
    if (cfg.systems.empty()) {
        fprintf(stderr, "no systems defined in %sconfig.ini\n", baseDir.c_str());
        return 1;
    }

    // knulli's configgen exports the controller mapping for generic SDL ports;
    // use it before SDL opens the pads so the launcher sees the same buttons as
    // the rest of the system.
    applyKnulliControllerConfig();

    // output = fbdev: SDL runs on its dummy video driver (events and pads
    // only) and the frame buffer is the screen. output = auto falls back to
    // that when no SDL video driver can open the display - on KMSDRM without
    // GBM/EGL, for one.
    if (gDisplay.opt.output == "fbdev") SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        if (gDisplay.opt.output != "auto" || !gDisplay.fbAvailable()) {
            std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            return 1;
        }
        std::fprintf(stderr, "display: no SDL video (%s), using %s\n", SDL_GetError(),
                     gDisplay.opt.fbdev.c_str());
        SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
            std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            return 1;
        }
    }
    // On the dummy driver there is no display to open: the frame buffer is it.
    const char* vidNow = SDL_GetCurrentVideoDriver();
    const bool fbOutput = vidNow && std::string(vidNow) == "dummy" && gDisplay.opt.output != "sdl";
    SDL_Renderer* fbRen = nullptr;
    if (fbOutput) {
        fbRen = gDisplay.openFb(cfg.logicalW, cfg.logicalH, !cfg.displayFromConfig);
        if (!fbRen) {
            SDL_Quit();
            return 1;
        }
    }

    // Remote X11 sessions (ssh -X to XQuartz) cannot use the X11 backend's
    // local-display paths: the GL renderer goes through GLX, which XQuartz
    // refuses for indirect connections (BadValue on X_GLXCreateContext), and
    // the software renderer's window framebuffer is GL-backed by default -
    // GLX again, or XShm with SDL_FRAMEBUFFER_ACCELERATION=0, which fails
    // with BadRequest because the shm segment lives on the server side.
    // Xlib's default error handler exits on both, and SDL2 only traps
    // BadAccess. Route X11 through EGL instead: Mesa's EGL does not use the
    // server's GLX, renders with llvmpipe on the CPU and sends frames with
    // plain X calls (the DRI3 warnings at startup are expected). Both hints
    // must be set before SDL_CreateWindow. Handhelds (knulli's SDL2 has no
    // X11 video driver) and macOS (cocoa) do not take this branch; an
    // explicit SDL_RENDER_DRIVER / SDL_VIDEO_X11_FORCE_EGL still wins.
    const char* vid0 = SDL_GetCurrentVideoDriver();
    if (vid0 && std::string(vid0) == "x11") {
        if (!SDL_GetHint(SDL_HINT_VIDEO_X11_FORCE_EGL))
            SDL_SetHint(SDL_HINT_VIDEO_X11_FORCE_EGL, "1");
        if (!SDL_GetHint(SDL_HINT_RENDER_DRIVER))
            SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
    }
    if (getenv("LAUNCHER_DEBUG")) {
        const char* vid = SDL_GetCurrentVideoDriver();
        const char* rd = SDL_GetHint(SDL_HINT_RENDER_DRIVER);
        const char* egl = SDL_GetHint(SDL_HINT_VIDEO_X11_FORCE_EGL);
        std::fprintf(stderr, "render: video=%s renderer-hint=%s egl=%s\n",
                     vid ? vid : "?", rd ? rd : "(default)", egl ? egl : "(default)");
    }

    // No [display] in config.ini: use the panel's own mode so the UI fills the
    // screen instead of being letterboxed.
    // A panel mounted sideways (rotate = 90/270) is laid out turned.
    if (!cfg.displayFromConfig && !fbOutput) {
        SDL_DisplayMode dm;
        if (SDL_GetDisplayMode(0, 0, &dm) == 0 && dm.w > 0 && dm.h > 0) {
            cfg.logicalW = gDisplay.sideways() ? dm.h : dm.w;
            cfg.logicalH = gDisplay.sideways() ? dm.w : dm.h;
        }
    }

    // theme.ini coordinates are authored for its canvas size; stretch them to the
    // logical resolution so the layout fills the panel (and wider panels get more
    // tiles, see autoTileCount / the auto grid rules).
    {
        float sx = (float)cfg.logicalW / cfg.themeLayout.canvasW;
        float sy = (float)cfg.logicalH / cfg.themeLayout.canvasH;
        scaleThemeLayout(cfg.themeLayout, (float)cfg.logicalW, (float)cfg.logicalH);
        for (auto& kv : cfg.systemThemeLayouts) scaleSystemLayout(kv.second, sx, sy);
    }

    // LAUNCHER_DEBUG=1: show how the theme areas landed on this panel, which is
    // what you need when tuning the margins for a device.
    if (getenv("LAUNCHER_DEBUG")) {
        auto dump = [](const char* name, const LayoutRect& r) {
            std::printf("  %-9s x=%d y=%d w=%d h=%d\n", name, (int)r.x, (int)r.y, (int)r.w, (int)r.h);
        };
        std::printf("layout on %dx%d (canvas %.0fx%.0f):\n",
                    cfg.logicalW, cfg.logicalH, cfg.themeLayout.canvasW, cfg.themeLayout.canvasH);
        dump("list", cfg.themeLayout.listArea);
        dump("cover", cfg.themeLayout.coverArea);
        dump("info", cfg.themeLayout.infoArea);
        dump("grid", cfg.themeLayout.gridArea);
        dump("sysgrid", cfg.themeLayout.sysGridArea);
        dump("hlist", cfg.themeLayout.horizontalArea);
    }

    SDL_Window* win = nullptr;
    SDL_Renderer* ren = fbRen;
    if (!fbOutput) {
        int winW = 0, winH = 0;
        gDisplay.windowSize(cfg.logicalW, cfg.logicalH, cfg.windowScale, winW, winH);
        win = SDL_CreateWindow(
            "emulation launcher", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
            winW, winH, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
        if (win) {
            SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
            // Normal creation path: on X11 the hints above make SDL pick the
            // opengles2 renderer over EGL (llvmpipe + plain X presents), which is the
            // only combination that survives a remote/forwarded display; everywhere
            // else the accelerated attempt proceeds as before.
            ren = SDL_CreateRenderer(win, -1,
                                     SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
            if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
            if (!ren) {
                std::fprintf(stderr, "renderer failed: %s\n", SDL_GetError());
                SDL_DestroyWindow(win);
                win = nullptr;
            }
        } else {
            std::fprintf(stderr, "window failed: %s\n", SDL_GetError());
        }
        // The video driver came up but cannot draw (KMSDRM with GBM but no
        // EGL, say): the frame buffer, at the logical size already worked out.
        if (!ren && gDisplay.opt.output == "auto" && gDisplay.fbAvailable()) {
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            SDL_VideoInit("dummy");
            ren = gDisplay.openFb(cfg.logicalW, cfg.logicalH, false);
        }
        if (!ren) {
            gMusic.shutdown();
            SDL_Quit();
            return 1;
        }
        if (win) gDisplay.attach(ren, cfg.logicalW, cfg.logicalH);
    }
    if (getenv("LAUNCHER_DEBUG")) {
        SDL_RendererInfo ri{};
        SDL_GetRendererInfo(ren, &ri);
        std::fprintf(stderr, "render: created renderer=%s%s rotate=%d\n",
                     ri.name ? (const char*)ri.name : "?",
                     gDisplay.fbMode() ? " (frame buffer)" : "", gDisplay.rotation());
    }
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

    GamepadState pad;
    debugInputDevices();
    adoptFirstGamepad(pad, cfg);

    Scene scene;
    AppState appState;
    appState.baseDir = cfg.romsDir;
    appState.backgrounds.setRenderer(ren);
    appState.backgrounds.dir = cfg.backgroundDir;
    appState.covers.setRenderer(ren);
    appState.covers.backgroundsDir = appState.backgrounds.dir;
    appState.covers.romsDir = cfg.romsDir;
    // systemArtDir may list several roots, comma separated; they are tried in
    // order and relative paths are resolved against the app directory.
    {
        std::string remaining = cfg.systemArtDir;
        while (true) {
            size_t comma = remaining.find(',');
            std::string part = trim(remaining.substr(0, comma));
            if (!part.empty()) {
                if (part[0] != '/') part = joinPath(baseDir, part);
                appState.covers.systemArtDirs.push_back(part);
            }
            if (comma == std::string::npos) break;
            remaining = remaining.substr(comma + 1);
        }
    }
    appState.systems = getSystems(cfg.romsDir, cfg.systems);
    if (getenv("LAUNCHER_DEBUG")) {
        std::string joined;
        for (auto& s : appState.systems) {
            if (!joined.empty()) joined += ",";
            joined += s;
        }
        std::fprintf(stderr, "systems: %s\n", joined.c_str());
    }
    loadFavorites(cfg, appState);
    loadResume(cfg, appState);
    // Start where the previous session left off: the system the strip was on, or
    // the rom list it was in when a game was last started.
    int startIdx = appState.systems.empty()
                       ? 0
                       : std::clamp(appState.resumeSysIdx, 0, (int)appState.systems.size() - 1);
    // Start with the first system selected in the center slot of the strip, like
    // the rom horizontal view: the selection stays centered while the strip
    // slides. With wrap enabled the strip is cyclic.
    if (!appState.systems.empty()) {
        appState.idx = startIdx;
        centerSystemsStrip(appState, cfg, startIdx);
    }
    if ((gridStart || cfg.systemsGridStart || appState.resumeSysGrid) && !appState.systems.empty()) {
        appState.systemsGrid = true;
        setSystemsGridPos(appState, cfg, startIdx);
    }
    // --system <name>: headless shortcut into a system's rom view, so one view can
    // be snapshotted without walking the strip first.
    //
    // The same path is what brings the player back after a game. With
    // [launch] exec = 1 RetroArch replaces the launcher process, so exiting an
    // emulator means a fresh launcher instance here, and resume.ini names the
    // system whose rom list it was on. Entering that view directly - instead of
    // injecting a synthetic SELECT two frames in - means the first frame drawn is
    // already the title list rather than a flash of the systems strip.
    int openIdx = -1;
    if (!startSystem.empty()) {
        for (size_t i = 0; i < appState.systems.size(); i++)
            if (ciEq(appState.systems[i], startSystem)) { openIdx = (int)i; break; }
    } else if (appState.resumeInRoms) {
        for (size_t i = 0; i < appState.systems.size(); i++)
            if (ciEq(appState.systems[i], appState.resumeSystem)) { openIdx = (int)i; break; }
        if (openIdx >= 0 && getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "resume: reopening %s\n", appState.resumeSystem.c_str());
    }
    if (openIdx >= 0) enterRomView(appState, cfg, openIdx);

    UI ui;
    ui.init(ren, baseDir);
    appState.menu.loadMenus(baseDir);

    // The menu card is the editable copy of these settings.
    appState.menu.setUiSettings(cfg.titleScale, cfg.chromeScale, cfg.menuScale,
                                cfg.showHints, cfg.statusVisible, cfg.highlightColor,
                                cfg.showDescriptions, cfg.stripLabelsSelectedOnly);
    appState.menu.setSoundSettings(cfg.volume, cfg.volumeMuted);
    appState.menu.setMusicEnabled(cfg.musicEnabled != 0);
    appState.menu.setBrightness(cfg.lcdBrightness);
    appState.view.setScale(cfg.menuScale);
    appState.view.setHighlightColor(cfg.highlightColor);

    bool running = true;
    int frameCount = 0;
    int lastResumeFrame = 0;
    int navSent = 0, navSentV = 0, togglesSent = 0, pagesSent = 0;
    Uint64 tPrev = SDL_GetPerformanceCounter();
    const double freq = (double)SDL_GetPerformanceFrequency();
    const Uint64 loopStart = tPrev;   // --script "1.5:key" counts seconds from here
    double lastInject = -1e9;         // when the last scripted press fired
    static const double kInjectGap = 0.5;
    if (liveKeys)
        fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL, 0) | O_NONBLOCK);
    AppState::Mode prevMode = appState.mode;

    // ---------------------------------------------------------- control API
    // A small HTTP server (src/api.h) that exposes everything the UI can do,
    // so tests and extensions can drive the launcher from scripts: state
    // dumps, navigation, input injection, launching, sound, screenshots.
    // The server is polled once per frame below; requests run here, on the
    // main thread, with direct access to app state - at most one frame of
    // latency. While a game runs (launchGame blocks) the API is unreachable
    // by design: the launcher is not in charge then.
    api::Server apiServer;
    auto apiHandler = [&](const api::Request& req) -> api::Response {
        const Uint64 apiT0 = SDL_GetPerformanceCounter();
        api::Response res;
        const std::string& p = req.path;
        const bool isGet = (req.method == "GET" || req.method == "HEAD");
        const bool isPost = (req.method == "POST");
        auto logDone = [&]() {
            if (getenv("LAUNCHER_DEBUG")) {
                double ms = (double)(SDL_GetPerformanceCounter() - apiT0) / freq * 1000.0;
                std::fprintf(stderr, "api: %s %s -> %d (%.1f ms)\n",
                             req.method.c_str(), req.path.c_str(), res.status, ms);
            }
        };
        auto fail = [&](int code, const std::string& msg) {
            res.status = code;
            res.body = "{\"error\":\"" + jsonEscape(msg) + "\"}";
            logDone();
        };
        auto b2s = [](bool v) { return std::string(v ? "true" : "false"); };
        auto f2 = [](float v) {
            char b[16];
            std::snprintf(b, sizeof(b), "%.2f", v);
            return std::string(b);
        };
        auto jsonArr = [](const std::vector<std::string>& v) {
            std::string s = "[";
            for (size_t i = 0; i < v.size(); ++i) {
                if (i) s += ",";
                s += "\"" + jsonEscape(v[i]) + "\"";
            }
            s += "]";
            return s;
        };

        if (p == "/api/ping" && isGet) {
            double up = (double)(SDL_GetPerformanceCounter() - loopStart) / freq;
            res.body = "{\"ok\":true,\"version\":\"launcher2\""
                       ",\"frame\":" + std::to_string(frameCount)
                       + ",\"uptime\":" + f2((float)up) + "}";
        } else if (p == "/api/status" && isGet) {
            const SystemStatus& stat = appState.status;
            const Wifi& w = appState.menu.wifiState();
            const Bluetooth& bt = appState.menu.btState();
            int btConnected = 0;
            for (const auto& d : bt.devices())
                if (d.connected) ++btConnected;
            const int romCount = (int)appState.roms.size();
            const int idx = appState.idx;
            const std::string curRom =
                (idx >= 0 && idx < romCount) ? appState.roms[idx] : std::string();
            const std::string curSys =
                (appState.mode == AppState::Mode::RomList)
                    ? appState.curSystem
                    : ((appState.sysIdx >= 0 && appState.sysIdx < (int)appState.systems.size())
                           ? appState.systems[appState.sysIdx]
                           : std::string());
            double up = (double)(SDL_GetPerformanceCounter() - loopStart) / freq;
            res.body =
                "{\"ok\":true"
                ",\"frame\":" + std::to_string(frameCount)
                + ",\"uptime\":" + f2((float)up)
                + ",\"device\":\"" + jsonEscape(deviceModel()) + "\""
                + ",\"display\":{\"width\":" + std::to_string(cfg.logicalW)
                + ",\"height\":" + std::to_string(cfg.logicalH) + "}"
                + ",\"scales\":{\"title\":" + f2(cfg.titleScale)
                + ",\"chrome\":" + f2(cfg.chromeScale)
                + ",\"menu\":" + f2(cfg.menuScale) + "}"
                + ",\"mode\":\"" + (appState.mode == AppState::Mode::Systems ? "systems" : "romlist") + "\""
                + ",\"system\":\"" + jsonEscape(curSys) + "\""
                + ",\"systemIndex\":" + std::to_string(appState.sysIdx)
                + ",\"systemCount\":" + std::to_string((int)appState.systems.size())
                + ",\"romCount\":" + std::to_string(romCount)
                + ",\"romIndex\":" + std::to_string(idx)
                + ",\"rom\":\"" + jsonEscape(curRom) + "\""
                + ",\"view\":{\"grid\":" + b2s(appState.gridView)
                + ",\"coverflow\":" + b2s(appState.coverFlowView)
                + ",\"horizontal\":" + b2s(appState.horizontalView)
                + ",\"systemsGrid\":" + b2s(appState.systemsGrid) + "}"
                + ",\"menu\":{\"visible\":" + b2s(appState.menu.isVisible())
                + ",\"open\":" + b2s(appState.menu.isOpen())
                + ",\"submenu\":" + b2s(appState.menu.submenuOpen())
                + ",\"selection\":" + std::to_string(appState.menu.getSelection()) + "}"
                + ",\"audio\":{\"volume\":" + std::to_string(cfg.volume)
                + ",\"muted\":" + b2s(cfg.volumeMuted != 0)
                + ",\"brightness\":" + std::to_string(cfg.lcdBrightness)
                + ",\"musicEnabled\":" + std::to_string(cfg.musicEnabled)
                + ",\"musicPlaying\":" + b2s(gMusic.playing())
                + ",\"musicTracks\":" + std::to_string(gMusic.trackCount()) + "}"
                + ",\"status\":{\"wifi\":" + b2s(stat.wifi)
                + ",\"wifiInterface\":\"" + jsonEscape(stat.wifiName) + "\""
                + ",\"wifiConnected\":" + b2s(w.connected())
                + ",\"connectedSsid\":\"" + jsonEscape(w.connectedSsid()) + "\""
                + ",\"configuredSsid\":\"" + jsonEscape(w.configuredSsid()) + "\""
                + ",\"bt\":" + std::to_string(stat.bt)
                + ",\"btEnabled\":" + b2s(bt.enabled())
                + ",\"btDevices\":" + std::to_string((int)bt.devices().size())
                + ",\"btConnected\":" + std::to_string(btConnected)
                + ",\"battery\":" + std::to_string(stat.battery)
                + ",\"charging\":" + b2s(stat.charging)
                + ",\"clock\":\"" + jsonEscape(stat.clock) + "\"}"
                + ",\"favorites\":" + std::to_string((int)appState.favs.size())
                + ",\"api\":{\"port\":" + std::to_string(apiServer.port())
                + ",\"bind\":\"" + jsonEscape(apiServer.bind()) + "\"}"
                + "}";
        } else if (p == "/api/systems" && isGet) {
            res.body = "{\"systems\":" + jsonArr(appState.systems) + "}";
        } else if (p == "/api/roms" && isGet) {
            std::string sys = req.qp("system");
            int offset = std::max(0, (int)std::strtol(req.qp("offset", "0").c_str(), nullptr, 10));
            int limit = (int)std::strtol(req.qp("limit", "500").c_str(), nullptr, 10);
            if (limit <= 0) limit = 500;
            limit = std::min(limit, 2000);
            std::vector<std::string> list;
            int selected = -1;
            if (sys.empty()) {
                if (appState.mode != AppState::Mode::RomList) {
                    fail(409, "no system open; pass ?system=<name> (see GET /api/systems)");
                    return res;
                }
                sys = appState.curSystem;
                list = appState.roms;
                selected = appState.idx;
            } else {
                auto sit = std::find(appState.systems.begin(), appState.systems.end(), sys);
                if (sit == appState.systems.end()) {
                    fail(404, "unknown system: " + sys + " (see GET /api/systems)");
                    return res;
                }
                if (sys == appState.curSystem && appState.mode == AppState::Mode::RomList) {
                    list = appState.roms;
                    selected = appState.idx;
                } else {
                    // Not the open system: scan its folder the same way the
                    // systems list does (no selection to report).
                    list = getRoms(joinPath(cfg.romsDir, sys), cfg.systems.at(sys));
                }
            }
            const int total = (int)list.size();
            std::vector<std::string> page;
            for (int i = offset; i < total && (int)page.size() < limit; ++i)
                page.push_back(list[i]);
            res.body = "{\"system\":\"" + jsonEscape(sys) + "\""
                       + ",\"count\":" + std::to_string(total)
                       + ",\"offset\":" + std::to_string(offset)
                       + ",\"selected\":" + std::to_string(selected)
                       + ",\"roms\":" + jsonArr(page) + "}";
        } else if (p == "/api/input" && isPost) {
            // One key press, exactly like a --script injection: the key joins
            // the inject list and fires on the next frame (hold_frames keeps a
            // direction held for N frames, for tap-vs-hold behaviour).
            std::string key = lower(req.jsonStr("key", ""));
            if (key == "a" || key == "select") key = "sel";
            else if (key == "b") key = "back";
            else if (key == "start") key = "menu";
            static const char* kApiKeys[] = {
                "up", "down", "left", "right", "sel", "back", "menu", "view",
                "x", "y", "pageup", "pagedown", "volu", "voldown", "briup",
                "bridown", "fav"};
            bool known = false;
            for (const char* k : kApiKeys)
                if (key == k) { known = true; break; }
            if (!known) {
                fail(400, "unknown key; use one of: up down left right sel(a) "
                          "back(b) menu(start) view x y pageup pagedown volu "
                          "voldown briup bridown fav");
                return res;
            }
            int hold = std::clamp(req.jsonInt("hold_frames", 0), 0, 600);
            Inject inj;
            inj.frame = frameCount + 1;   // fires on the next frame
            inj.frames = hold > 0 ? hold : 1;
            inj.key = key;
            injects.push_back(inj);
            res.body = "{\"ok\":true,\"key\":\"" + key + "\""
                       ",\"fireFrame\":" + std::to_string(inj.frame)
                       + ",\"frames\":" + std::to_string(inj.frames) + "}";
        } else if (p == "/api/launch" && isPost) {
            // Start a game through the exact path the UI takes on A over a
            // rom: pick the system and title, raise playRequested; the launch
            // panel draws for one frame and launchGame() then blocks until
            // the emulator exits (the API is unreachable while it does).
            std::string sys = req.jsonStr("system", "");
            std::string rom = req.jsonStr("rom", "");
            std::string idxRaw;
            const bool hasIndex = req.jsonFind("index", idxRaw);
            const int wantIdx = hasIndex ? (int)std::strtol(idxRaw.c_str(), nullptr, 10) : -1;

            if (!sys.empty() &&
                (appState.mode != AppState::Mode::RomList || sys != appState.curSystem)) {
                auto sit = std::find(appState.systems.begin(), appState.systems.end(), sys);
                if (sit == appState.systems.end()) {
                    fail(404, "unknown system: " + sys + " (see GET /api/systems)");
                    return res;
                }
                enterRomView(appState, cfg, (int)(sit - appState.systems.begin()));
            }
            if (appState.mode != AppState::Mode::RomList) {
                fail(409, "no system open; pass {\"system\":...}");
                return res;
            }
            if (appState.roms.empty()) {
                fail(409, "system \"" + appState.curSystem + "\" has no roms");
                return res;
            }
            if (hasIndex) {
                if (wantIdx < 0 || wantIdx >= (int)appState.roms.size()) {
                    fail(400, "index out of range (0.." +
                                  std::to_string((int)appState.roms.size() - 1) + ")");
                    return res;
                }
                appState.idx = wantIdx;
            } else if (!rom.empty()) {
                int found = -1;
                for (int i = 0; i < (int)appState.roms.size(); ++i)
                    if (appState.roms[i] == rom) { found = i; break; }
                if (found < 0)
                    for (int i = 0; i < (int)appState.roms.size(); ++i)
                        if (ciEq(appState.roms[i], rom)) { found = i; break; }
                if (found < 0) {
                    const bool hidden = std::find(appState.allRoms.begin(),
                                                  appState.allRoms.end(), rom) !=
                                        appState.allRoms.end();
                    fail(hidden ? 409 : 404,
                         hidden ? "rom is hidden by the active filter (favorites?)"
                                : "rom not found in " + appState.curSystem);
                    return res;
                }
                appState.idx = found;
            } else if (!sys.empty()) {
                // System only, no title: the system was opened above; leave
                // the selection where it is instead of launching anything.
                res.body = "{\"ok\":true,\"opened\":\"" + jsonEscape(appState.curSystem) + "\"}";
                logDone();
                return res;
            } else {
                fail(400, "need \"rom\" or \"index\" (or just \"system\" to open one)");
                return res;
            }
            appState.playRequested = true;
            res.body = "{\"ok\":true,\"launching\":\""
                       + jsonEscape(appState.curSystem + "/" + appState.roms[appState.idx]) + "\"}";
        } else if (p == "/api/screenshot" && isGet) {
            // The same readback the --snapshot path uses, done here on the
            // main thread: the frame last presented (this frame has not drawn
            // yet). PNG bytes go out as image/png.
            SDL_RenderFlush(ren);
            SDL_Delay(30);
            int ow = 0, oh = 0;
            SDL_GetRendererOutputSize(ren, &ow, &oh);
            SDL_Surface* surf =
                SDL_CreateRGBSurfaceWithFormat(0, ow, oh, 32, SDL_PIXELFORMAT_RGBA32);
            if (!surf) {
                fail(500, std::string("surface: ") + SDL_GetError());
                return res;
            }
            SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_RGBA32, surf->pixels, surf->pitch);
            const std::string tmp =
                "/tmp/launcher-api-" + std::to_string((long)getpid()) + ".png";
            const bool saved = IMG_SavePNG(surf, tmp.c_str()) == 0;
            const std::string err = saved ? std::string() : SDL_GetError();
            SDL_FreeSurface(surf);
            if (!saved) {
                fail(500, "png: " + err);
                return res;
            }
            std::ifstream f(tmp, std::ios::binary);
            std::string png((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            std::remove(tmp.c_str());
            if (png.empty()) {
                fail(500, "png encode failed");
                return res;
            }
            res.contentType = "image/png";
            res.body = std::move(png);
        } else if (p == "/api/volume" && isPost) {
            // Same path as the d-pad shortcut: apply, then refresh the menu
            // card so the SOUND row shows what was set.
            const int level = req.jsonInt("level", cfg.volume);
            const bool mute = req.jsonBool("mute", cfg.volumeMuted != 0);
            setVolume(cfg, level, mute);
            appState.menu.setSoundSettings(cfg.volume, cfg.volumeMuted);
            res.body = "{\"ok\":true,\"volume\":" + std::to_string(cfg.volume)
                       + ",\"muted\":" + b2s(cfg.volumeMuted != 0) + "}";
        } else if (p == "/api/brightness" && isPost) {
            setBrightness(cfg, req.jsonInt("level", cfg.lcdBrightness));
            res.body = "{\"ok\":true,\"brightness\":" + std::to_string(cfg.lcdBrightness) + "}";
        } else if (p == "/api/music" && isPost) {
            // The MUSIC row of the SOUND card, from a script: the player
            // follows cfg and volume.ini remembers the choice.
            const bool on = req.jsonBool("on", cfg.musicEnabled == 0);
            setMusicEnabled(cfg, on);
            appState.menu.setMusicEnabled(on);
            res.body = "{\"ok\":true,\"musicEnabled\":" + std::to_string(cfg.musicEnabled) + "}";
        } else if (p == "/api/rescan" && isPost) {
            rescanRomFolders(appState, cfg);
            res.body = "{\"ok\":true,\"systems\":" + std::to_string((int)appState.systems.size()) + "}";
        } else if (p == "/api/menu" && (isGet || isPost)) {
            if (isPost) {
                const std::string action = lower(req.jsonStr("action", ""));
                if (action == "open") appState.menu.open();
                else if (action == "close") appState.menu.close();
                else if (action == "toggle") appState.menu.toggle();
                else if (action == "up") appState.menu.handleInput(0);
                else if (action == "down") appState.menu.handleInput(1);
                else if (action == "select") appState.menu.handleInput(2);
                else if (action == "left") appState.menu.handleInput(3);
                else if (action == "right") appState.menu.handleInput(4);
                else if (action == "back") appState.menu.back();
                else {
                    fail(400, "unknown action; use open close toggle up down "
                              "left right select back");
                    return res;
                }
            }
            res.body = "{\"visible\":" + b2s(appState.menu.isVisible())
                       + ",\"open\":" + b2s(appState.menu.isOpen())
                       + ",\"submenu\":" + b2s(appState.menu.submenuOpen())
                       + ",\"selection\":" + std::to_string(appState.menu.getSelection()) + "}";
        } else if (p == "/api/config" && isGet) {
            res.body = "{\"romsDir\":\"" + jsonEscape(cfg.romsDir) + "\""
                       + ",\"display\":{\"width\":" + std::to_string(cfg.logicalW)
                       + ",\"height\":" + std::to_string(cfg.logicalH) + "}"
                       + ",\"scales\":{\"title\":" + f2(cfg.titleScale)
                       + ",\"chrome\":" + f2(cfg.chromeScale)
                       + ",\"menu\":" + f2(cfg.menuScale) + "}"
                       + ",\"volume\":" + std::to_string(cfg.volume)
                       + ",\"volumeMuted\":" + b2s(cfg.volumeMuted != 0)
                       + ",\"brightness\":" + std::to_string(cfg.lcdBrightness)
                       + ",\"musicEnabled\":" + std::to_string(cfg.musicEnabled)
                       + ",\"coresDir\":\"" + jsonEscape(cfg.coresDir) + "\""
                       + ",\"launchCommand\":\"" + jsonEscape(cfg.launch.command) + "\""
                       + ",\"api\":{\"port\":" + std::to_string(apiServer.port())
                       + ",\"bind\":\"" + jsonEscape(apiServer.bind()) + "\"}"
                       + "}";
        } else if (p == "/api/quit" && isPost) {
            // The response is flushed by the server before the loop winds
            // down, so the caller sees the goodbye, not a dead connection.
            running = false;
            res.body = "{\"ok\":true,\"message\":\"shutting down\"}";
        } else {
            // Wrong method on a known endpoint, or nothing at all: say which.
            static const struct { const char* path; const char* method; } kEndpoints[] = {
                {"/api/ping", "GET"}, {"/api/status", "GET"}, {"/api/systems", "GET"},
                {"/api/roms", "GET"}, {"/api/input", "POST"}, {"/api/launch", "POST"},
                {"/api/screenshot", "GET"}, {"/api/volume", "POST"},
                {"/api/brightness", "POST"}, {"/api/music", "POST"},
                {"/api/rescan", "POST"}, {"/api/menu", "GET or POST"},
                {"/api/config", "GET"}, {"/api/quit", "POST"},
            };
            for (const auto& e : kEndpoints) {
                if (p == e.path) {
                    fail(405, std::string(e.method) + " expected for " + p);
                    return res;
                }
            }
            if (startsWith(p, "/api/")) {
                std::string msg = "unknown endpoint: " + p + "; available:";
                for (const auto& e : kEndpoints) msg += std::string(" ") + e.path;
                fail(404, msg);
            } else {
                fail(404, "not found; the control API lives under /api/ - GET /api/ping");
            }
            return res;
        }
        logDone();
        return res;
    };
    if (cfg.apiEnabled) {
        if (apiServer.start(cfg.apiBind, cfg.apiPort))
            std::fprintf(stderr, "api: listening on http://%s:%d/api/\n",
                         apiServer.bind().c_str(), apiServer.port());
        else
            std::fprintf(stderr, "api: cannot bind %s:%d (%s) - continuing without the control API\n",
                         cfg.apiBind.c_str(), cfg.apiPort, std::strerror(errno));
    }
    // Video preview state: the focus key (system/rom) the settle timer runs
    // on, when the clip may start, and the titles whose clip is missing or
    // broken this focus (no clip is retried until the focus moves on).
    std::string vidFocusKey;
    Uint64 vidSettleAt = 0;
    std::vector<std::string> vidFailed;

    while (running) {
        Uint64 tNow = SDL_GetPerformanceCounter();
        // Use the real frame time, clamped only to protect the easing math after
        // a stall. The old 1/30 cap made animations run slower than wall-clock
        // time on handhelds rendering at 20-30 fps.
        double dt = std::min(1.0 / 15.0, std::max(1e-4, (double)(tNow - tPrev) / freq));
        tPrev = tNow;
        ++frameCount;
        const double elapsed = (double)(tNow - loopStart) / freq;  // seconds of loop time

        SDL_Event e;
        InputFrame keyIn;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT:
                running = false;
                break;
            case SDL_KEYDOWN:
                // The menu is driven by the same input frame as the rest of the UI
                // (keyboard or controller), so keys are only collected here.
                if (e.key.keysym.sym == SDLK_m) appState.menu.toggle();
                else if (e.key.keysym.sym == SDLK_ESCAPE && !appState.menu.isVisible()) running = false;
                else processKeydown(e.key.keysym.sym, keyIn, dt);
                break;
            case SDL_KEYUP: {
                if (appState.menu.isVisible()) break;
                SDL_Keycode sym = e.key.keysym.sym;
                int selIdx = (int)RepeatBtn::Select;
                int backIdx = (int)RepeatBtn::Back;
                int homeIdx = (int)RepeatBtn::Home;
                int endIdx = (int)RepeatBtn::End;
                bool isSelect = (sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_SPACE || sym == SDLK_z);
                bool isBack = (sym == SDLK_ESCAPE || sym == SDLK_BACKSPACE || sym == SDLK_x);
                bool isHome = (sym == SDLK_HOME);
                bool isEnd = (sym == SDLK_END);
                bool isGridToggle = (sym == SDLK_g);
                bool isViewKey = (sym == SDLK_v);
                bool isFavKey = (sym == SDLK_f);
                if (isSelect) { btnHeld[selIdx] = false; btnHoldTime[selIdx] = 0; }
                if (isBack) { btnHeld[backIdx] = false; btnHoldTime[backIdx] = 0; }
                if (isHome) { btnHeld[homeIdx] = false; btnHoldTime[homeIdx] = 0; }
                if (isEnd) { btnHeld[endIdx] = false; btnHoldTime[endIdx] = 0; }
                if (isGridToggle) { gridGPressed = false; gridGHoldTime = 0; }
                if (isViewKey) { viewVPressed = false; viewVHoldTime = 0; }
                if (isFavKey) { favPressed = false; favHoldTime = 0; }
                break;
            }
            case SDL_CONTROLLERDEVICEADDED:
                pad.close();
                adoptGamepad(pad, e.cdevice.which, cfg);
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                pad.close();
                break;
            default:
                break;
            }
        }

        if (pad.pad) SDL_GameControllerUpdate();
        InputFrame kb = readKeyboard(dt);
        kb.select = kb.select || keyIn.select;
        kb.back = kb.back || keyIn.back;
        kb.home = kb.home || keyIn.home;
        kb.end_ = kb.end_ || keyIn.end_;
        kb.gridToggle = kb.gridToggle || keyIn.gridToggle;
        kb.fav = kb.fav || keyIn.fav;
        // --script "F:key:N" holds a pad key for N frames. That is the only way to
        // exercise the tap-vs-hold behaviour of Select without a hand on the pad.
        SyntheticPad synth;
        for (const auto& inj : injects) {
            // The synthetic-pad loop is for real holds ("T:key:N", "F:key:N"). A
            // time-based press without an explicit hold is a tap: the direct
            // injection loop below fires it for exactly one frame, and letting
            // this loop fire it too would move the selection twice per press.
            bool on = (inj.at >= 0.0)
                        ? (inj.holdExplicit && elapsed >= inj.at && elapsed < inj.at + inj.hold)
                        : (frameCount >= inj.frame && frameCount < inj.frame + inj.frames);
            if (!on) continue;
            if (inj.key == "sel") synth.select = true;
            else if (inj.key == "up") synth.up = true;
            else if (inj.key == "down") synth.down = true;
            else if (inj.key == "left") synth.left = true;
            else if (inj.key == "right") synth.right = true;
            else if (inj.key == "d") synth.d = true;
        }
        InputFrame in = combine(kb, readGamepad(pad, dt, synth));
        if (appState.resumeGrace > 0.0) {
            // Just back from an emulator: a button still held from the game is not
            // a launcher command.
            appState.resumeGrace -= dt;
            in = InputFrame();
        }
        // Synthetic navigation for headless snapshot checks: inject one
        // press every 15 frames, up to --autonav N times (negative N = left).
        if (autoNav != 0 && navSent < std::abs(autoNav) && frameCount % 15 == 5) {
            in.dx = autoNav > 0 ? 1.0f : -1.0f;
            ++navSent;
        }
        if (autoNavV != 0 && navSentV < std::abs(autoNavV) && frameCount % 15 == 5) {
            in.dy = autoNavV > 0 ? 1.0f : -1.0f;
            ++navSentV;
        }
        if (gridToggles != 0 && togglesSent < std::abs(gridToggles) && frameCount % 15 == 5) {
            in.gridToggle = true;
            ++togglesSent;
        }
        if (autoPage != 0 && pagesSent < std::abs(autoPage) && frameCount % 15 == 5) {
            if (autoPage > 0) in.pageRight = true;
            else in.pageLeft = true;
            ++pagesSent;
        }
        // --select-frame N: open the selected system's rom list at frame N.
        if (selectFrame != 0 && frameCount == selectFrame) {
            in.select = true;
        }
        // --menu-frame N: inject a Start press at frame N (headless menu checks).
        for (int mf : menuFrames) {
            if (frameCount == mf) in.menu = true;
        }
        // --view-frame N: inject a Select press (opens/closes the View panel).
        for (int vf : viewFrames) {
            if (frameCount == vf) in.viewMenu = true;
        }
        // --live-keys: one key per line on stdin ("down", "sel:0.12"). The press
        // is queued as soon as it arrives, so a driving script can take a
        // snapshot after each key instead of guessing when a fixed schedule lands.
        if (liveKeys) {
            char line[64];
            ssize_t n = read(STDIN_FILENO, line, sizeof(line) - 1);
            if (n > 0) {
                line[n] = '\0';
                std::string s = trim(std::string(line));
                size_t c = s.find(':');
                Inject inj;
                inj.at = elapsed;
                if (c != std::string::npos) {
                    inj.key = trim(s.substr(0, c));
                    double h = std::atof(s.substr(c + 1).c_str());
                    inj.hold = (h > 0.0) ? h : 0.03;
                    inj.holdExplicit = h > 0.0;
                } else {
                    inj.key = s;
                    inj.hold = 0.03;
                }
                if (!inj.key.empty()) injects.push_back(inj);
            }
        }
        // --script "F:key" or "T:key" (T = seconds): inject a press. A frame is
        // ~16 ms here, so without the gap a slow frame (cover art, a wedged card)
        // would make several due presses land in one frame and the sequence would
        // collapse into a burst.
        for (auto& inj : injects) {
            bool on;
            if (inj.at >= 0.0) {
                if (inj.fired || elapsed < inj.at) continue;
                if (elapsed < lastInject + kInjectGap) continue;
                lastInject = elapsed;
                inj.fired = true;
                on = true;
            } else {
                on = (frameCount == inj.frame);
            }
            if (!on) continue;
            if (getenv("LAUNCHER_DEBUG"))
                std::fprintf(stderr, "script: %s at %.2f s (frame %d)\n",
                             inj.key.c_str(), elapsed, frameCount);
            if (inj.key == "menu") in.menu = true;
            else if (inj.key == "view") in.viewMenu = true;
            else if (inj.key == "select" || inj.key == "sel") in.select = true;
            else if (inj.key == "back") in.back = true;
            else if (inj.key == "x") in.gridToggle = true;
            else if (inj.key == "y") in.end_ = true;
            // A "sel" hold in the same script makes Select the level modifier, so
            // the scripted d-pad presses behave like a real pad: they adjust the
            // level instead of moving the selection.
            else if (inj.key == "up" && !synth.select) in.dy = -1.0f;
            else if (inj.key == "down" && !synth.select) in.dy = 1.0f;
            else if (inj.key == "left" && !synth.select) in.dx = -1.0f;
            else if (inj.key == "right" && !synth.select) in.dx = 1.0f;
            else if (inj.key == "pageup") in.pageLeft = true;
            else if (inj.key == "pagedown") in.pageRight = true;
            else if (inj.key == "volu") in.volUp = true;
            else if (inj.key == "voldown") in.volDown = true;
            else if (inj.key == "briup") in.briUp = true;
            else if (inj.key == "bridown") in.briDown = true;
            else if (inj.key == "fav") in.fav = true;
        }
        // Control API: one non-blocking pass per frame. Commands run here, on
        // the main thread, with direct access to the app state; /api/input
        // keys join the inject list above and fire from the next frame on.
        if (apiServer.running()) apiServer.poll(apiHandler);

        // Video previews: settle-triggered playback of the focused card's
        // clip - cover flow only, one video at a time. A focus change (or the
        // fan being hidden) restarts the settle timer; once it elapses the
        // clip starts, and a title whose clip is missing or broken is left
        // alone until the focus moves on. The pump thread does the decoding;
        // this loop only decides when a clip may run.
        {
            const bool flowVisible =
                cfg.videoEnabled && appState.mode == AppState::Mode::RomList &&
                appState.coverFlowView && !appState.roms.empty() &&
                !appState.menu.isVisible();
            std::string focusKey;
            if (flowVisible) {
                const std::string curRom =
                    appState.roms[std::clamp(appState.idx, 0, (int)appState.roms.size() - 1)];
                focusKey = appState.curSystem + "/" + curRom;
            }
            if (!flowVisible) {
                gVideo.stop();
                vidFocusKey.clear();
            } else if (focusKey != vidFocusKey) {
                vidFocusKey = focusKey;
                vidFailed.clear();
                vidSettleAt = SDL_GetPerformanceCounter() +
                              (Uint64)((float)cfg.videoDelayMs * (float)freq / 1000.0f);
                gVideo.stop();
            } else if (!gVideo.playing()) {
                const bool tried =
                    std::find(vidFailed.begin(), vidFailed.end(), focusKey) != vidFailed.end();
                if (gVideo.dead()) {
                    // The clip died on its own (broken file, unsupported
                    // codec, no ffmpeg binary): give up on it for this focus.
                    if (!tried) vidFailed.push_back(focusKey);
                    gVideo.stop();
                } else if (!tried && appState.curSysConfig &&
                           SDL_GetPerformanceCounter() >= vidSettleAt) {
                    const std::string curRom = focusKey.substr(focusKey.find('/') + 1);
                    const std::string clip =
                        findVideoClip(cfg.romsDir, *appState.curSysConfig, curRom);
                    if (clip.empty()) {
                        vidFailed.push_back(focusKey);
                    } else {
                        const CoverFlowGeom g =
                            coverFlowGeom(cfg, appState.curSysConfig, viewSettings(appState));
                        if (!gVideo.begin(clip, curRom, ren, g.maxW, g.maxH, cfg.videoThreads))
                            vidFailed.push_back(focusKey);
                    }
                }
            }
        }
        gVideo.tick(ren);
        // select + d-pad up/down is the global volume shortcut, and select + d-pad
        // left/right the backlight shortcut. Both are handled before the menu and
        // the view panel so they work from every screen, and readGamepad already
        // swallowed the d-pad press for this frame.
        if (in.volUp || in.volDown) {
            int v = clampi(cfg.volume + (in.volUp ? 5 : -5), 0, 100);
            if (v != cfg.volume || cfg.volumeMuted) {
                setVolume(cfg, v, false);
                appState.menu.setSoundSettings(cfg.volume, cfg.volumeMuted);
            }
            // Refresh the card on every press, even at 0 % or 100 % where the
            // mixer cannot move: otherwise the card would blink while the key is
            // still being held at the end of the range.
            showLevelPanel(appState, cfg, 1, cfg.volume, cfg.volumeMuted);
        }
        if (in.briUp || in.briDown) {
            int b = clampi(cfg.lcdBrightness + (in.briUp ? 5 : -5), kBrightnessFloor, 100);
            if (b != cfg.lcdBrightness) {
                setBrightness(cfg, b);
                appState.menu.setBrightness(cfg.lcdBrightness);
            }
            showLevelPanel(appState, cfg, 2, cfg.lcdBrightness, false);
        }
        // SELECT + D marks the highlighted title as a favourite. It is handled
        // ahead of the panels so the marker can be set while the View panel is
        // open, and the SHOW row updates under the player's fingers.
        if (in.fav) {
            if (appState.mode == AppState::Mode::RomList && !appState.roms.empty()) {
                toggleFavorite(cfg, appState);
                if (appState.view.isVisible())
                    appState.view.refresh(effectiveViewSettings(cfg, appState, ui));
            }
            in.fav = false;
        }
        // Menu: Start (or m) toggles it. The d-pad navigates, A opens a sub-menu
        // or changes a field, < / > adjust values, B steps back (card first, then
        // the menu).
        if (in.menu) {
            appState.view.close();      // only one panel at a time
            appState.menu.toggle();
            if (getenv("LAUNCHER_DEBUG"))
                std::fprintf(stderr, "menu %s\n", appState.menu.isVisible() ? "open" : "close");
        }
        if (appState.menu.isVisible()) {
            if (in.back) {
                appState.menu.back();
            } else if (in.dy < -0.5f) {
                appState.menu.handleInput(0);
            } else if (in.dy > 0.5f) {
                appState.menu.handleInput(1);
            } else if (in.select) {
                appState.menu.handleInput(2);
            } else if (in.dx < -0.5f) {
                appState.menu.handleInput(3);
            } else if (in.dx > 0.5f) {
                appState.menu.handleInput(4);
            } else if (in.gridToggle) {
                appState.menu.handleInput(5);   // X: keyboard SHIFT
            } else if (in.end_) {
                appState.menu.handleInput(6);   // Y: keyboard delete
            }
            if (appState.menu.quitRequested()) running = false;
            // GAME -> RESCAN ROMS: re-read the rom folders (content added over
            // wifi/adb shows up without a restart).
            if (appState.menu.consumeRescan()) rescanRomFolders(appState, cfg);
            in = InputFrame();  // the menu consumed this frame's input
        }
        // The USER INTERFACE card holds the real values, so copy them back before
        // anything is drawn: the scales affect the frame being built right now.
        if (cfg.titleScale != appState.menu.uiTitleScale()) cfg.titleScale = appState.menu.uiTitleScale();
        if (cfg.chromeScale != appState.menu.uiChromeScale()) cfg.chromeScale = appState.menu.uiChromeScale();
        if (cfg.menuScale != appState.menu.uiMenuScale()) {
            cfg.menuScale = appState.menu.uiMenuScale();
            appState.view.setScale(cfg.menuScale);
        }
        if (cfg.showHints != appState.menu.uiHintsOn()) cfg.showHints = appState.menu.uiHintsOn();
        if (cfg.statusVisible != appState.menu.uiStatusOn()) cfg.statusVisible = appState.menu.uiStatusOn();
        if (cfg.showDescriptions != appState.menu.uiDescriptionsOn())
            cfg.showDescriptions = appState.menu.uiDescriptionsOn();
        if (cfg.stripLabelsSelectedOnly != appState.menu.uiStripLabelsSelected())
            cfg.stripLabelsSelectedOnly = appState.menu.uiStripLabelsSelected();
        if (cfg.highlightColor != appState.menu.uiHighlightColor())
            cfg.highlightColor = appState.menu.uiHighlightColor();
        if (cfg.volume != appState.menu.soundVolume() || cfg.volumeMuted != appState.menu.soundMuted()) {
            setVolume(cfg, appState.menu.soundVolume(), appState.menu.soundMuted());
            showLevelPanel(appState, cfg, 1, cfg.volume, cfg.volumeMuted);
        }
        // The MUSIC row of the SOUND card toggles the background music; the
        // player follows cfg, and volume.ini remembers the choice.
        if (cfg.musicEnabled != (appState.menu.musicEnabled() ? 1 : 0))
            setMusicEnabled(cfg, appState.menu.musicEnabled());
        // Background music: start the first track, and the next one when the
        // current track has ended.
        gMusic.update();
        pollMusicGate(dt);
        // Follow the hardware volume/brightness keys: adopt sink and backlight
        // levels that moved outside the launcher into the menu.
        updateLevelSync(dt, cfg, appState);
        // The Brightness card holds the live backlight level; setBrightness clamps it
        // to the range the panel tolerates, so put the card back in step with what
        // the panel actually got.
        if (cfg.lcdBrightness != appState.menu.brightnessValue()) {
            setBrightness(cfg, appState.menu.brightnessValue());
            appState.menu.setBrightness(cfg.lcdBrightness);
            showLevelPanel(appState, cfg, 2, cfg.lcdBrightness, false);
        }
        // Reap the brightness tool's jobs: a set is followed by a get, so the
        // card settles on the level the panel really took.
        refreshBrightnessJob(cfg, appState.menu);
        refreshVolumeJob();
        appState.view.setHighlightColor(cfg.highlightColor);
        // View panel (Select): the d-pad walks the rows, A changes the view type,
        // < / > change the number of elements, B closes it. Every change is applied
        // immediately, so the tiles behind the panel resize while it is open.
        if (in.viewMenu) {
            ViewMenu::Screen scr = appState.mode == AppState::Mode::Systems
                                       ? ViewMenu::Screen::Systems
                                       : ViewMenu::Screen::Roms;
            appState.view.toggle(effectiveViewSettings(cfg, appState, ui), scr);
            if (getenv("LAUNCHER_DEBUG"))
                std::fprintf(stderr, "view panel %s\n", appState.view.isVisible() ? "open" : "close");
        }
        if (appState.view.isVisible()) {
            bool changed = false;
            if (in.back) {
                appState.view.close();
            } else if (in.dy < -0.5f) {
                changed = appState.view.handleInput(0);
            } else if (in.dy > 0.5f) {
                changed = appState.view.handleInput(1);
            } else if (in.select) {
                changed = appState.view.handleInput(2);
            } else if (in.dx < -0.5f) {
                changed = appState.view.handleInput(3);
            } else if (in.dx > 0.5f) {
                changed = appState.view.handleInput(4);
            }
            if (changed) applyViewSettings(cfg, appState, appState.view.settings());
            in = InputFrame();  // the panel consumed this frame's input
        }
        updateScene(scene, in, dt);
        updateUI(appState, in, cfg, ui);
        rememberSelection(appState);
        // resume.ini is rewritten at most every second or two while navigating,
        // so the card is not hammered by every d-pad press.
        if (appState.resumeDirty && frameCount - lastResumeFrame > 90) {
            saveResume(cfg, appState);
            appState.resumeDirty = false;
            lastResumeFrame = frameCount;
        }
        if (appState.mode != prevMode) {
            scene.x = scene.tx = 320;
            scene.y = scene.ty = 240;
            scene.pulse = 0;
            scene.hue = 210;
            prevMode = appState.mode;
            ui.textCache.clear();
            // Full screen clear so stale content from the previous view is gone
            ui.clearFull(hex(0x141a22));
        }

        // Render
        refreshStatus(appState.status, cfg);
        appState.menu.update(dt);
        appState.view.update(dt);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        drawScene(ren, cfg, scene, in);
        drawUI(cfg, appState, ui, dt, cfg.baseDir);
        appState.view.render(ui, cfg.logicalW, cfg.logicalH);
        appState.menu.render(ui, cfg.logicalW, cfg.logicalH);
        // Last so the card is on top of the panels: the mixer and the backlight
        // can be changed from any screen, menu open or not.
        drawLevelPanel(ui, cfg, appState, cfg.logicalW, cfg.logicalH, dt);
        bool starting = appState.playRequested && !appState.roms.empty();
        if (starting) drawLaunchPanel(ui, cfg, buildGameInfo(cfg, appState));
        gDisplay.present(ren);   // SDL_RenderPresent, turned / to the frame buffer

        // A on a rom: the frame above is on screen, and the launcher blocks in
        // launchGame() until the emulator finishes. When it comes back the view is
        // put on the title that was started.
        if (starting) {
            appState.playRequested = false;
            GameInfo gi = buildGameInfo(cfg, appState);
            int launchIdx = appState.idx;
            // Record the title before the emulator starts: if the launcher dies or
            // is restarted while a game runs, resume.ini brings it back here.
            saveResume(cfg, appState);
            appState.resumeDirty = false;
            if (getenv("LAUNCHER_DEBUG"))
                std::fprintf(stderr, "launch: %s\n", launchCommandLine(cfg.launch, gi, padInfo(pad)).c_str());
            Uint64 tLaunch = SDL_GetPerformanceCounter();
            releaseViewMemory(appState);
            // The pad belongs to the emulator while it runs. select + d-pad
            // up/down (mixer) and select + d-pad left/right (backlight) are answered
            // by the resident ngmenu daemon, which stays up for the whole game -
            // the launcher cannot, because with [launch] exec = 1 RetroArch
            // replaces this process.
            // The pad belongs to the emulator while it runs, and so does the
            // audio: halt the background music before the fork so it cannot play
            // over the game, and pick it up again when the emulator exits.
            gMusic.halt();
            gVideo.halt();
            // And so does the display: KMSDRM holds DRM master, and the
            // emulator's Vulkan/KMS stack cannot modeset beside it. Destroy
            // window + renderer - on knulli's kmsdrm that drops DRM master
            // (GBMDeinit), which is all the handover needs - and rebuild it
            // when the game exits.
            releaseDisplay(win, ren, ui);
            int code = launchGame(cfg.launch, gi, padInfo(pad));
            if (!acquireDisplay(win, ren, ui, cfg)) {
                std::fprintf(stderr, "display: re-acquire failed after launch: %s\n",
                             SDL_GetError());
                appState.lastLaunchCode = code;
                break;   // blind launcher is useless; resume.ini brings us back
            }
            // Every texture cache died with the old renderer; point the
            // loaders at the new one and let them reload from disk on demand.
            appState.covers.setRenderer(ren);
            appState.backgrounds.setRenderer(ren);
            gMusic.resume();
            // The fan is on screen again: give the preview its settle beat
            // instead of respawning the clip the instant the emulator exits.
            vidSettleAt = SDL_GetPerformanceCounter() +
                          (Uint64)((float)cfg.videoDelayMs * (float)freq / 1000.0f);
            double secs = (double)(SDL_GetPerformanceCounter() - tLaunch) / freq;
            std::printf("launch %s/%s -> %d (%.2f s)\n", gi.system.c_str(), gi.name.c_str(), code, secs);
            appState.lastLaunchCode = code;
            if (code != 0) {
                appState.notice = gi.name + " did not start (code " + std::to_string(code) + ")";
                appState.noticeTime = 4.0f;
            }
            // Back from the emulator: land on the title that was played, centered.
            if (appState.mode == AppState::Mode::RomList) {
                reloadViewMemory(appState, cfg);
                gotoRomIndex(appState, cfg, launchIdx);
                rememberSelection(appState);
            }
            if (getenv("LAUNCHER_DEBUG"))
                std::fprintf(stderr, "resume: %s idx=%d\n", appState.curSystem.c_str(), appState.idx);
            // The pad was feeding the emulator; drop everything SDL queued while it
            // ran so the view does not jump on the first frame back, and ignore the
            // pad for a moment in case a button is still held as RetroArch exits.
            SDL_FlushEvents(SDL_JOYAXISMOTION, SDL_LASTEVENT);
            appState.resumeGrace = 0.5;
            continue;
        }

        // Pace the loop at ~60 fps. With a real vsync renderer RenderPresent
        // already blocks ~16.7 ms, so this is a no-op there; on plain GLES2
        // handhelds (where SDL reports vsync but the driver never syncs) it
        // keeps the loop from burning CPU at hundreds of fps.
        Uint64 frameEnd = SDL_GetPerformanceCounter();
        double spent = (double)(frameEnd - tNow) / freq;
        const double frameBudget = 1.0 / 61.0;
        if (spent < frameBudget) SDL_Delay((Uint32)((frameBudget - spent) * 1000.0));

        if (!snapshotPath.empty() && frameCount >= snapshotFrame) {
            // Flush pending draws and give the GPU a moment to commit them:
            // on the Metal renderer ReadPixels can otherwise return a stale frame.
            SDL_RenderFlush(ren);
            SDL_Delay(250);
            int ow = 0, oh = 0;
            SDL_GetRendererOutputSize(ren, &ow, &oh);
            SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, ow, oh, 32, SDL_PIXELFORMAT_RGBA32);
            if (surf) {
                SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_RGBA32, surf->pixels, surf->pitch);
                if (IMG_SavePNG(surf, snapshotPath.c_str()) != 0)
                    std::fprintf(stderr, "snapshot failed: %s\n", SDL_GetError());
                else
                    std::printf("snapshot written: %s\n", snapshotPath.c_str());
                SDL_FreeSurface(surf);
            }
            running = false;
        }
    }

    ui.shutdown();
    appState.backgrounds.dispose();
    pad.close();
    gMusic.shutdown();
    gVideo.stop();
    apiServer.stop();
    // ren/win are null if a post-launch display re-acquire failed.
    gDisplay.detach();
    if (ren) SDL_DestroyRenderer(ren);
    if (gDisplay.fbMode()) gDisplay.closeFb();
    if (win) SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}


