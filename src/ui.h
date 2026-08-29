#pragma once
#include <SDL.h>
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
    std::string fontNote;  // non-empty when a face could not be loaded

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

    bool init(SDL_Renderer* r, const std::string& baseDir);
    void shutdown();

    TTF_Font* font(Face f) { return fonts[(int)f]; }

    // ---------------------------------------------------------- drawing
    void clear(Col c);
    void rect(int x, int y, int w, int h, Col c);
    void frame(int x, int y, int w, int h, Col c, int bw = 1);
    void box(int x, int y, int w, int h, Col fill, Col border, int bw = 1);

    int textW(const std::string& s, int size, Face f = Face::BODY);
    int textH(int size, Face f = Face::BODY);
    void text(int x, int y, const std::string& s, int size, Col c, Face f = Face::BODY,
              Align a = Align::LEFT);
    // shrink-free version: ellipsize with "…" if wider than maxW
    void textFit(int x, int y, int maxW, const std::string& s, int size, Col c,
                 Face f = Face::BODY, Align a = Align::LEFT);
    // draw text centered on (cx, cy) into a surface (used for cover placeholders)
    void textToSurface(SDL_Surface* dst, int cx, int cy, const std::string& s, int size, Col c,
                       Face f = Face::DISPLAY);

    void blit(SDL_Texture* t, int x, int y, int w, int h);
    // scale to cover the target rect (crop overflow), like css object-fit: cover
    void cover(SDL_Texture* t, int x, int y, int w, int h);
    void dim(int x, int y, int w, int h, Uint8 a);

private:
    Tex* textTexture(const std::string& s, int size, Col c, Face f);
};
