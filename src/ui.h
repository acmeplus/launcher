#pragma once
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

#include "lib.h"

enum class Face : int {
    DISPLAY = 0,  // Bebas Neue — headings, big titles
    BODY = 1,     // Acre — body text
};

enum class Align : int {
    LEFT = 0,
    CENTER = 1,
    RIGHT = 2,
};

// UI layer over an SDL_Renderer: TTF text (with texture cache) + primitives.
// All coordinates are in the logical 640x480 space.
struct UI {
    SDL_Renderer* ren = nullptr;
    TTF_Font* fonts[2] = {nullptr, nullptr};
    std::string fontPaths[2];
    std::unordered_map<uint32_t, TTF_Font*> fontSizeCache;
    int lastScaleKey = -1;
    std::string fontNote;  // non-empty when a face could not be loaded

    SDL_Renderer* getRenderer() const { return ren; }

    struct Key {
        std::string s;
        int size = 0;
        Uint32 color = 0;
        int face = 0;
        bool operator==(const Key& o) const {
            return s == o.s && size == o.size && color == o.color && face == o.face;
        }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const {
            uint32_t h = fnv1a(k.s);
            h = h * 131u + (uint32_t)k.size;
            h = h * 131u + (k.color >> 8);
            h = h * 131u + (uint32_t)k.face;
            return h;
        }
    };
    struct Tex {
        SDL_Texture* tex = nullptr;
        int w = 0, h = 0;
    };
    std::unordered_map<Key, Tex, KeyHash> textCache;

