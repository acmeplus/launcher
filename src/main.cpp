#include <SDL.h>

#include <cmath>
#include <cstdio>
#include <string>

#include "lib.h"

// ================================================================== config

// Config-file parsing lands in a later phase; defaults for now.
struct AppConfig {
    int logicalW = 640;
    int logicalH = 480;
    int windowScale = 2;  // window is logical * scale
    std::string romsDir = "roms";
};

// =================================================================== input

struct InputFrame {
    float dx = 0, dy = 0;  // direction, -1..1
    bool select = false;   // "A" / confirm
    bool back = false;     // "B" / up-level

    bool any() const { return dx != 0 || dy != 0 || select || back; }
};

static float deadzone(float v, float dz) { return std::fabs(v) < dz ? 0.0f : v; }

static InputFrame readKeyboard() {
    InputFrame in;
    auto dn = [](SDL_Keycode a, SDL_Keycode b = 0) {
        return SDL_IsKeyDown(a) || (b != 0 && SDL_IsKeyDown(b));
    };
    if (dn(SDL_K_UP) || dn(SDL_K_w, SDL_K_W)) in.dy -= 1;
    if (dn(SDL_K_DOWN) || dn(SDL_K_s, SDL_K_S)) in.dy += 1;
    if (dn(SDL_K_LEFT) || dn(SDL_K_a, SDL_K_A)) in.dx -= 1;
    if (dn(SDL_K_RIGHT) || dn(SDL_K_d, SDL_K_D)) in.dx += 1;
    in.select = dn(SDL_K_RETURN) || dn(SDL_K_KP_ENTER) || dn(SDL_K_SPACE) || dn(SDL_K_z, SDL_K_Z);
    in.back = dn(SDL_K_ESCAPE) || dn(SDL_K_BACKSPACE) || dn(SDL_K_x, SDL_K_X);
    return in;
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

// =================================================================== scene

// Phase 1 placeholder: proves windowing, logical resolution, the main loop,
// and that input reaches the app. Replaced by the view stack in a later phase.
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

static void drawScene(SDL_Renderer* ren, const AppConfig& cfg, const Scene& s, const InputFrame& in) {
    const int W = cfg.logicalW, H = cfg.logicalH;

    Col top = hex(0x141a22), bot = hex(0x0a0d12);
    for (int y = 0; y < H; y += 8) {
        Col c = lerpCol(top, bot, (double)y / H);
        SDL_Rect rc{0, y, W, std::min(8, H - y)};
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
        SDL_RenderFillRect(ren, &rc);
    }

    SDL_SetRenderDrawColor(ren, 140, 160, 190, 18);
    for (int gx = 16; gx < W; gx += 32)
        for (int gy = 16; gy < H; gy += 32)
            SDL_RenderPoint(ren, gx, gy);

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

// ==================================================================== main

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
    SDL_Renderer* ren = SDL_CreateRenderer(win, nullptr,
                                           SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, nullptr, 0);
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
    bool running = true;
    Uint64 tPrev = SDL_GetPerformanceCounter();
    const double freq = (double)SDL_GetPerformanceFrequency();

    while (running) {
        Uint64 tNow = SDL_GetPerformanceCounter();
        double dt = std::min(1.0 / 30.0, (double)(tNow - tPrev) / freq);
        tPrev = tNow;

        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT:
                running = false;
                break;
            case SDL_KEYDOWN:
                if (e.key.keycode == SDLK_ESCAPE) running = false;
                break;
            case SDL_CONTROLLERADDED:
                pad.close();
                pad.pad = SDL_GameControllerOpen(e.cdevice.which);
                if (pad.pad) std::printf("gamepad: %s\n", SDL_GameControllerName(pad.pad));
                break;
            case SDL_CONTROLLERREMOVED:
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
        InputFrame in = combine(readKeyboard(), readGamepad(pad.pad));
        updateScene(scene, in, dt);

        drawScene(ren, cfg, scene, in);
        SDL_RenderPresent(ren);
    }

    pad.close();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
