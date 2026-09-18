#include <SDL.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <unordered_map>

#include "lib.h"
#include "config.h"
#include "alias.h"
#include "menu.h"

// ================================================================== config

struct AppConfig {
    int logicalW = 640;
    int logicalH = 480;
    int windowScale = 2;  // window is logical * scale
    std::string romsDir = "roms";
    std::string baseDir = ""; // base directory (app directory)
    std::string defaultCoverDir = "media";
    std::string themeFile = "theme.ini"; // theme layout config file
    std::string backgroundDir = "backgrounds"; // folder holding theme images (relative to the app dir; default "backgrounds")
    std::string defaultBackground = "";        // global default theme name (empty = procedural gradient)
    Uint8 backgroundOverlay = 100;             // dim overlay alpha drawn over theme image (0..255)
    SystemMap systems;    // parsed system configs
    ThemeLayout themeLayout; // global theme layout (list, cover, info areas)
    std::unordered_map<std::string, SystemThemeConfig> systemThemeLayouts; // per-system theme layouts
};

static void parseDisplay(const std::string& baseDir, AppConfig& cfg) {
    std::string sysPath = joinPath(baseDir, "[display].width");
    std::string hPath = joinPath(baseDir, "[display].height");
    if (fileExists(sysPath)) {
        std::ifstream f(sysPath);
        if (f >> cfg.logicalW) {}
    }
    if (fileExists(hPath)) {
        std::ifstream f(hPath);
        if (f >> cfg.logicalH) {}
    }
}

static void parseRomsDir(const std::string& baseDir, AppConfig& cfg) {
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
            if (settings.count("background")) {
                cfg.defaultBackground = trim(settings["background"]);
            }
            if (settings.count("backgroundDir")) {
                cfg.backgroundDir = trim(settings["backgroundDir"]);
            }
            if (settings.count("backgroundOverlay")) {
                cfg.backgroundOverlay = (Uint8)clampi(std::atoi(settings["backgroundOverlay"].c_str()), 0, 255);
            }
        }
    }
    // Resolve relative background dir to an absolute path (mirrors romsDir handling).
    if (!cfg.backgroundDir.empty() && cfg.backgroundDir[0] != '/') {
        cfg.backgroundDir = joinPath(baseDir, cfg.backgroundDir);
    }
    // Parse theme layout
    std::string themePath = joinPath(baseDir, cfg.themeFile);
    if (fileExists(themePath)) {
        cfg.themeLayout = parseThemeLayout(themePath);
        cfg.systemThemeLayouts = parseSystemThemeLayouts(themePath, cfg.systems, cfg.themeLayout);
    }
}


struct InputFrame {
    float dx = 0, dy = 0;  // direction, -1..1 (keyboard), -32767..32767 (gamepad axis)
    bool select = false;   // "A" / confirm (edge-triggered)
    bool back = false;     // "B" / up-level (edge-triggered)
    bool home = false;     // go to first (edge-triggered)
    bool end_ = false;     // go to last (reserved word, edge-triggered)
    bool gridToggle = false; // toggle grid/list view (edge-triggered)

    bool any() const { return dx != 0 || dy != 0 || select || back || home || end_ || gridToggle; }
};

static float deadzone(float v, float dz) { return std::fabs(v) < dz ? 0.0f : v; }

// Track which keyboard axes were just pressed (edge-triggered), not held (frame-rate dependent)
enum class KeyAxis { Up, Down, Left, Right, Count };
static bool axisPressed[(int)KeyAxis::Count] = {false, false, false, false};
static double axisHoldTime[(int)KeyAxis::Count] = {0, 0, 0, 0};

// Track hold time for repeat-triggered buttons (select, back, home, end_)
enum class RepeatBtn { Select, Back, Home, End, Count };
static bool btnHeld[(int)RepeatBtn::Count] = {false, false, false, false};
static double btnHoldTime[(int)RepeatBtn::Count] = {0, 0, 0, 0};

// Track grid toggle key (G key)
static bool gridGPressed = false;
static double gridGHoldTime = 0;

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
    }
}

static InputFrame readGamepad(SDL_GameController* pad) {
    InputFrame in;
    if (!pad) return in;
    auto btn = [&](SDL_GameControllerButton b) {
        return SDL_GameControllerGetButton(pad, b) != 0;
    };
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_UP)) in.dy -= 1;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) in.dy += 1;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_LEFT)) in.dx -= 1;
    if (btn(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) in.dx += 1;

    const float dz = 0.18f;
    float ax = deadzone(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f, dz);
    float ay = deadzone(SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f, dz);
    if (std::fabs(ax) > std::fabs(in.dx)) in.dx = ax;
    if (std::fabs(ay) > std::fabs(in.dy)) in.dy = ay;

    in.select = btn(SDL_CONTROLLER_BUTTON_A);
    in.back = btn(SDL_CONTROLLER_BUTTON_B) || btn(SDL_CONTROLLER_BUTTON_BACK);
    return in;
}