    bool init(SDL_Renderer* r, const std::string& baseDir) {
        ren = r;
        // Initialize SDL_image
        IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG);
        // Initialize SDL_ttf
        if (TTF_Init() != 0) {
            fontNote = "TTF_Init failed";
            return false;
        }
        // Load fonts from "assets", "assets/fonts" or "fonts" directory under baseDir
        std::string fontsDir = joinPath(baseDir, "assets");
        if (isDirectory(joinPath(fontsDir, "fonts"))) fontsDir = joinPath(fontsDir, "fonts");
        if (!isDirectory(fontsDir)) fontsDir = joinPath(baseDir, "fonts");
        if (!isDirectory(fontsDir)) fontsDir = baseDir;
        std::vector<std::string> files = listDir(fontsDir);
        std::string displayFont, bodyFont;
        for (auto& f : files) {
            std::string lowerF = lower(f);
            if (lowerF.find("freif") != std::string::npos || lowerF.find("bebas") != std::string::npos) {
                displayFont = joinPath(fontsDir, f);
            } else if (lowerF.find("acre") != std::string::npos) {
                bodyFont = joinPath(fontsDir, f);
            }
        }
        // Default fallback fonts
        if (!displayFont.empty()) {
            fonts[(int)Face::DISPLAY] = TTF_OpenFont(displayFont.c_str(), 24);
            fontPaths[(int)Face::DISPLAY] = displayFont;
        }
        if (!bodyFont.empty()) {
            fonts[(int)Face::BODY] = TTF_OpenFont(bodyFont.c_str(), 20);
            fontPaths[(int)Face::BODY] = bodyFont;
        }
        // Fallback: try default sizes
        if (!fonts[(int)Face::DISPLAY]) {
            fonts[(int)Face::DISPLAY] = TTF_OpenFont(displayFont.empty() ? bodyFont.c_str() : displayFont.c_str(), 24);
            if (!fontPaths[(int)Face::DISPLAY].size()) {
                fontPaths[(int)Face::DISPLAY] = displayFont.empty() ? bodyFont : displayFont;
            }
        }
        if (!fonts[(int)Face::BODY]) {
            fonts[(int)Face::BODY] = TTF_OpenFont(bodyFont.empty() ? displayFont.c_str() : bodyFont.c_str(), 20);
            if (!fontPaths[(int)Face::BODY].size()) {
                fontPaths[(int)Face::BODY] = bodyFont.empty() ? displayFont : bodyFont;
            }
        }
        return fonts[(int)Face::DISPLAY] || fonts[(int)Face::BODY];
    }

    void shutdown() {
        for (auto& kv : textCache) {
            if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
        }
        textCache.clear();
        for (auto& kv : fontSizeCache) {
            if (kv.second) TTF_CloseFont(kv.second);
        }
        fontSizeCache.clear();
        for (auto& f : fonts) {
            if (f) TTF_CloseFont(f);
        }
        fonts[0] = fonts[1] = nullptr;
        TTF_Quit();
        IMG_Quit();
    }

    TTF_Font* font(Face f, int size) {
        int pxSize = toPhysicalTextSize(size);
        uint32_t key = ((uint32_t)(int)f << 24) | (uint32_t)(pxSize & 0x00ffffff);
        auto it = fontSizeCache.find(key);
        if (it != fontSizeCache.end()) return it->second;

        const std::string& path = fontPaths[(int)f];
        if (!path.empty()) {
            TTF_Font* sized = TTF_OpenFont(path.c_str(), pxSize);
            if (sized) {
                fontSizeCache[key] = sized;
                return sized;
            }
        }

        // Last-resort fallback when no path could be resolved.
        return fonts[(int)f];
    }

    // ---------------------------------------------------------- drawing
    void clear(Col c) {
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
        SDL_RenderClear(ren);
    }

    // Hard full-window clear in physical pixels: disables logical size and
    // blending, fills the entire output surface, restores previous state.
    // Used on view switches so no stale pixels from the previous view remain.
    void clearFull(Col c) {
        int lw = 0, lh = 0;
        SDL_RenderGetLogicalSize(ren, &lw, &lh);
        SDL_RenderSetLogicalSize(ren, 0, 0);
        int w = 0, h = 0;
        SDL_GetRendererOutputSize(ren, &w, &h);
        SDL_Rect full{0, 0, w, h};
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, 255);
        SDL_RenderFillRect(ren, &full);
        SDL_RenderSetLogicalSize(ren, lw, lh);
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    }

    void rect(int x, int y, int w, int h, Col c) {
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
        SDL_Rect rc{x, y, w, h};
        SDL_RenderFillRect(ren, &rc);
    }

    void frame(int x, int y, int w, int h, Col c, int bw = 1) {
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
        SDL_Rect rc{x, y, w, h};
        SDL_RenderDrawRect(ren, &rc);
        // draw 4 corners for thickness
        if (bw > 1) {
            for (int i = 1; i < bw; i++) {
                SDL_Rect inner{x + i, y + i, w - i * 2, h - i * 2};
                SDL_RenderDrawRect(ren, &inner);
            }
        }
    }

    void box(int x, int y, int w, int h, Col fill, Col border, int bw = 1) {
        rect(x, y, w, h, fill);
        frame(x, y, w, h, border, bw);
    }

    void line(int x0, int y0, int x1, int y1, Col c) {
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
        SDL_RenderDrawLine(ren, x0, y0, x1, y1);
    }

    int textW(const std::string& s, int size, Face f) {
        TTF_Font* ff = font(f, size);
        if (!ff) return (int)s.size() * size / 2;
        int w = 0, h = 0;
        if (TTF_SizeUTF8(ff, s.c_str(), &w, &h) == 0) {
            float scale = renderScale();
            return std::max(1, (int)(w / scale + 0.5f));
        }
        return (int)s.size() * size / 2;
    }

    int textH(int size, Face f) {
        TTF_Font* ff = font(f, size);
        if (!ff) return size;
        int w = 0, h = 0;
        if (TTF_SizeUTF8(ff, "Ag", &w, &h) == 0) {
            float scale = renderScale();
            return std::max(1, (int)(h / scale + 0.5f));
        }
        return size;
    }

    void text(int x, int y, const std::string& s, int size, Col c, Face f = Face::BODY, Align a = Align::LEFT) {
        (void)a;  // alignment handled in textFit
        refreshScaleDependentCaches();
        Key key{s, size, ((Uint32)c.r << 16) | ((Uint32)c.g << 8) | c.b, (int)f};
        auto it = textCache.find(key);
        SDL_Texture* tex = nullptr;
        int tw = 0, th = 0;
        if (it != textCache.end() && it->second.tex) {
            tex = it->second.tex;
            tw = it->second.w;
            th = it->second.h;
        } else {
            TTF_Font* ff = font(f, size);
            if (!ff) return;
            SDL_Surface* surf = TTF_RenderUTF8_Blended(ff, s.c_str(), {c.r, c.g, c.b, 255});
            if (!surf) return;
tex = SDL_CreateTextureFromSurface(ren, surf);
            if (tex) SDL_SetTextureScaleMode(tex, SDL_ScaleModeNearest);
            // SDL_SetTextureFilterMode(tex, SDL_TEXTUREFILTER_LINEAR);  // Not available in SDL2
            float scale = renderScale();
            tw = std::max(1, (int)(surf->w / scale + 0.5f));
            th = std::max(1, (int)(surf->h / scale + 0.5f));
            SDL_FreeSurface(surf);
            if (tex) {
                Key k2{s, size, ((Uint32)c.r << 16) | ((Uint32)c.g << 8) | c.b, (int)f};
                textCache[k2] = {tex, tw, th};
            }
        }
        if (!tex) return;
        // The cache key carries no alpha, so the glyph texture is always rendered
        // opaque and the transparency is applied here. Baking the alpha into the
        // texture would freeze a half-faded caption/description: the faded-in
        // version would reuse the dim texture cached during the crossfade.
        SDL_SetTextureAlphaMod(tex, c.a);
        int drawX = x;
        if (a == Align::CENTER) drawX = x - tw / 2;
        else if (a == Align::RIGHT) drawX = x - tw;
        SDL_Rect dst{drawX, y, tw, th};
        SDL_RenderCopy(ren, tex, nullptr, &dst);
    }

    // shrink-free version: ellipsize with "…" if wider than maxW
    void textFit(int x, int y, int maxW, const std::string& s, int size, Col c,
                 Face f, Align a) {
        std::string display = s;
        int tw = textW(display, size, f);
        if (tw > maxW && s.size() > 3) {
            std::string truncated;
            for (size_t i = 0; i < s.size(); i++) {
                truncated += s[i];
                if (textW(truncated + "…", size, f) > maxW) {
                    truncated = truncated.substr(0, truncated.size() - 1) + "…";
                    break;
                }
            }
            display = truncated;
        }
        text(x, y, display, size, c, f, a);
    }

    // draw text centered on (cx, cy) into a surface (used for cover placeholders)
    void textToSurface(SDL_Surface* dst, int cx, int cy, const std::string& s, int size, Col c,
                       Face f) {
        TTF_Font* ff = font(f, size);
        if (!ff) return;
        SDL_Surface* textSurf = TTF_RenderUTF8_Blended(ff, s.c_str(), {c.r, c.g, c.b, c.a});
        if (!textSurf || !dst) return;
        int tw = textSurf->w, th = textSurf->h;
        int x = cx - tw / 2;
        int y = cy - th / 2;
        SDL_Rect srcRect{0, 0, tw, th};
        SDL_Rect dstRect{x, y, tw, th};
        SDL_BlitSurface(textSurf, &srcRect, dst, &dstRect);
        SDL_FreeSurface(textSurf);
    }

    void blit(SDL_Texture* t, int x, int y, int w, int h) {
        SDL_Rect dst{x, y, w, h};
        SDL_RenderCopy(ren, t, nullptr, &dst);
    }

    // scale to cover the target rect (crop overflow), like css object-fit: cover
    void cover(SDL_Texture* t, int x, int y, int w, int h) {
        int tw = 0, th = 0;
        SDL_QueryTexture(t, nullptr, nullptr, &tw, &th);
        double scale = std::max((double)w / tw, (double)h / th);
        int sw = (int)(tw * scale);
        int sh = (int)(th * scale);
        int sx = x + (w - sw) / 2;
        int sy = y + (h - sh) / 2;
        SDL_Rect dst{sx, sy, sw, sh};
        SDL_RenderCopy(ren, t, nullptr, &dst);
    }

    void dim(int x, int y, int w, int h, Uint8 a) {
        SDL_Rect rc{x, y, w, h};
        SDL_SetRenderDrawColor(ren, 0, 0, 0, a);
        SDL_RenderFillRect(ren, &rc);
    }

