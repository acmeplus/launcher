#pragma once
// Screen output beyond a plain SDL window: rotation, and a frame buffer path.
//
// config.ini [display]:
//   rotate = 0 | 90 | 180 | 270
//       The UI is laid out for logicalW x logicalH and turned clockwise by this
//       much onto the panel. For panels mounted sideways (a portrait 640x960
//       panel in a landscape handheld: rotate = 90 or 270). With no [display]
//       width/height, the logical size is the panel's mode turned the same way.
//   output = auto | sdl | fbdev
//       sdl:   an SDL window and renderer (GPU, or SDL's software renderer),
//              which on KMSDRM needs GBM and EGL even for software rendering.
//       fbdev: no SDL video at all. SDL's software renderer draws into memory
//              and every frame is copied to the Linux frame buffer, turned and
//              scaled on the way. Needs no GPU, GBM, EGL or window system, so
//              it works on simpledrm/efifb/vendor fbdev boards before (or
//              without) a GPU driver. SDL still runs, on its dummy video
//              driver, for events and game controllers.
//       auto:  sdl, and fbdev when SDL cannot open a display.
//   fbdev = /dev/fb0
//
// With rotate = 0 and output = sdl nothing changes: no extra texture, no copy.

#include <SDL.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#if defined(__linux__)
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

struct DisplayOptions {
    int rotate = 0;                 // 0, 90, 180, 270
    std::string output = "auto";    // auto, sdl, fbdev
    std::string fbdev = "/dev/fb0";
};

class Display {
public:
    DisplayOptions opt;

    bool fbMode() const { return fbActive; }
    int rotation() const { return opt.rotate; }
    bool sideways() const { return opt.rotate == 90 || opt.rotate == 270; }

    // The window for a logical size: turned when the panel is mounted sideways.
    void windowSize(int lw, int lh, int scale, int& w, int& h) const {
        w = (sideways() ? lh : lw) * scale;
        h = (sideways() ? lw : lh) * scale;
    }

    // A frame buffer this process could draw on.
    bool fbAvailable() const {
#if defined(__linux__)
        return access(opt.fbdev.c_str(), W_OK) == 0;
#else
        return false;
#endif
    }

    // SDL path: call once the renderer exists. Rotation renders into a canvas
    // texture of the logical size; otherwise SDL's logical size does the
    // scaling as before.
    void attach(SDL_Renderer* ren, int lw, int lh) {
        logicalW = lw;
        logicalH = lh;
        if (opt.rotate != 0) {
            canvas = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_TARGET, lw, lh);
            if (canvas) {
                SDL_RenderSetLogicalSize(ren, 0, 0);
                SDL_SetRenderTarget(ren, canvas);
                return;
            }
            std::fprintf(stderr, "display: no canvas for rotation: %s\n", SDL_GetError());
        }
        SDL_RenderSetLogicalSize(ren, lw, lh);
    }

    // Before the renderer goes away.
    void detach() {
        if (canvas) SDL_DestroyTexture(canvas);
        canvas = nullptr;
    }

    // Frame buffer path: a software renderer on a canvas of the logical size;
    // nullptr when the frame buffer cannot be used. With fitLogical the
    // logical size becomes the frame buffer's own, turned by rotate.
    SDL_Renderer* openFb(int& lw, int& lh, bool fitLogical) {
#if defined(__linux__)
        fd = open(opt.fbdev.c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            std::fprintf(stderr, "display: %s: cannot open\n", opt.fbdev.c_str());
            return nullptr;
        }
        fb_var_screeninfo var{};
        fb_fix_screeninfo fix{};
        if (ioctl(fd, FBIOGET_VSCREENINFO, &var) != 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fix) != 0 ||
            (var.bits_per_pixel != 32 && var.bits_per_pixel != 16)) {
            std::fprintf(stderr, "display: %s: not a 16 or 32 bpp frame buffer\n", opt.fbdev.c_str());
            closeFb();
            return nullptr;
        }
        fbW = (int)var.xres;
        fbH = (int)var.yres;
        bpp = (int)var.bits_per_pixel;
        stride = (int)fix.line_length;
        // 32 bpp: where the red, green and blue bytes sit (XRGB or XBGR)
        rShift = (int)var.red.offset;
        gShift = (int)var.green.offset;
        bShift = (int)var.blue.offset;
        mapLen = (size_t)fix.line_length * var.yres_virtual;
        void* m = mmap(nullptr, mapLen, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m == MAP_FAILED) {
            std::fprintf(stderr, "display: %s: cannot map\n", opt.fbdev.c_str());
            closeFb();
            return nullptr;
        }
        map = (uint8_t*)m;
        if (fitLogical) {
            lw = sideways() ? fbH : fbW;
            lh = sideways() ? fbW : fbH;
        }
        surf = SDL_CreateRGBSurfaceWithFormat(0, lw, lh, 32, SDL_PIXELFORMAT_ARGB8888);
        SDL_Renderer* ren = surf ? SDL_CreateSoftwareRenderer(surf) : nullptr;
        if (!ren) {
            std::fprintf(stderr, "display: software renderer: %s\n", SDL_GetError());
            closeFb();
            return nullptr;
        }
        logicalW = lw;
        logicalH = lh;
        buildMap();
        // Keep the console's text and cursor off the screen.
        tty = open("/dev/tty0", O_RDWR | O_CLOEXEC);
        if (tty >= 0) ioctl(tty, KDSETMODE, KD_GRAPHICS);
        fbActive = true;
        if (getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "display: %s %dx%d %d bpp, canvas %dx%d turned %d\n",
                         opt.fbdev.c_str(), fbW, fbH, bpp, lw, lh, opt.rotate);
        return ren;