static InputFrame combine(const InputFrame& kb, const InputFrame& gp) {
    InputFrame in = kb;
    if (std::fabs(gp.dx) > std::fabs(in.dx)) in.dx = gp.dx;
    if (std::fabs(gp.dy) > std::fabs(in.dy)) in.dy = gp.dy;
    in.select = in.select || gp.select;
    in.back = in.back || gp.back;
    return in;
}

struct GamepadState {
    SDL_GameController* pad = nullptr;
    void close() {
        if (pad) {
            SDL_GameControllerClose(pad);
            pad = nullptr;
        }
    }
};

static void adoptFirstGamepad(GamepadState& pad) {
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (!SDL_IsGameController(i)) continue;
        pad.pad = SDL_GameControllerOpen(i);
        if (pad.pad) std::printf("gamepad: %s\n", SDL_GameControllerName(pad.pad));
        break;
    }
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

// Helper to get system and rom lists
#include "lib.h"

// ================================================================= covers

// Load cover art from roms/<system>/<coverDir>/<stem>.{png,jpg,jpeg}
// Caches loaded textures per (system, stem) hash for reuse.
// Also builds and caches a pre-blurred shadow texture at load time.
struct CoverLoader {
    SDL_Renderer* ren = nullptr;
    std::string romsDir;
    mutable std::unordered_map<uint32_t, SDL_Texture*> texCache;
    mutable std::unordered_map<uint32_t, int> texW;
    mutable std::unordered_map<uint32_t, int> texH;
    mutable std::unordered_map<uint32_t, SDL_Texture*> shadowTexCache;
    mutable std::unordered_map<uint32_t, int> shadowTexW;
    mutable std::unordered_map<uint32_t, int> shadowTexH;

    void setRenderer(SDL_Renderer* r) { ren = r; }

    static std::string findCoverPath(const std::string& romsDir, const SystemConfig& sys,
                                      const std::string& romName) {
        std::string coverDir = joinPath(joinPath(romsDir, sys.name), sys.coverDir);
        std::string romStem = pathStem(romName);
        std::string paths[] = {
            joinPath(coverDir, romStem + ".png"),
            joinPath(coverDir, romStem + ".jpg"),
            joinPath(coverDir, romStem + ".jpeg")
        };
        for (auto& p : paths) {
            if (fileExists(p)) return p;
        }
        // Fallback: try matching by normalized (region-stripped) name
        std::string normRomStem = stripRegionSuffix(romStem);
        auto entries = listDir(coverDir);
        for (auto& e : entries) {
            if (isHidden(e)) continue;
            std::string ext = pathExt(e);
            if (ext != "png" && ext != "jpg" && ext != "jpeg") continue;
            std::string coverStem = pathStem(e);
            std::string normCoverStem = stripRegionSuffix(coverStem);
            if (ciEq(normRomStem, normCoverStem)) {
                return joinPath(coverDir, e);
            }
        }
        return "";
    }

