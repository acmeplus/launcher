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
//   fbmem = auto | <hex address>
//       write the frames straight into the frame buffer's own memory, mapped
//       from /dev/mem, instead of through fbdev. For simpledrm, whose fbdev is
//       a shadow copied to the screen by a worker every 50 ms (about 20
//       updates a second, caught mid-frame). auto: the simpledrm/simplefb
//       region in /proc/iomem.
//   vsync = <hex address> <bit>
//       a write-zero-to-clear status bit the display controller raises at the
//       end of every scanned frame (MT6785: 0x1400B004 2, RDMA0 FRAME_END):
//       each copy starts just after it, so the panel never shows half a frame.
//   cores = fastest
//       run on the CPUs with the highest cpu_capacity (big.LITTLE boards,
//       where the scheduler leaves a mostly idle launcher on a little core).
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
#include <sched.h>
#include <time.h>
#include <unistd.h>
#endif
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <cmath>
#include <cstring>

struct DisplayOptions {
    int rotate = 0;                 // 0, 90, 180, 270
    std::string output = "auto";    // auto, sdl, fbdev
    std::string fbdev = "/dev/fb0";
    std::string fbmem;              // "", auto or an address
    std::string vsync;              // "", or "<address> <bit>"
    std::string cores;              // "", or fastest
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
        if (!opt.fbmem.empty())
            openFbMem((size_t)fix.line_length * var.yres);
        if (!opt.vsync.empty())
            openVsync();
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
            std::fprintf(stderr, "display: %s %dx%d %d bpp, canvas %dx%d turned %d%s%s\n",
                         opt.fbdev.c_str(), fbW, fbH, bpp, lw, lh, opt.rotate,
                         shadow ? ", straight to the scan-out" : "",
                         vsReg ? ", in step with the panel" : "");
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
        if (shadow) munmap(shadow, shadowLen);
        if (vsMap) munmap(vsMap, (size_t)sysconf(_SC_PAGESIZE));
        if (fd >= 0) close(fd);
#endif
        tty = fd = -1;
        surf = nullptr;
        map = nullptr;
        shadow = nullptr;
        vsMap = nullptr;
        vsReg = nullptr;
        fbActive = false;
    }

    // Instead of SDL_RenderPresent.
    void present(SDL_Renderer* ren) {
        if (fbActive) {
#if defined(__linux__)
            double t0 = msNow();
            if (vsReg) vsyncWait();
            double t1 = msNow();
            copyToFb();
            perf(t0, t1, msNow());
#else
            copyToFb();
#endif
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
    std::vector<uint32_t> rowBuf;   // one frame buffer row, built in cached memory
    // fbmem: the frame buffer device's own mapping, kept but unused
    uint8_t* shadow = nullptr;
    size_t shadowLen = 0;
    // vsync
    void* vsMap = nullptr;
    volatile uint32_t* vsReg = nullptr;
    uint32_t vsMask = 0;
    double vsEdge = 0, vsPeriod = 1000.0 / 60;

#if defined(__linux__)
    // LAUNCHER_FPS: every 60 frames, the time drawing (between presents), waiting
    // for the panel and copying, and the frame rate.
    void perf(double t0, double t1, double t2) {
        static int on = -1, n = 0;
        static double last = 0, draw = 0, wait = 0, copy = 0, first = 0, worst = 0;
        if (on < 0) on = getenv("LAUNCHER_FPS") != nullptr;
        if (!on) return;
        if (n == 0) first = t0;
        else {
            draw += t0 - last;
            if (t2 - last > worst) worst = t2 - last;
        }
        wait += t1 - t0;
        copy += t2 - t1;
        last = t2;
        if (++n == 61) {
            std::fprintf(stderr, "frame: draw %.1f ms, wait %.1f ms, copy %.1f ms; %.0f frames/s, longest %.0f ms\n",
                         draw / 60, wait / 61, copy / 61, 60000.0 / (t2 - first), worst);
            n = 0;
            draw = wait = copy = worst = 0;
        }
    }

    static double msNow() {
        timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
    }

    static unsigned long iomemFind() {
        FILE* f = std::fopen("/proc/iomem", "r");
        char line[256];
        unsigned long a = 0, b = 0;
        if (!f) return 0;
        while (std::fgets(line, sizeof(line), f)) {
            if ((std::strstr(line, ": simpledrm") || std::strstr(line, ": simple-framebuffer") ||
                 std::strstr(line, ": simplefb")) &&
                std::sscanf(line, " %lx-%lx", &a, &b) == 2 && a)
                break;
            a = 0;
        }
        std::fclose(f);
        return a;
    }

    // Uncached there (5.5 ms a frame on the MT6785): the vsync timing keeps the
    // copy ahead of the scan, which starts 3.6 ms after the frame end.
    void openFbMem(size_t len) {
        unsigned long addr = opt.fbmem == "auto" ? iomemFind() : std::strtoul(opt.fbmem.c_str(), nullptr, 16);
        if (!addr) {
            std::fprintf(stderr, "display: fbmem: no frame buffer region found\n");
            return;
        }
        int m = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
        if (m < 0) {
            std::fprintf(stderr, "display: fbmem: no /dev/mem\n");
            return;
        }
        void* p = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_SHARED, m, (off_t)addr);
        close(m);
        if (p == MAP_FAILED) {
            std::fprintf(stderr, "display: fbmem: cannot map %#lx\n", addr);
            return;
        }
        std::memcpy(p, map, len);   // what the shadow shows, so nothing flashes
        shadow = map;
        shadowLen = mapLen;
        map = (uint8_t*)p;
        mapLen = len;
    }

    void openVsync() {
        unsigned long addr = 0, page = (unsigned long)sysconf(_SC_PAGESIZE);
        unsigned bit = 0;
        if (std::sscanf(opt.vsync.c_str(), "%lx %u", &addr, &bit) != 2 || bit > 31) return;
        int m = open("/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
        if (m < 0) return;
        void* p = mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_SHARED, m, (off_t)(addr & ~(page - 1)));
        close(m);
        if (p == MAP_FAILED) return;
        vsMap = p;
        vsReg = (volatile uint32_t*)((uint8_t*)p + (addr & (page - 1)));
        vsMask = 1u << bit;
        vsEdge = 0;
        vsPeriod = 1000.0 / 60;
    }

    // Until the next frame end: asleep until just before it is due, then
    // watching the flag. A flag already up means a frame end came while this
    // frame was drawn: used if it is fresh, else the next one is waited for.
    void vsyncWait() {
        double now = msNow(), due = 0;
        bool known = vsEdge > 0 && now - vsEdge < 1000;
        if (known) {
            due = vsEdge + vsPeriod;
            while (due < now - 0.5 * vsPeriod) due += vsPeriod;
            if (*vsReg & vsMask) {
                *vsReg = ~vsMask;
                if (now - due < 0.8 && now >= due - 0.5) {
                    vsEdge = due;
                    return;
                }
                if (due < now) due += vsPeriod;
            }
            if (due - now > 1.0) {
                double sl = due - now - 0.8;
                timespec ts;
                ts.tv_sec = (time_t)(sl / 1000);
                ts.tv_nsec = (long)((sl - (double)ts.tv_sec * 1000) * 1e6);
                nanosleep(&ts, nullptr);
            }
        } else {
            *vsReg = ~vsMask;
        }
        double start = msNow();
        while (!(*vsReg & vsMask)) {
            if (msNow() - start > 50) {   // the display stopped: go on without
                std::fprintf(stderr, "display: vsync: no frame end in 50 ms, off\n");
                munmap(vsMap, (size_t)sysconf(_SC_PAGESIZE));
                vsMap = nullptr;
                vsReg = nullptr;
                return;
            }
        }
        now = msNow();
        *vsReg = ~vsMask;
        if (vsEdge > 0) {   // the frame time, refined from whole frames seen
            double d = now - vsEdge, n = std::floor(d / vsPeriod + 0.5);
            if (n >= 1 && n <= 4 && std::fabs(d / n - vsPeriod) < 0.5)
                vsPeriod += (d / n - vsPeriod) * 0.1;
        }
        vsEdge = now;
    }
#endif

public:
    // cores = fastest: onto the CPUs with the highest cpu_capacity.
    static void useFastestCores() {
#if defined(__linux__)
        cpu_set_t set;
        int best = 0, n = 0;
        CPU_ZERO(&set);
        for (int c = 0; c < CPU_SETSIZE && c < 64; c++) {
            char path[96];
            std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpu_capacity", c);
            FILE* f = std::fopen(path, "r");
            int cap = 0;
            if (!f) continue;
            if (std::fscanf(f, "%d", &cap) != 1) cap = 0;
            std::fclose(f);
            if (cap > best) {
                best = cap;
                CPU_ZERO(&set);
                n = 0;
            }
            if (cap == best) {
                CPU_SET(c, &set);
                n++;
            }
        }
        if (n > 0 && sched_setaffinity(0, sizeof(set), &set) == 0 && getenv("LAUNCHER_DEBUG"))
            std::fprintf(stderr, "display: on the %d fastest cores\n", n);
#endif
    }
private:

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

#if defined(__ARM_NEON)
    // Turned 90 degrees at 1:1 (the canvas is the panel on its side): 4x4 blocks
    // transposed in registers and stored a quadword at a time, four panel rows
    // per pass in scan order. Panel (X, Y) shows canvas (Y, H-1-X).
    void copy90Neon(const uint32_t* src, int sp) {
        const uint32x4_t opaque = vdupq_n_u32(0xFF000000u);
        const int H = logicalH;
        for (int Y = 0; Y < fbH; Y += 4) {
            uint32_t* d0 = (uint32_t*)(map + (size_t)Y * stride);
            uint32_t* d1 = (uint32_t*)((uint8_t*)d0 + stride);
            uint32_t* d2 = (uint32_t*)((uint8_t*)d1 + stride);
            uint32_t* d3 = (uint32_t*)((uint8_t*)d2 + stride);
            const uint32_t* s = src + (long)(H - 1) * sp + Y;
            for (int X = 0; X < fbW; X += 4, s -= 4 * sp) {
                uint32x4_t r0 = vld1q_u32(s), r1 = vld1q_u32(s - sp), r2 = vld1q_u32(s - 2 * sp),
                           r3 = vld1q_u32(s - 3 * sp);
                uint32x4x2_t a = vtrnq_u32(r0, r1), b = vtrnq_u32(r2, r3);
                vst1q_u32(d0 + X, vorrq_u32(vcombine_u32(vget_low_u32(a.val[0]), vget_low_u32(b.val[0])), opaque));
                vst1q_u32(d1 + X, vorrq_u32(vcombine_u32(vget_low_u32(a.val[1]), vget_low_u32(b.val[1])), opaque));
                vst1q_u32(d2 + X, vorrq_u32(vcombine_u32(vget_high_u32(a.val[0]), vget_high_u32(b.val[0])), opaque));
                vst1q_u32(d3 + X, vorrq_u32(vcombine_u32(vget_high_u32(a.val[1]), vget_high_u32(b.val[1])), opaque));
            }
        }
    }
#endif

    // Each row is built in cached memory and then copied out whole: the frame
    // buffer may be uncached (fbmem), where pixel-sized stores are slow.
    void copyToFb() {
        if (!map || !surf) return;
        const uint32_t* src = (const uint32_t*)surf->pixels;
        const int sp = surf->pitch / 4;
        const bool turned = sideways();
        const bool plain = rShift == 16 && gShift == 8 && bShift == 0;
#if defined(__ARM_NEON)
        if (opt.rotate == 90 && bpp == 32 && plain && fbW == logicalH && fbH == logicalW &&
            fbW % 4 == 0 && fbH % 4 == 0) {
            copy90Neon(src, sp);
            return;
        }
#endif
        rowBuf.resize((size_t)fbW);
        for (int Y = 0; Y < fbH; Y++) {
            uint8_t* row = map + (size_t)Y * stride;
            const int r = rowMap[Y];
            for (int X = 0; X < fbW; X++) {
                const int c = colMap[X];
                uint32_t p = 0;
                if (r >= 0 && c >= 0)
                    p = turned ? src[c * sp + r] : src[r * sp + c];
                if (bpp == 32)
                    rowBuf[X] = plain ? (p | 0xFF000000u) : toFb32(p, rShift, gShift, bShift);
                else
                    ((uint16_t*)rowBuf.data())[X] = (uint16_t)(((p >> 8) & 0xF800) | ((p >> 5) & 0x07E0) |
                                                               ((p >> 3) & 0x001F));
            }
            std::memcpy(row, rowBuf.data(), (size_t)fbW * (size_t)bpp / 8);
        }
    }
};