#else
        (void)lw; (void)lh; (void)fitLogical;
        return nullptr;
#endif
    }

    // After the frame buffer renderer was destroyed (or to give the screen to
    // a game).
    void closeFb() {
#if defined(__linux__)
        if (tty >= 0) {
            ioctl(tty, KDSETMODE, KD_TEXT);
            close(tty);
        }
        if (surf) SDL_FreeSurface(surf);
        if (map) munmap(map, mapLen);
        if (fd >= 0) close(fd);
#endif
        tty = fd = -1;
        surf = nullptr;
        map = nullptr;
        fbActive = false;
    }

    // Instead of SDL_RenderPresent.
    void present(SDL_Renderer* ren) {
        if (fbActive) {
            copyToFb();
            return;
        }
        if (!canvas) {
            SDL_RenderPresent(ren);
            return;
        }
        SDL_SetRenderTarget(ren, nullptr);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        int ow = 0, oh = 0;
        SDL_GetRendererOutputSize(ren, &ow, &oh);
        // The turned canvas as large as fits, centred. RenderCopyEx turns
        // about the centre of dst, so dst is the unturned rectangle.
        float tw = (float)(sideways() ? logicalH : logicalW);
        float th = (float)(sideways() ? logicalW : logicalH);
        float s = std::min((float)ow / tw, (float)oh / th);
        SDL_Rect dst;
        dst.w = (int)(logicalW * s + 0.5f);
        dst.h = (int)(logicalH * s + 0.5f);
        dst.x = (ow - dst.w) / 2;
        dst.y = (oh - dst.h) / 2;
        SDL_RenderCopyEx(ren, canvas, nullptr, &dst, (double)opt.rotate, nullptr, SDL_FLIP_NONE);
        SDL_RenderPresent(ren);
        SDL_SetRenderTarget(ren, canvas);
    }

private:
    bool fbActive = false;
    SDL_Texture* canvas = nullptr;
    int logicalW = 0, logicalH = 0;
    // frame buffer
    SDL_Surface* surf = nullptr;
    int fd = -1, tty = -1;
    uint8_t* map = nullptr;
    size_t mapLen = 0;
    int fbW = 0, fbH = 0, stride = 0, bpp = 0;
    int rShift = 16, gShift = 8, bShift = 0;
    // For each frame buffer column and row, the canvas coordinate it shows:
    // turned and scaled. At 0/180 degrees a column picks a canvas x and a row
    // a canvas y; at 90/270 a column picks a y and a row an x.
    std::vector<int> colMap, rowMap;

    void buildMap() {
        // Scale so the turned canvas fits, centred; -1 is a border pixel.
        int tw = sideways() ? logicalH : logicalW;
        int th = sideways() ? logicalW : logicalH;
        double s = std::min((double)fbW / tw, (double)fbH / th);
        int dw = (int)(tw * s), dh = (int)(th * s);
        int ox = (fbW - dw) / 2, oy = (fbH - dh) / 2;
        colMap.assign(fbW, -1);
        rowMap.assign(fbH, -1);
        for (int X = 0; X < fbW; X++) {
            int u = X - ox;            // column within the turned canvas
            if (u < 0 || u >= dw) continue;
            int t = (int)((long)u * tw / dw);
            switch (opt.rotate) {
            case 90:  colMap[X] = logicalH - 1 - t; break;   // canvas y
            case 180: colMap[X] = logicalW - 1 - t; break;   // canvas x
            case 270: colMap[X] = t; break;                  // canvas y
            default:  colMap[X] = t; break;                  // canvas x
            }
        }
        for (int Y = 0; Y < fbH; Y++) {
            int v = Y - oy;
            if (v < 0 || v >= dh) continue;
            int t = (int)((long)v * th / dh);
            switch (opt.rotate) {
            case 90:  rowMap[Y] = t; break;                  // canvas x
            case 180: rowMap[Y] = logicalH - 1 - t; break;   // canvas y
            case 270: rowMap[Y] = logicalW - 1 - t; break;   // canvas x
            default:  rowMap[Y] = t; break;                  // canvas y
            }
        }
    }

    static inline uint32_t toFb32(uint32_t p, int rs, int gs, int bs) {
        return (((p >> 16) & 255u) << rs) | (((p >> 8) & 255u) << gs) | ((p & 255u) << bs);
    }

    void copyToFb() {
        if (!map || !surf) return;
        const uint32_t* src = (const uint32_t*)surf->pixels;
        const int sp = surf->pitch / 4;
        const bool turned = sideways();
        const bool plain = rShift == 16 && gShift == 8 && bShift == 0;
        for (int Y = 0; Y < fbH; Y++) {
            uint8_t* row = map + (size_t)Y * stride;
            const int r = rowMap[Y];
            for (int X = 0; X < fbW; X++) {
                const int c = colMap[X];
                uint32_t p = 0;
                if (r >= 0 && c >= 0)
                    p = turned ? src[c * sp + r] : src[r * sp + c];
                if (bpp == 32)
                    ((uint32_t*)row)[X] = plain ? (p | 0xFF000000u) : toFb32(p, rShift, gShift, bShift);
                else
                    ((uint16_t*)row)[X] = (uint16_t)(((p >> 8) & 0xF800) | ((p >> 5) & 0x07E0) |
                                                     ((p >> 3) & 0x001F));
            }
        }
    }
};