    SDL_Texture* loadCover(const SystemConfig& sys, const std::string& romName) const {
        std::string path = findCoverPath(romsDir, sys, romName);
        if (path.empty()) return nullptr;
        uint32_t h = fnv1a(sys.name) * 131u + fnv1a(romName);
        auto it = texCache.find(h);
        if (it != texCache.end()) return it->second;
        SDL_Surface* surf = IMG_Load(path.c_str());
        if (!surf) return nullptr;
        SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
        // SDL_SetTextureFilterMode(tex, SDL_TEXTUREFILTER_LINEAR);  // Not available in SDL2
        int sw = surf->w, sh = surf->h;
        int shW = 0, shH = 0;
        if (SDL_Texture* shadowTex = buildCoverShadow(ren, surf, shW, shH)) {
            shadowTexCache[h] = shadowTex;
            shadowTexW[h] = shW;
            shadowTexH[h] = shH;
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
        SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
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

struct AppState {
    enum class Mode { Systems, RomList } mode = Mode::Systems;
    std::vector<std::string> systems;      // directory names in romsDir
    std::vector<std::string> roms;         // rom files in selected system
    int idx = 0;                           // current selection index
    int sysIdx = 0;                        // index into systems vector (restored on back)

    // Grid view state
    bool gridView = false;
    int gridCols = 3;
    int visibleRows = 2;
    int scrollY = 0;          // row offset for scrolling
    int gridCol = 0;          // current column in grid (0..gridCols-1)
    int gridRow = 0;          // current row in grid (0..visibleRows-1)

    // Horizontal cover art view state
    bool horizontalView = false;
    int scrollX = 0;          // first visible slot (logical, updated on input; cyclic lists may leave [0, N) until the animation settles)
    int hSelected = 0;        // index within visible range (0..tiles-1, see horizontalLayout)
    // Smooth animation state for horizontal scrolling
    float scrollAnimX = 0.0f; // on-screen scroll position, eases toward scrollX (visual only)
    bool scrollAnimating = false;
    // Tile zoom animation state
    int zoomedIdx = -1;
    float zoomFactor = 1.0f;

    std::string curSystem;                 // selected system name
    std::string baseDir;                   // path to roms dir
    SystemConfig* curSysConfig = nullptr;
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
};

struct GridGeom {
    LayoutRect area;
    int cols = 3;
    int rows = 2;
};

static GridGeom gridGeom(const AppConfig& cfg, const SystemConfig* sys) {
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
    if (g.cols <= 0) {
        const int cellW = 120;
        g.cols = ((int)g.area.w + 20) / (cellW + 10);
        if (g.cols < 1) g.cols = 1;
        if (g.cols > 6) g.cols = 6;
    }
    if (g.rows <= 0) {
        const int cellH = cfg.logicalH * 22 / 100;
        g.rows = ((int)g.area.h + 10) / (cellH + 10);
        if (g.rows < 1) g.rows = 1;
        if (g.rows > 4) g.rows = 4;
    }
    return g;
}

static std::vector<std::string> getRoms(const std::string& path, const SystemConfig& cfg) {
    auto entries = listDir(path);
    std::vector<std::string> res;
    for (auto &e: entries) {
        if (isHidden(e)) continue;
        std::string ext = pathExt(e);
        if (isFile(joinPath(path, e))) {
            for (auto& validExt : cfg.extensions) {
                if (ciEq(ext, validExt)) {
                    res.push_back(e);
                    break;
                }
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
    SDL_Rect rc{0, 0, W, 1};
    for (int y = 0; y < H; y++) {
        double t = H > 1 ? (double)y / (double)(H - 1) : 0.0;
        Col c = lerpCol(top, bot, t);
        rc.y = y;
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, 255);
        SDL_RenderFillRect(ren, &rc);
    }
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
};

static HorizontalLayout horizontalLayout(const AppConfig& cfg, const SystemConfig* sys) {
    HorizontalLayout hl{cfg.themeLayout.horizontalArea, cfg.themeLayout.horizontalTiles,
                        cfg.themeLayout.horizontalWrap};
    if (sys) {
        auto sysIt = cfg.systemThemeLayouts.find(sys->name);
        if (sysIt != cfg.systemThemeLayouts.end()) {
            hl.area = sysIt->second.horizontalArea;
            hl.tiles = sysIt->second.horizontalTiles;
            hl.wrap = sysIt->second.horizontalWrap;
        }
    }
    if (hl.tiles <= 0) hl.tiles = std::clamp(((int)hl.area.w + 20) / 140, 2, 6);
    return hl;
}

// The strip only scrolls cyclically when wrapping is on and there are more roms than
// tiles; a list that fits on screen can't scroll, so its highlight moves instead.
static bool horizontalCyclic(const HorizontalLayout& hl, int totalItems) {
    return hl.wrap && totalItems > hl.tiles;
}

static void drawUI(const AppConfig& cfg, AppState& st, UI& ui, double dt, const std::string& baseDir) {
    const int W = cfg.logicalW, H = cfg.logicalH;
    // Background: clear, then a theme image (per-system or global default) or a
    // procedural gradient fallback, with an optional dim overlay for legibility.
    ui.clear(hex(0x141a22));
    std::string theme = cfg.defaultBackground;
    if (st.mode == AppState::Mode::RomList && st.curSysConfig)
        theme = st.curSysConfig->background.empty() ? cfg.defaultBackground : st.curSysConfig->background;
    SDL_Texture* bg = st.backgrounds.load(theme);
    if (bg) {
        ui.blit(bg, 0, 0, W, H);
        if (cfg.backgroundOverlay > 0) ui.dim(0, 0, W, H, cfg.backgroundOverlay);
    } else {
        drawGradient(ui.getRenderer(), W, H, hex(0x1a2433), hex(0x0e141d));
    }
    // Draw title (system name/logo)
    int padX = cfg.logicalW * 0.02f;
    int padY = cfg.logicalH * 0.02f;
    int titleFont = int(cfg.logicalH * 0.05f);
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
        // Get title config (system-specific or global)
        SystemTitleConfig titleCfg = cfg.themeLayout.title;
        if (st.curSysConfig) {
            auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
            if (sysIt != cfg.systemThemeLayouts.end()) {
                titleCfg = sysIt->second.title;
            }
        }
        if (titleCfg.visible) {
            int titleX = (int)titleCfg.x;
            int titleY = (int)titleCfg.y;
            int titleFont = titleCfg.fontSize > 0 ? (int)titleCfg.fontSize : int(cfg.logicalH * 0.05f);
            std::string title = std::string("ROMs: ") + st.curSystem;
            // Try to render logo if configured
            std::string logoPath;
            if (!titleCfg.logo.empty()) {
                logoPath = joinPath(baseDir, "themes/" + st.curSysConfig->name + "/media/logos/" + titleCfg.logo);
                if (!fileExists(logoPath)) {
                    // Try without system subfolder
                    logoPath = joinPath(baseDir, "themes/logos/" + titleCfg.logo);
                }
                if (!fileExists(logoPath)) {
                    // Try in themes folder
                    logoPath = joinPath(baseDir, "themes/" + titleCfg.logo);
                }
            }
            if (!logoPath.empty() && fileExists(logoPath)) {
                // Render logo image
                SDL_Surface* logoSur = IMG_Load(logoPath.c_str());
                if (logoSur) {
                    SDL_Texture* logoTex = SDL_CreateTextureFromSurface(ui.getRenderer(), logoSur);
                    SDL_FreeSurface(logoSur);
                    if (logoTex) {
                        // Scale logo to fit within title area (use titleFont as height)
                        int logoW, logoH;
                        SDL_QueryTexture(logoTex, nullptr, nullptr, &logoW, &logoH);
                        float scale = (float)titleFont / (float)logoH;
                        int scaledW = (int)(logoW * scale);
                        SDL_Rect logoRect{titleX, titleY, scaledW, titleFont};
                        SDL_RenderCopy(ui.getRenderer(), logoTex, nullptr, &logoRect);
                        SDL_DestroyTexture(logoTex);
                    }
                }
            } else {
                // Render text title
                uint32_t titleColor = titleCfg.textColor;
                ui.text(titleX, titleY, title, titleFont, hex(titleColor));
            }
        }
    }
    // List items
    int startY = cfg.logicalH * 0.1f;
    int itemH = cfg.logicalH * 0.06f;
    if (st.mode == AppState::Mode::Systems) {
    uint32_t sysListColor = cfg.themeLayout.systemTextColor;
    for (size_t i=0; i<st.systems.size(); ++i) {
        int y = startY + int(i)*itemH;
        if (i==size_t(st.idx)) ui.rect(padX, y-5, cfg.logicalW-padX*2, itemH, hex(0x555555, 128));
        ui.text(padX, y, st.systems[i], titleFont*0.7f, hex(sysListColor));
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
            // Only draw list items if not in grid or horizontal view or if there are no ROMs
            if ((!st.gridView || st.roms.empty()) && !st.horizontalView) {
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
                int listW = (int)listArea.w;
                int listH = (int)listArea.h;
                int visibleItems = listH / itemH;
                if (visibleItems < 1) visibleItems = 1;
                int startIdx = std::max(0, st.idx - visibleItems / 2);
                int endIdx = std::min(startIdx + visibleItems, totalItems);
                int textSz = titleFont * 0.7f;
                SDL_Rect listClip{listX, listY, listW, listH};
                SDL_RenderSetClipRect(ui.getRenderer(), &listClip);
                for (int i=startIdx; i<endIdx; ++i) {
                    int screenIdx = i - startIdx;
                    int y = listY + screenIdx*itemH;
                    if (i==st.idx) ui.rect(listX, y-5, listW, itemH, hex(0x555555, 128));
                    std::string name = resolveRomName(st.roms[i]);
                    if (i == st.idx) {
                        float scrollSpeed = cfg.logicalW * 0.15f;
                        int fw = ui.textW(name, textSz, Face::BODY);
                        if (fw > listW) {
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
                                if (st.marquee.offset >= fw - listW) {
                                    st.marquee.offset = fw - listW;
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
                            int drawX = listX - (int)st.marquee.offset;
                            ui.text(drawX, y, name, textSz, hex(listColor));
                        } else {
                            ui.text(listX, y, name, textSz, hex(listColor));
                        }
                    } else {
                        ui.text(listX, y, name, textSz, hex(listColor));
                    }
                    }
                }
            SDL_RenderSetClipRect(ui.getRenderer(), nullptr);
            // Draw cover art for current item (outside list clip, only when NOT in grid or horizontal view)
            if (st.curSysConfig && !st.gridView && !st.horizontalView) {
                bool shadowOn = cfg.themeLayout.shadowEnabled;
                int shadowOff = cfg.themeLayout.shadowOffset;
                if (st.curSysConfig) {
                    auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                    if (sysIt != cfg.systemThemeLayouts.end()) {
                        shadowOn = sysIt->second.shadowEnabled;
                        shadowOff = sysIt->second.shadowOffset;
                    }
                }
                SDL_Texture* tex = st.covers.loadCover(*st.curSysConfig, st.roms[st.idx]);
                if (tex) {
                    int cw = (int)coverArea.w;
                    int ch = (int)coverArea.h;
                    uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[st.idx]);
                    int tw = st.covers.texW.count(h2) ? st.covers.texW[h2] : 1;
                    int th = st.covers.texH.count(h2) ? st.covers.texH[h2] : 1;
                    float scale = std::min((float)cw / tw, (float)ch / th);
                    int drawW = (int)(tw * scale);
                    int drawH = (int)(th * scale);
                    int dx = (int)coverArea.x + (cw - drawW) / 2;
                    int dy = (int)coverArea.y + (ch - drawH) / 2;
                    if (shadowOn) {
                        uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[st.idx]);
                        SDL_Texture* shadowTex = st.covers.shadowTexCache.count(h2) ? st.covers.shadowTexCache[h2] : nullptr;
                        int shadowW = st.covers.shadowTexW.count(h2) ? st.covers.shadowTexW[h2] : 0;
                        int shadowH = st.covers.shadowTexH.count(h2) ? st.covers.shadowTexH[h2] : 0;
                        drawCachedShadow(ui.getRenderer(), dx, dy, drawW, drawH, shadowTex, shadowW, shadowH, shadowOff);
                    }
                    SDL_Rect rc{dx, dy, drawW, drawH};
                    SDL_RenderCopyEx(ui.getRenderer(), tex, nullptr, &rc, 0.0, nullptr, SDL_FLIP_NONE);
                }
            }
        }
       // Grid view
       if (st.mode == AppState::Mode::RomList && st.gridView && st.roms.size() > 0) {
           GridGeom g = gridGeom(cfg, st.curSysConfig);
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
              int textSz = int(cfg.logicalH * 0.02f);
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
                      int textAreaH = textSz + 8;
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
                std::string name = resolveRomName(st.roms[romIdx]);
                int textY = (coverBottom > 0) ? (coverBottom + 4) : (drawY + 4 + (drawH - (textSz + 8)) + 4);
                uint32_t romColor = cfg.themeLayout.romListTextColor;
                if (st.curSysConfig) {
                    auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                    if (sysIt != cfg.systemThemeLayouts.end()) {
                        romColor = sysIt->second.romListTextColor;
                    }
                }
                ui.textFit(drawX + drawW / 2, textY, drawW, name, textSz, hex(romColor), Face::BODY, Align::CENTER);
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
        HorizontalLayout hl = horizontalLayout(cfg, st.curSysConfig);
        LayoutRect hArea = hl.area;
        int horizontalTiles = hl.tiles;
        int totalItems = (int)st.roms.size();
        bool cyclic = horizontalCyclic(hl, totalItems);
        int hX = (int)hArea.x;
        int hY = (int)hArea.y;
        int hW = (int)hArea.w;
        int hH = (int)hArea.h;
        int coverW = (hW - 15 * (horizontalTiles - 1)) / horizontalTiles;
        int coverH = hH;
        int gap = 15;
        int totalCoverWidth = horizontalTiles * (coverW + gap) - gap;
        int startX = hX;
        int visibleCount = horizontalTiles;
        int maxScroll = std::max(0, totalItems - visibleCount);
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
        // Tile zoom animation: ease zoomFactor toward 1.1 when selection changes
        if (st.zoomedIdx == st.idx) {
            float target = 1.1f;
            float diff = target - st.zoomFactor;
            if (std::fabs(diff) < 0.001f) {
                st.zoomFactor = target;
            } else {
                st.zoomFactor += diff * (1.0f - std::exp(-30.0f * (float)dt));
            }
        } else if (st.zoomedIdx != -1) {
            float diff = 1.0f - st.zoomFactor;
            if (std::fabs(diff) < 0.001f) {
                st.zoomFactor = 1.0f;
                st.zoomedIdx = -1;
            } else {
                st.zoomFactor += diff * (1.0f - std::exp(-30.0f * (float)dt));
            }
        }
        // Draw every slot that overlaps the strip, positioned relative to the animated
        // scroll position (one extra tile on each side for items sliding in/out).
        // In a cyclic list slots map onto roms modulo N; otherwise slot == rom index.
        int firstSlot = (int)std::floor(st.scrollAnimX) - 1;
        int lastSlot = (int)std::ceil(st.scrollAnimX) + visibleCount;
        if (!cyclic) {
            firstSlot = std::max(firstSlot, 0);
            lastSlot = std::min(lastSlot, totalItems - 1);
        }
        SDL_Rect hClip{hX, hY, hW, hH};
        SDL_RenderSetClipRect(ui.getRenderer(), &hClip);
        for (int slot = firstSlot; slot <= lastSlot; ++slot) {
            int romIdx = wrapIndex(slot, totalItems);
            float itemX = (float)startX + ((float)slot - st.scrollAnimX) * (float)(coverW + gap);
            bool isCurrent = (romIdx == st.idx);
            std::string name = resolveRomName(st.roms[romIdx]);
            int textSz = int(cfg.logicalH * 0.02f);
            int textAreaH = textSz + 8;
            int tileCoverH = coverH - textAreaH;
            int coverBottom = 0;
            int dw = 0, dh = 0, adjCoverY = 0, textY = 0;
            int tileX = (int)std::lround(itemX);
            int drawW = coverW;
            int drawH = coverH;
            int drawX = tileX;
            int drawY = hY;
            if (isCurrent) {
                drawW = (int)(coverW * st.zoomFactor);
                drawH = (int)(coverH * st.zoomFactor);
                drawX = tileX - (drawW - coverW) / 2;
                drawY = hY - (drawH - coverH) / 2;
            }
            if (st.curSysConfig) {
                SDL_Texture* tex = st.covers.loadCover(*st.curSysConfig, st.roms[romIdx]);
                if (tex) {
                    uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[romIdx]);
                    int tw = st.covers.texW.count(h2) ? st.covers.texW[h2] : 1;
                    int th = st.covers.texH.count(h2) ? st.covers.texH[h2] : 1;
                    float scale = std::min((float)drawW / tw, (float)(drawH - textAreaH) / th);
                    dw = (int)(tw * scale);
                    dh = (int)(th * scale);
                    adjCoverY = drawY + (tileCoverH - dh) / 2;
                    coverBottom = adjCoverY + dh;
                    if (shadowOn) {
                        uint32_t h2 = fnv1a(st.curSysConfig->name) * 131u + fnv1a(st.roms[romIdx]);
                        SDL_Texture* shadowTex = st.covers.shadowTexCache.count(h2) ? st.covers.shadowTexCache[h2] : nullptr;
                        int shadowW = st.covers.shadowTexW.count(h2) ? st.covers.shadowTexW[h2] : 0;
                        int shadowH = st.covers.shadowTexH.count(h2) ? st.covers.shadowTexH[h2] : 0;
                        drawCachedShadow(ui.getRenderer(), drawX, adjCoverY, dw, dh, shadowTex, shadowW, shadowH, shadowOff);
                    }
                    SDL_Rect rc{drawX, adjCoverY, dw, dh};
                    SDL_RenderCopyEx(ui.getRenderer(), tex, nullptr, &rc, 0.0, nullptr, SDL_FLIP_NONE);
                }
            }
              textY = (coverBottom > 0) ? (coverBottom + 4) : (drawY + tileCoverH + 4);
              uint32_t hColor = cfg.themeLayout.romListTextColor;
              if (st.curSysConfig) {
                  auto sysIt = cfg.systemThemeLayouts.find(st.curSysConfig->name);
                  if (sysIt != cfg.systemThemeLayouts.end()) {
                      hColor = sysIt->second.romListTextColor;
                  }
              }
              ui.textFit(drawX + drawW / 2, textY, drawW, name, textSz, hex(hColor), Face::BODY, Align::CENTER);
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
               ui.text(arrowX, arrowY, "<", int(cfg.logicalH * 0.03f), hex(arrowCol, 128), Face::BODY, Align::RIGHT);
           }
           if (cyclic || st.scrollX < maxScroll) {
              // Right arrow
              int arrowX = startX + totalCoverWidth + 25;
              int arrowY = hY + coverH / 2;
              ui.text(arrowX, arrowY, ">", int(cfg.logicalH * 0.03f), hex(arrowCol, 128), Face::BODY, Align::LEFT);
        }
    }
}

// Update UI state based on input
static void updateUI(AppState& st, const InputFrame& in, AppConfig& cfg) {
    if (!in.any()) return;
    if (st.menu.isVisible()) return;
    if (in.back) {
        if (st.mode == AppState::Mode::RomList) {
            st.mode = AppState::Mode::Systems;
            st.idx = st.sysIdx;
            st.curSysConfig = nullptr;
            st.gridView = false;
            st.horizontalView = false;
            st.scrollY = 0;
            st.gridCol = 0;
            st.gridRow = 0;
            st.scrollX = 0;
            st.hSelected = 0;
            st.zoomedIdx = st.idx;
            st.zoomFactor = 1.0f;
        }
        return;
    }
    if (in.gridToggle && st.mode == AppState::Mode::RomList) {
        // Cycle: list -> grid -> horizontal -> list
        if (!st.gridView && !st.horizontalView) {
            // Switch to grid
            st.gridView = true;
            st.horizontalView = false;
            st.scrollY = 0;
            st.gridCol = 0;
            st.gridRow = 0;
            GridGeom g = gridGeom(cfg, st.curSysConfig);
            st.gridCols = g.cols;
            int totalRows = (st.roms.size() + g.cols - 1) / g.cols;
            st.visibleRows = std::min(g.rows, totalRows);
            if (st.visibleRows < 1) st.visibleRows = 1;
            st.zoomedIdx = 0;
            st.zoomFactor = 1.0f;
        } else if (st.gridView && !st.horizontalView) {
            // Switch to horizontal
            st.gridView = false;
            st.horizontalView = true;
            st.scrollX = 0;
            int visibleCount = std::min(horizontalLayout(cfg, st.curSysConfig).tiles, (int)st.roms.size());
            st.hSelected = (visibleCount - 1) / 2;
            st.idx = st.hSelected;
            st.zoomedIdx = st.idx;
            st.zoomFactor = 1.0f;
            st.scrollAnimX = 0.0f;
            st.scrollAnimating = false;
        } else {
            // Switch back to list
            st.horizontalView = false;
            st.gridView = false;
            st.scrollX = 0;
            st.hSelected = 0;
            st.scrollAnimX = 0.0f;
            st.scrollAnimating = false;
            st.zoomedIdx = st.idx;
            st.zoomFactor = 1.0f;
        }
        if (st.curSysConfig) st.curSysConfig->gridView = st.gridView;
        return;
    }
    if (in.select) {
        if (st.mode == AppState::Mode::Systems) {
            st.curSystem = st.systems[st.idx];
            st.curSysConfig = &cfg.systems.at(st.curSystem);
            st.roms = getRoms(joinPath(st.baseDir, st.curSystem), *st.curSysConfig);
            st.covers.romsDir = st.baseDir;
            st.mode = AppState::Mode::RomList;
            st.sysIdx = st.idx;
            st.idx = 0;
            st.gridView = st.curSysConfig->gridView;
            st.horizontalView = false;
            st.scrollX = 0;
            st.hSelected = 0;
            st.gridCol = 0;
            st.scrollAnimX = 0.0f;
            st.scrollAnimating = false;
            if (st.horizontalView) {
                int visibleCount = std::min(horizontalLayout(cfg, st.curSysConfig).tiles, (int)st.roms.size());
                st.hSelected = (visibleCount - 1) / 2;
                st.idx = st.hSelected;
            }
            st.zoomedIdx = st.idx;
            st.zoomFactor = 1.0f;
            GridGeom g = gridGeom(cfg, st.curSysConfig);
            st.gridCols = g.cols;
            int totalRows = (st.roms.size() + g.cols - 1) / g.cols;
            st.visibleRows = std::min(g.rows, totalRows);
            if (st.visibleRows < 1) st.visibleRows = 1;
            st.scrollY = 0;
            st.gridRow = 0;
        } else {
            printf("Selected ROM: %s/%s\n", st.curSystem.c_str(), st.roms[st.idx].c_str());
        }
        return;
    }
    // Navigation
    // Handle HOME/END for jumping to first/last
    if (st.mode == AppState::Mode::Systems) {
        if (in.home && !st.systems.empty()) st.idx = 0;
        else if (in.end_ && !st.systems.empty()) st.idx = (int)st.systems.size() - 1;
    } else if (st.mode == AppState::Mode::RomList) {
        if (in.home && !st.roms.empty()) {
            st.idx = 0;
            st.scrollY = 0;
            st.gridRow = 0;
            st.gridCol = 0;
            st.scrollX = 0;
            if (st.horizontalView) {
                int visibleCount = std::min(horizontalLayout(cfg, st.curSysConfig).tiles, (int)st.roms.size());
                st.hSelected = (visibleCount - 1) / 2;
            } else {
                st.hSelected = 0;
            }
            st.scrollAnimX = 0.0f;
            st.scrollAnimating = false;
        } else if (in.end_ && !st.roms.empty()) {
            st.idx = (int)st.roms.size() - 1;
            // Recalculate grid position from idx
            int colsPerScreen = st.gridCols;
            st.gridCol = st.idx % colsPerScreen;
            st.gridRow = (st.idx / colsPerScreen) % st.visibleRows;
            st.scrollY = st.idx / (colsPerScreen * st.visibleRows);
            // Recalculate horizontal view position from idx with animation
            if (st.horizontalView) {
                int visibleCount = std::min(horizontalLayout(cfg, st.curSysConfig).tiles, (int)st.roms.size());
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
        if (st.idx != st.zoomedIdx) {
            st.zoomedIdx = st.idx;
            st.zoomFactor = 1.0f;
        }
    } else if (st.mode == AppState::Mode::RomList && st.horizontalView && st.roms.size() > 0) {
        // Horizontal view navigation. scrollX changes immediately; drawUI animates
        // scrollAnimX toward it, so repeats never wait on the animation.
        int totalItems = (int)st.roms.size();
        HorizontalLayout hl = horizontalLayout(cfg, st.curSysConfig);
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
                st.zoomedIdx = -1;
                st.zoomFactor = 1.0f;
                if (st.curSysConfig) {
                    for (int j = newScroll - 1; j <= newScroll + visibleCount; ++j) {
                        if (!cyclic && (j < 0 || j >= totalItems)) continue;
                        st.covers.loadCover(*st.curSysConfig, st.roms[wrapIndex(j, totalItems)]);
                    }
                }
            } else if (hl.wrap) {
                // Whole list fits on screen: move the highlight, wrapping around
                st.hSelected = wrapIndex(st.hSelected + step, visibleCount);
                st.zoomedIdx = st.idx;
                st.zoomFactor = 1.0f;
            } else {
                // Scroll limit reached: move the highlight on towards the end of the list
                st.hSelected = std::clamp(st.hSelected + step, 0, visibleCount - 1);
                st.zoomedIdx = st.idx;
                st.zoomFactor = 1.0f;
            }
        }

        // Handle vertical movement (select within visible range)
        if (in.dy < -0.5f) --st.hSelected;
        else if (in.dy > 0.5f) ++st.hSelected;
        st.hSelected = std::clamp(st.hSelected, 0, visibleCount - 1);

        st.idx = wrapIndex(st.scrollX + st.hSelected, totalItems);
        if (st.idx != st.zoomedIdx) {
            st.zoomedIdx = st.idx;
            st.zoomFactor = 1.0f;
        }
    } else {
        // List navigation
        if (in.dy < -0.5f) {
            if (st.idx > 0) --st.idx;
        } else if (in.dy > 0.5f) {
            if (st.mode == AppState::Mode::Systems && st.idx+1 < (int)st.systems.size()) ++st.idx;
            else if (st.mode == AppState::Mode::RomList && st.idx+1 < (int)st.roms.size()) ++st.idx;
        }
        if (st.idx != st.zoomedIdx) {
            st.zoomedIdx = st.idx;
            st.zoomFactor = 1.0f;
        }
    }
}

// =================================================================== main

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    AppConfig cfg;

    SDL_Window* win = SDL_CreateWindow(
        "emulation launcher", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        cfg.logicalW * cfg.windowScale, cfg.logicalH * cfg.windowScale,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) {
        std::fprintf(stderr, "window failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1,
                                            SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) {
        std::fprintf(stderr, "renderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    SDL_RenderSetLogicalSize(ren, cfg.logicalW, cfg.logicalH);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

    GamepadState pad;
    adoptFirstGamepad(pad);

    Scene scene;
    AppState appState;
    char* base = SDL_GetBasePath();
    std::string exeDir = base;
    SDL_free(base);
    if (!exeDir.empty() && exeDir.back() == '/') exeDir.pop_back();
    std::string baseDir = exeDir + "/../";
    cfg.systems = loadSystemConfig(baseDir + "config.ini", cfg.defaultCoverDir);
    parseDisplay(baseDir, cfg);
    parseRomsDir(baseDir, cfg);
    if (cfg.systems.empty()) {
        fprintf(stderr, "no systems defined in config.ini\n");
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    appState.baseDir = cfg.romsDir;
    appState.covers.setRenderer(ren);
    appState.backgrounds.setRenderer(ren);
    appState.backgrounds.dir = cfg.backgroundDir;
    appState.systems = getSystems(cfg.romsDir, cfg.systems);

    UI ui;
    ui.init(ren, "assets");

    bool running = true;
    Uint64 tPrev = SDL_GetPerformanceCounter();
    const double freq = (double)SDL_GetPerformanceFrequency();
    AppState::Mode prevMode = appState.mode;

    while (running) {
        Uint64 tNow = SDL_GetPerformanceCounter();
        double dt = std::min(1.0 / 30.0, (double)(tNow - tPrev) / freq);
        tPrev = tNow;

        SDL_Event e;
        InputFrame keyIn;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT:
                running = false;
                break;
            case SDL_KEYDOWN:
                if (appState.menu.isVisible()) {
                    if (e.key.keysym.sym == SDLK_ESCAPE) {
                        if (appState.menu.showPowerMenu()) {
                            appState.menu.clearPowerMenu();
                        } else {
                            appState.menu.toggle();
                        }
                    } else if (e.key.keysym.sym == SDLK_m) appState.menu.toggle();
                    else {
                        int key = 0; // default: up
                        if (e.key.keysym.sym == SDLK_UP) key = 0;
                        else if (e.key.keysym.sym == SDLK_DOWN) key = 1;
                        else if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER || e.key.keysym.sym == SDLK_SPACE) key = 2;
                        else break;
                        appState.menu.handleInput(key);
                    }
                    break;
                }
                if (e.key.keysym.sym == SDLK_ESCAPE) running = false;
                else if (e.key.keysym.sym == SDLK_m) appState.menu.toggle();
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
                if (isSelect) { btnHeld[selIdx] = false; btnHoldTime[selIdx] = 0; }
                if (isBack) { btnHeld[backIdx] = false; btnHoldTime[backIdx] = 0; }
                if (isHome) { btnHeld[homeIdx] = false; btnHoldTime[homeIdx] = 0; }
                if (isEnd) { btnHeld[endIdx] = false; btnHoldTime[endIdx] = 0; }
                if (isGridToggle) { gridGPressed = false; gridGHoldTime = 0; }
                break;
            }
            case SDL_CONTROLLERDEVICEADDED:
                pad.close();
                pad.pad = SDL_GameControllerOpen(e.cdevice.which);
                if (pad.pad) std::printf("gamepad: %s\n", SDL_GameControllerName(pad.pad));
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                pad.close();
                break;
            case SDL_CONTROLLERBUTTONDOWN:
                if (e.cbutton.button == SDL_CONTROLLER_BUTTON_START) running = false;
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
        InputFrame in = combine(kb, readGamepad(pad.pad));
        updateScene(scene, in, dt);
        updateUI(appState, in, cfg);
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
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        drawScene(ren, cfg, scene, in);
        drawUI(cfg, appState, ui, dt, cfg.baseDir);
        appState.menu.render(ui);
        SDL_RenderPresent(ren);
    }

    ui.shutdown();
    appState.backgrounds.dispose();
    pad.close();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}