private:
    float renderScale() const {
        if (!ren) return 1.0f;
        int lw = 0, lh = 0;
        SDL_RenderGetLogicalSize(ren, &lw, &lh);
        if (lw <= 0 || lh <= 0) return 1.0f;
        int ow = 0, oh = 0;
        if (SDL_GetRendererOutputSize(ren, &ow, &oh) != 0 || ow <= 0 || oh <= 0) return 1.0f;
        float sx = (float)ow / (float)lw;
        float sy = (float)oh / (float)lh;
        float s = std::min(sx, sy);
        return s > 0.0f ? s : 1.0f;
    }

    int rendererScaleKey() const {
        return (int)(renderScale() * 1000.0f + 0.5f);
    }

    int toPhysicalTextSize(int logicalSize) const {
        int clamped = std::max(1, logicalSize);
        float scale = renderScale();
        int px = (int)(clamped * scale + 0.5f);
        return std::max(1, px);
    }

    void clearTextCache() {
        for (auto& kv : textCache) {
            if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
        }
        textCache.clear();
    }

    void refreshScaleDependentCaches() {
        int cur = rendererScaleKey();
        if (cur != lastScaleKey) {
            clearTextCache();
            lastScaleKey = cur;
        }
    }

    Tex* textTexture(const std::string& s, int size, Col c, Face f) {
        refreshScaleDependentCaches();
        Key key{s, size, ((Uint32)c.r << 16) | ((Uint32)c.g << 8) | c.b, (int)f};
        auto it = textCache.find(key);
        if (it != textCache.end()) return &it->second;
        TTF_Font* ff = font(f, size);
        if (!ff) return nullptr;
        SDL_Surface* surf = TTF_RenderUTF8_Blended(ff, s.c_str(), {c.r, c.g, c.b, c.a});
        if (!surf) return nullptr;
        SDL_Texture* tex = SDL_CreateTextureFromSurface(ren, surf);
        float scale = renderScale();
        int tw = std::max(1, (int)(surf->w / scale + 0.5f));
        int th = std::max(1, (int)(surf->h / scale + 0.5f));
        SDL_FreeSurface(surf);
        if (!tex) return nullptr;
        textCache[key] = {tex, tw, th};
        return &textCache[key];
    }
};
